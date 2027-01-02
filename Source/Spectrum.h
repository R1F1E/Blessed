#pragma once
#include "Amp.h"
#include "EqResponse.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <utility>

namespace fjord
{
// Keep the same frequency at the same screen position in every view and
// at every sample rate. Curves stop at Nyquist if it falls inside the axis.
struct GraphScale
{
    static constexpr float lowHz = 20, highHz = 16000;
    static constexpr float spectrumRange = 60, tiltPerOctave = 1.5f;
    static constexpr std::array<int, 10> ticks { 20, 50, 100, 200, 500, 1000, 2000, 4000, 8000, 16000 };

    static float position (float hz)
    {
        return std::log (hz / lowHz) / std::log (highHz / lowHz);
    }

    static float frequency (float proportion)
    {
        return lowHz * std::pow (highHz / lowHz, proportion);
    }

    static float tilt (float hz)
    {
        return tiltPerOctave * std::log2 (hz / 1000.f);
    }
};

// Sum channel powers independently so opposing phases still register.
// Both analysis windows use sinusoidal peak level with a non-normalised Hann.
template <int order>
class SpectrumWindow
{
public:
    static constexpr int size = 1 << order;

    void prepare (double rate, float minHz, float maxHz)
    {
        binsPerHz = (float) (size / rate);
        first = std::min (size / 2, (int) std::ceil (minHz * binsPerHz));
        last = std::min (size / 2, (int) std::floor (maxHz * binsPerHz));
        clear();
    }

    void clear()
    {
        samples = {};
        cursor = 0;
        matching = size;
    }

    void push (float left, float right)
    {
        matching = left == right ? std::min (matching + 1, size) : 0;
        samples[0][cursor] = left;
        samples[1][cursor] = right;
        cursor = (cursor + 1) % size;
    }

    std::pair<float, float> lowpass (const juce::dsp::FIR::Coefficients<float>& filter) const
    {
        const auto* coefficients = filter.getRawCoefficients();
        const auto filterOrder = filter.getFilterOrder();
        // A stereo IR or doubler can split the signal mid-window. Share
        // the result only after every differing sample has left the FIR.
        float left = 0, right = 0;
        if ((size_t) matching > filterOrder)
        {
            for (size_t i = 0; i <= filterOrder; ++i)
                left += coefficients[i] * samples[0][(cursor - 1 - i) & (size - 1)];
            return { left, left };
        }
        for (size_t i = 0; i <= filterOrder; ++i)
        {
            const auto index = (cursor - 1 - i) & (size - 1);
            left  += coefficients[i] * samples[0][index];
            right += coefficients[i] * samples[1][index];
        }
        return { left, right };
    }

    void analyse (float* scratch)
    {
        power.fill (0);
        if (first > last) return;
        const bool mono = matching == size;
        for (int ch = 0; ch < (mono ? 1 : 2); ++ch)
        {
            const auto& channel = samples[(size_t) ch];
            if (std::all_of (channel.begin(), channel.end(), [] (float x) { return x == 0; })) continue;
            const auto split = channel.begin() + cursor;
            const auto tail = std::copy (split, channel.end(), scratch);
            std::copy (channel.begin(), split, tail);
            hann.multiplyWithWindowingTable (scratch, size);
            fft.performRealOnlyForwardTransform (scratch, true);
            const float gain = (mono ? 16.f : 8.f) / ((size - 1) * (size - 1));
            for (int k = first; k <= last; ++k)
            {
                const float re = scratch[2 * k], im = scratch[2 * k + 1];
                power[(size_t) k] += (re * re + im * im) * gain;
            }
        }
    }

    float peak (float hz, float binRatio) const
    {
        if (first > last) return 0;
        const float centre = hz * binsPerHz;
        const float position = std::clamp (centre, (float) first, (float) last);
        const int index = (int) position;
        const float fraction = position - index;
        float energy = power[(size_t) index] * (1 - fraction)
                     + power[(size_t) std::min (index + 1, last)] * fraction;
        const int end = std::min (last, (int) (centre * binRatio));
        for (int k = std::max (first, (int) std::ceil (centre / binRatio)); k <= end; ++k)
            energy = std::max (energy, power[(size_t) k]);
        return energy;
    }

private:
    juce::dsp::FFT fft { order };
    juce::dsp::WindowingFunction<float> hann { size, juce::dsp::WindowingFunction<float>::hann, false };
    std::array<std::array<float, size>, 2> samples {};
    std::array<float, size / 2 + 1> power {};
    size_t cursor = 0;
    int matching = size;
    float binsPerHz = 0;
    int first = 0, last = 0;
};

// All windowing, Fourier transforms and history drawing run on the UI thread.
class OutputSpectrum final : public juce::Component
{
public:
    enum View { spectrum, eq, match };

    OutputSpectrum (AmpProcessor& owner, const juce::Colour& colour)
        : plugin (owner), feed (owner.engine.outputFeed), accent (colour)
    {
        setName ("Output Spectrum");
        setInterceptsMouseClicks (false, false);
        setOpaque (true);
        feed.fifo.finishedRead (feed.fifo.getNumReady());
        feed.enabled.store (true);
    }

    ~OutputSpectrum() override { feed.enabled.store (false); }

    bool setSuspended (bool pause)
    {
        if (suspended == pause) return false;
        suspended = pause;
        resetFeed();
        return true;
    }

    void selectView (View next)
    {
        if (next == mode) return;
        mode = next;
        gridImage = {};
        resetFeed();
        update();
        repaint();
    }

    void update()
    {
        if (suspended) return;
        const double rate = feed.sampleRate.load();
        if (mode != spectrum)
        {
            updateResponse (rate);
            return;
        }
        if (rate != sampleRate)
        {
            setRate (rate);
            // A ~200 ms bass window resolves notes about 5 Hz apart even at
            // high device rates. The short window keeps pick attacks fast.
            // Filter before subsampling so treble cannot fold into Low Dirt.
            decimation = std::clamp ((int) (rate / 2560), 1, (wide.size - 1) / 12);
            const double bassRate = rate / decimation;
            antiAlias = juce::dsp::FilterDesign<float>::designFIRLowpassWindowMethod (
                (float) (.45 * bassRate), rate, (size_t) (12 * decimation), juce::dsp::WindowingFunction<float>::blackman);
            wide.prepare (rate, crossLow * .9f, GraphScale::highHz);
            bass.prepare (bassRate, GraphScale::lowHz, crossHigh * 1.1f);
            phase = pendingSamples = 0;
            for (size_t i = 0; i < frequencies.size(); ++i)
            {
                frequencies[i] = GraphScale::frequency (span * (float) i / (columns - 1));
                tiltDb[i] = GraphScale::tilt (frequencies[i]);
            }
            binRatio = std::sqrt (frequencies[1] / frequencies[0]);
            history = {};
            peakIndex = -1;
            idleTicks = liveRows = 0;
            repaint();
        }
        const int count = feed.fifo.getNumReady();
        if (count > 0) idleTicks = 0;
        if (count > 0 && readSamples (count))
            analyse();
        else
        {
            // A large host block may arrive several ticks late. A delivered
            // block of digital silence, however, advances history immediately.
            if (count == 0 && idleTicks < 4)
            {
                if (++idleTicks < 4) return;
                wide.clear();
                bass.clear();
                phase = pendingSamples = 0;
            }
            if (liveRows == 0) return;
            line = {};
            peakIndex = -1;
        }

        if (peakIndex >= 0) liveRows = rows;
        else if (liveRows > 0) --liveRows;
        else return;
        history[oldest] = line;
        oldest = (oldest + 1) % rows;
        historyChanged = true;
        if (peakIndex >= 0)
        {
            const float width = plotWidth * span;
            curve.clear();
            curve.startNewSubPath (plotLeft, bottom - height * line[0]);
            for (int i = 1; i < columns; ++i)
                curve.lineTo (plotLeft + width * i / (columns - 1.f), bottom - height * line[(size_t) i]);
            underCurve = curve;
            underCurve.lineTo (plotLeft + width, bottom);
            underCurve.lineTo (plotLeft, bottom);
            underCurve.closeSubPath();
        }
        // The live trace never touches the tab buttons or axis labels.
        repaint ((int) plotLeft - 3, (int) bottom - trailHeight - 3, trailWidth + 6, trailHeight + 6);
    }

    void paint (juce::Graphics& g) override
    {
        using namespace juce;
        const Colour grid (0xff273746), labels (0xffa4b8ca);
        // Cache labels and grid lines only at exact pixel scales. With a
        // fractional host zoom draw directly so glyphs stay pixel-aligned.
        const float zoom = g.getInternalContext().getPhysicalPixelScaleFactor();
        if (zoom == 1.f || zoom == 2.f)
        {
            const int w = getWidth() * (int) zoom, h = getHeight() * (int) zoom;
            if (gridImage.getWidth() != w || gridImage.getHeight() != h)
            {
                gridImage = Image (Image::RGB, w, h, false, SoftwareImageType());
                Graphics canvas (gridImage);
                canvas.addTransform (AffineTransform::scale (zoom));
                paintAxes (canvas, grid, labels);
            }
            g.drawImage (gridImage, getLocalBounds().toFloat());
        }
        else
            paintAxes (g, grid, labels);

        if (mode != spectrum)
        {
            g.setFont (axisFont);
            paintResponse (g, grid, labels);
            return;
        }

        if (liveRows > 0)
        {
            const int scale = zoom > 1.01f ? 2 : 1;
            if (historyChanged || trails.getWidth() != scale * trailWidth)
                renderHistory (scale);
            g.drawImage (trails, Rectangle<float> (plotLeft, bottom - trailHeight, trailWidth, trailHeight));
        }
        g.setColour (grid.withAlpha (.5f));
        for (int k = 0; k < 6; ++k)
            g.drawHorizontalLine (roundToInt (bottom - height + k * height / 6), plotLeft, plotRight);
        if (peakIndex < 0) return;
        g.setColour (Colour (0xff12212f));
        g.fillPath (underCurve);
        g.setColour (accent);
        g.strokePath (curve, PathStrokeType (1.9f, PathStrokeType::curved));
        const float px = plotLeft + plotWidth * span * peakIndex / (columns - 1.f);
        const float py = bottom - height * line[(size_t) peakIndex];
        g.setColour (accent.withAlpha (.55f));
        g.drawLine (px, py, px, bottom);
        g.setColour (accent);
        g.fillRect (px - 2.f, py - 2.f, 4.f, 4.f);
    }

private:
    const juce::Font axisFont { juce::FontOptions ("Bahnschrift", 12.f, juce::Font::plain) };
    static constexpr float plotLeft = 28, plotRight = 246, plotWidth = plotRight - plotLeft;
    static constexpr float zeroDb = 131, rowHeight = 36;
    static constexpr float bottom = 207, height = 132, depthX = 24, depthY = 36;

    void resetFeed()
    {
        feed.enabled.store (false);
        feed.fifo.finishedRead (feed.fifo.getNumReady());
        sampleRate = 0;
        feed.enabled.store (! suspended && mode == spectrum);
    }

    void setRate (double rate)
    {
        sampleRate = rate;
        span = GraphScale::position (std::clamp ((float) rate * .5f, GraphScale::lowHz, GraphScale::highHz));
    }

    void paintAxes (juce::Graphics& g, juce::Colour grid, juce::Colour labels) const
    {
        using namespace juce;
        g.fillAll (Colour (0xff090e15));
        g.setFont (axisFont);
        paintFrequencies (g, grid, labels);
        if (mode != spectrum) return;

        g.setColour (grid);
        for (int j = 0; j <= 4; ++j)
        {
            const float x = plotLeft + depthX * j / 4.f, y = bottom - depthY * j / 4.f;
            g.drawLine (x, y, x + plotWidth, y);
            for (int k = 1; k <= 3; ++k)
            {
                const float h = y - k * height / 3;
                g.drawLine (x - 3, h, x + 3, h);
                g.drawLine (x, h - 3, x, h + 3);
            }
        }
        g.setColour (labels);
        g.drawText ("dB", 1, roundToInt (bottom - height) - 29, 22, 16, Justification::centredRight);
        for (int db = 0; db >= -GraphScale::spectrumRange; db -= 10)
        {
            const int y = roundToInt (bottom - height * (1.f + db / GraphScale::spectrumRange));
            g.drawText (String (db), 0, y - 8, 23, 16, Justification::centredRight);
            g.drawHorizontalLine (y, plotLeft - 2, plotLeft + 2);
        }
    }

    void paintFrequencies (juce::Graphics& g, juce::Colour grid, juce::Colour labels) const
    {
        using namespace juce;
        Graphics::ScopedSaveState scoped (g);
        g.setFont (g.getCurrentFont().withHorizontalScale (.94f));
        for (int hz : GraphScale::ticks)
        {
            const float x = plotLeft + plotWidth * GraphScale::position ((float) hz);
            g.setColour (grid);
            if (mode == spectrum) g.drawLine (x, bottom, x + depthX, bottom - depthY);
            else g.drawVerticalLine (roundToInt (x), 59.f, 204.f);
            g.setColour (labels);
            const auto label = hz < 1000 ? String (hz) : String (hz / 1000) + "k";
            g.drawText (label, roundToInt (x) - 10, 213, 20, 18, Justification::centred);
        }
        g.setColour (labels);
        g.drawText ("Hz", 256, 213, 17, 18, Justification::centred);
    }

    void updateResponse (double rate)
    {
        // Ignore unrelated automation (e.g. Drive and Pitch) while drawing
        // a static EQ curve. This view never requests audio from the host.
        Settings values {};
        for (int id : { fjord::power, bypass, voiceMode, modelOn, nylon, body, soften, bridge,
                        sheepLow, sheepMid, sheepHigh, sheepPresence, ampOn, low, mid, high, presence, loCut, hiCut,
                        matchOn, amount, smooth, referenceOn, referenceAmount, referenceSmooth })
            values[(size_t) id] = plugin.params[(size_t) id]->getValue();
        const unsigned di = plugin.engine.capture.revision.load();
        const unsigned ref = plugin.engine.reference.revision.load();
        const bool showDI = mode == match && plugin.editDI.load();
        if (rate == sampleRate && values == previous && lastDI == di && lastRef == ref && wasDI == showDI) return;
        if (rate != sampleRate) setRate (rate);
        wasDI = showDI;
        previous = values;
        lastDI = di;
        lastRef = ref;
        const auto input = plugin.engine.capture.readProfile();
        const auto output = plugin.engine.reference.readProfile();
        response.configure (rate, values, input, output);
        const auto view = mode == eq ? EqResponse::View::total
                                     : showDI ? EqResponse::View::di : EqResponse::View::reference;
        if (values[bypass] >= .5f || values[fjord::power] < .5f) caption = "BYPASS";
        else if (values[voiceMode] >= .5f)
        {
            const auto mix = physical (nylon, values[nylon]);
            if (values[modelOn] < .5f) caption = "MODEL OFF";
            else if (mix == 0) caption = "PICKUP  +  TONE";
            else if (mix == 100) caption = "NYLON  +  TONE";
            else caption = "PICKUP  /  NYLON  +  TONE";
        }
        else if (mode == eq)
        {
            juce::StringArray stages;
            if (values[ampOn] >= .5f) stages.add ("TONE");
            if (values[matchOn] >= .5f && input.enabled && values[amount] > 0) stages.add ("DI");
            if (values[matchOn] >= .5f && output.enabled && values[referenceOn] >= .5f
                && values[referenceAmount] > 0) stages.add ("REF");
            if (values[loCut] > .000001f || values[hiCut] < .999999f) stages.add ("CUTS");
            caption = stages.isEmpty() ? "FLAT" : stages.joinIntoString ("  +  ");
        }
        else if (values[matchOn] < .5f) caption = "PROFILES OFF";
        else if (showDI) caption = input.enabled ? "DI  /  PRE AMP" : "NO DI PROFILE";
        else if (! output.hasTarget) caption = "LOAD REFERENCE";
        else if (! output.enabled) caption = "CAPTURE YOUR AMP";
        else caption = values[referenceOn] >= .5f ? "REF  /  POST CAB" : "BEFORE";

        // Only boosts and dips set the range. The stopband of a steep cut
        // can reach -160 dB, which would flatten the visible guitar range.
        constexpr int segments = EqResponse::plotSegments;
        std::array<float, segments + 1> gains;
        double extent = mode == eq ? 12. : 6.;
        for (int i = 0; i <= segments; ++i)
        {
            const auto hz = GraphScale::frequency (span * i / segments);
            double beforeCutsDb;
            gains[(size_t) i] = (float) response.db (hz, view, &beforeCutsDb, (size_t) i);
            extent = std::max (extent, std::abs (beforeCutsDb));
        }
        dbStep = extent <= 6 ? 3 : extent <= 12 ? 6 : 15;
        if (values[voiceMode] >= .5f && extent > 30.)
            dbStep = 6 * (int) std::ceil (extent / 12.);
        curve.clear();
        for (int i = 0; i <= segments; ++i)
        {
            const float x = plotLeft + plotWidth * span * i / segments;
            const float y = zeroDb - rowHeight * gains[(size_t) i] / dbStep;
            if (i == 0) curve.startNewSubPath (x, y);
            else curve.lineTo (x, y);
        }
        underCurve = curve;
        underCurve.lineTo (plotLeft + plotWidth * span, zeroDb);
        underCurve.lineTo (plotLeft, zeroDb);
        underCurve.closeSubPath();
        repaint();
    }

    void paintResponse (juce::Graphics& g, juce::Colour grid, juce::Colour labels) const
    {
        using namespace juce;
        g.setColour (labels);
        g.drawText ("dB", 3, 34, 23, 16, Justification::centredRight);
        g.drawText (caption, (int) plotLeft, 34, (int) plotWidth, 16, Justification::centredRight);
        for (int row = -2; row <= 2; ++row)
        {
            const int db = dbStep * row;
            const int y = roundToInt (zeroDb - row * rowHeight);
            g.setColour (db == 0 ? labels : grid);
            g.drawHorizontalLine (y, plotLeft, plotRight);
            g.setColour (labels);
            g.drawText ((db > 0 ? "+" : "") + String (db), 0, y - 8, 23, 16, Justification::centredRight);
        }
        g.reduceClipRegion ((int) plotLeft - 1, 58, (int) plotWidth + 2, 147);
        g.setColour (accent.withAlpha (.17f));
        g.fillPath (underCurve);
        g.setColour (accent);
        g.strokePath (curve, PathStrokeType (2.2f, PathStrokeType::curved));
    }

    static constexpr int columns = 112, rows = 25;
    static constexpr float crossLow = 240, crossHigh = 480;

    // Paint the ridges front to back. The nearest ridge sets the bottom
    // of the visible region for every subsequent row at that x.
    void renderHistory (int scale)
    {
        using namespace juce;
        historyChanged = false;
        if (trails.getWidth() != scale * trailWidth)
            trails = Image (Image::ARGB, scale * trailWidth, scale * trailHeight, true, SoftwareImageType());
        else
            trails.clear (trails.getBounds());
        const int width = roundToInt (scale * plotWidth * span);
        if (width < 1) return;
        Image::BitmapData pixels (trails, Image::BitmapData::readWrite);
        std::array<int, 2 * trailWidth> limit;
        limit.fill (pixels.height);
        const float step = (columns - 1.f) / width;
        for (int age = 1; age < rows; ++age)
        {
            const auto& trace = history[(oldest + rows - 1 - age) % rows];
            const float depth = age / (rows - 1.f);
            const auto ink = Colour (0xff6bdcfa).interpolatedWith (Colour (0xff1653aa), depth);
            const int offset = roundToInt (scale * depthX * depth);
            const float base = pixels.height - scale * depthY * depth;
            float previousHeight = trace[0];
            for (int x = 0; x < width; ++x)
            {
                // Join the two edges of a pixel column. Adjacent columns
                // share an endpoint even on a steep cut or a narrow peak.
                const float sample = (x + 1) * step;
                const int index = std::min (columns - 2, (int) sample);
                const float a = trace[(size_t) index], b = trace[(size_t) index + 1];
                const float right = a + (b - a) * (sample - index);
                const float left = std::exchange (previousHeight, right);
                if (left == 0 && right == 0) continue;
                const float upper = base - scale * (height * std::max (left, right) + .45f);
                const float lower = base - scale * (height * std::min (left, right) - .45f);
                auto& edge = limit[(size_t) (x + offset)];
                if (upper >= edge) continue;
                const int top = std::max (0, (int) upper);
                const int end = std::min (edge, (int) std::ceil (lower));
                for (int y = top; y < end; ++y)
                {
                    const float coverage = std::min (lower, y + 1.f) - std::max (upper, (float) y);
                    pixels.setPixelColour (x + offset, y, ink.withAlpha (coverage));
                }
                edge = top;
            }
        }
    }

    bool readSamples (int count)
    {
        const auto read = feed.fifo.read (count);
        auto silent = [this] (int start, int length)
        {
            for (int ch = 0; ch < 2; ++ch)
            {
                const auto* data = feed.samples.getReadPointer (ch, start);
                if (! std::all_of (data, data + length, [] (float x) { return x == 0.f; })) return false;
            }
            return true;
        };
        if (! silent (read.startIndex1, read.blockSize1) || ! silent (read.startIndex2, read.blockSize2))
        {
            // Clear both analysis windows and the bass FIR before sleeping.
            const int filterOrder = (int) antiAlias->getFilterOrder();
            pendingSamples = std::max (wide.size, filterOrder + bass.size * decimation);
        }
        else if (pendingSamples == 0)
        {
            phase = (phase + count) % decimation;
            return false;
        }
        else
            pendingSamples = std::max (0, pendingSamples - count);

        read.forEach ([this] (int i)
        {
            wide.push (feed.samples.getSample (0, i), feed.samples.getSample (1, i));
            if (++phase == decimation)
            {
                phase = 0;
                const auto [left, right] = wide.lowpass (*antiAlias);
                bass.push (left, right);
            }
        });
        return true;
    }

    void analyse()
    {
        wide.analyse (work.data());
        bass.analyse (work.data());
        std::array<float, columns> peaks;
        for (size_t j = 0; j < line.size(); ++j)
        {
            const float hz = frequencies[j];
            const float blend = std::clamp ((hz - crossLow) / (crossHigh - crossLow), 0.f, 1.f);
            const float lowPower = blend < 1 ? bass.peak (hz, binRatio) : 0.f;
            const float highPower = blend > 0 ? wide.peak (hz, binRatio) : 0.f;
            peaks[j] = lowPower * (1 - blend) + highPower * blend;
        }
        // Smooth neighbouring powers before converting to dB. Averaging
        // clipped display heights would pull narrow peaks down to the floor.
        line = peaks;
        for (int pass = 0; pass < 2; ++pass)
        {
            const auto raw = line;
            for (size_t j = 2; j + 2 < raw.size(); ++j)
                line[j] = (raw[j-2] + 4 * raw[j-1] + 6 * raw[j] + 4 * raw[j+1] + raw[j+2]) / 16.f;
        }
        for (size_t j = 0; j < line.size(); ++j)
        {
            const float energy = std::max (peaks[j], line[j]);
            const float db = 10.f * std::log10 (std::max (1.e-12f, energy));
            line[j] = std::clamp (1.f + (db + tiltDb[j]) / GraphScale::spectrumRange, 0.f, 1.f);
        }
        const auto peak = std::max_element (line.begin(), line.end());
        peakIndex = *peak > 0 ? (int) (peak - line.begin()) : -1;
    }

    AmpProcessor& plugin;
    SpectrumFeed& feed;
    const juce::Colour& accent;
    View mode = spectrum;
    int dbStep = 6;
    bool wasDI = false, suspended = false;
    float span = 1, binRatio = 1;
    std::array<float, columns> frequencies {}, tiltDb {};
    EqResponse response;
    Settings previous {};
    unsigned lastDI = 0, lastRef = 0;
    juce::Path curve, underCurve;
    juce::String caption;
    SpectrumWindow<12> wide;
    SpectrumWindow<9> bass;
    juce::dsp::FIR::Coefficients<float>::Ptr antiAlias;
    int phase = 0, decimation = 1, pendingSamples = 0;
    std::array<float, 2 * SpectrumWindow<12>::size> work {};
    std::array<float, columns> line {};
    std::array<std::array<float, columns>, rows> history {};
    static constexpr int trailWidth = (int) (plotWidth + depthX);
    static constexpr int trailHeight = (int) (height + depthY + 2);
    juce::Image gridImage, trails;
    bool historyChanged = false;
    size_t oldest = 0;
    int liveRows = 0, idleTicks = 0;
    double sampleRate = 0;
    int peakIndex = -1;
};
}
