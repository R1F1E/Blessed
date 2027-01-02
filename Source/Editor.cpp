#include "Amp.h"
#include "Spectrum.h"
#include <functional>
#include <map>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#else
 #include <WormData.h>
#endif

namespace fjord
{
#if JUCE_MAC
bool windowIsOccluded (void* nativeView);
#endif
namespace
{
using namespace juce;
using juce::Rectangle;
constexpr int panelWidth = 1280, panelHeight = 838;
constexpr int cabTop = 435, cabHeight = 78, moduleTop = cabTop + cabHeight;
constexpr int tabHeight = 73, moduleHeight = 3 * tabHeight;
const Rectangle<int> moduleBody { 239, moduleTop, panelWidth - 239, moduleHeight };
const Colour bone (0xffedeff0), ink (0xff0a0b0e), panelBlack (0xff15161b);
const Colour pale (0xffbec2c8), muted (0xff858994), line (0xff34373e), signalRed (0xffff3345);

struct Palette
{
    Colour plate, text, accent, marker, strip;
};

const std::array<Palette, 2> palettes {{
    { signalRed, ink, Colour (0xffff4955), Colour (0xffe3ff48), Colour (0xffd7d8da) },
    { Colour (0xff254bfa), bone, Colour (0xff89baff), Colour (0xffcaff37), Colour (0xffd4e1fb) }
}};

Font type (float size, bool bold = false, float space = .01f)
{
    return Font (FontOptions ("Bahnschrift", size, bold ? Font::bold : Font::plain))
        .withExtraKerningFactor (space);
}

void lettering (Graphics& g, const String& text, Rectangle<int> box, float size,
                Colour colour = bone, bool bold = true, float tracking = .025f)
{
    g.setFont (type (size, bold, tracking));
    g.setColour (colour);
    g.drawFittedText (text, box, Justification::centred, 1, .8f);
}

// Block lettering for the new masthead and the acoustic section. Use
// panel coordinates so edges stay sharp at any editor scale.
Path wordMark (const String& word)
{
    Path result;
    result.setUsingNonZeroWinding (false);
    float cursor = 0;
    auto outline = [&] (std::initializer_list<Point<float>> points)
    {
        auto it = points.begin();
        result.startNewSubPath (cursor + it->x, it->y);
        for (++it; it != points.end(); ++it) result.lineTo (cursor + it->x, it->y);
        result.closeSubPath();
    };
    for (auto ch : word)
    {
        switch (ch)
        {
            case 'B':
                outline ({{0,0},{25,0},{30,5},{30,11},{27,14},{30,17},{30,23},{25,28},{0,28}});
                result.addRectangle (cursor + 8.f, 6.f, 13.f, 5.f);
                result.addRectangle (cursor + 8.f, 17.f, 13.f, 5.f);
                break;
            case 'L': outline ({{0,0},{9,0},{9,21},{30,21},{30,28},{0,28}}); break;
            case 'E':
                outline ({{0,0},{30,0},{30,7},{9,7},{9,11},{25,11},{25,17},{9,17},{9,21},{30,21},{30,28},{0,28}});
                break;
            case 'S':
                outline ({{5,0},{30,0},{30,7},{9,7},{9,11},{25,11},{30,16},{30,23},{25,28},{0,28},{0,21},
                          {21,21},{21,17},{5,17},{0,12},{0,5}});
                break;
            case 'D':
                outline ({{0,0},{23,0},{30,7},{30,21},{23,28},{0,28}});
                outline ({{9,7},{18,7},{21,10},{21,18},{18,21},{9,21}});
                break;
            case 'N': outline ({{0,0},{9,0},{22,15},{22,0},{30,0},{30,28},{21,28},{8,13},{8,28},{0,28}}); break;
            case 'Y': outline ({{0,0},{10,0},{15,10},{21,0},{31,0},{20,18},{20,28},{11,28},{11,18}}); break;
            case 'O':
                outline ({{6,0},{24,0},{30,6},{30,22},{24,28},{6,28},{0,22},{0,6}});
                outline ({{10,7},{20,7},{22,9},{22,19},{20,21},{10,21},{8,19},{8,9}});
                break;
            case 'C':
                outline ({{6,0},{30,0},{30,7},{11,7},{9,9},{9,19},{11,21},{30,21},{30,28},{6,28},{0,22},{0,6}});
                break;
            case 'W':
                outline ({{0,0},{8,0},{10,16},{13,6},{18,6},{21,16},{23,0},{31,0},{27,28},{19,28},{15,18},{12,28},{4,28}});
                break;
            case 'A':
                outline ({{0,28},{9,0},{21,0},{30,28},{21,28},{20,23},{10,23},{9,28}});
                outline ({{12,17},{15,7},{18,17}});
                break;
            case 'M':
                outline ({{0,0},{9,0},{15,10},{21,0},{30,0},{30,28},{22,28},{22,13},{15,24},{8,13},{8,28},{0,28}});
                break;
            case 'P':
                outline ({{0,0},{25,0},{30,5},{30,15},{25,20},{9,20},{9,28},{0,28}});
                result.addRectangle (cursor + 9.f, 7.f, 12.f, 6.f);
                break;
            case 'R':
                outline ({{0,0},{25,0},{30,5},{30,14},{25,19},{31,28},{21,28},{15,19},{9,19},{9,28},{0,28}});
                result.addRectangle (cursor + 9.f, 7.f, 12.f, 5.f);
                break;
            case 'V': outline ({{0,0},{10,0},{15,18},{21,0},{31,0},{21,28},{10,28}}); break;
            case 'H':
                outline ({{0,0},{9,0},{9,10},{21,10},{21,0},{30,0},{30,28},{21,28},{21,17},{9,17},{9,28},{0,28}});
                break;
            case 'U':
                outline ({{0,0},{9,0},{9,19},{11,21},{19,21},{21,19},{21,0},{30,0},{30,22},{24,28},{6,28},{0,22}});
                break;
        }
        cursor += 33.f;
    }
    return result;
}

String nylonPosition (float value)
{
    const auto mix = physical (nylon, value);
    if (mix == 0) return "Clean pickup";
    if (mix == 100) return "Nylon model";
    if (mix == 50) return "Equal mix";
    return mix < 50 ? "More pickup" : "More nylon";
}

// Share the lettering across editors.
class Print
{
    struct Layer
    {
        Image source, nativeSize;
    };

public:
    Print()
    {
        for (auto word : { "BLESSED", "NYLON", "COMP", "REVERB", "CHORUS", "WARM" })
            marks.emplace (word, wordMark (word));
       #if JUCE_WINDOWS
        auto module = static_cast<HMODULE> (juce::Process::getCurrentModuleInstanceHandle());
        auto resource = FindResourceW (module, MAKEINTRESOURCEW (301), MAKEINTRESOURCEW (10));
        if (resource == nullptr) return;
        auto memory = LockResource (LoadResource (module, resource));
        if (memory == nullptr) return;
        auto size = SizeofResource (module, resource);
       #else
        auto memory = WormData::WormArt_zip;
        auto size = WormData::WormArt_zipSize;
       #endif
        archive = std::make_unique<ZipFile> (new MemoryInputStream (memory, size, false), true);
        for (int i = 0; i < archive->getNumEntries(); ++i)
        {
            auto name = archive->getEntry (i)->filename.upToLastOccurrenceOf (".", false, false);
            if (name != "emblem" && name != "mark") layers[name] = read (name);
        }
    }

    void stamp (Graphics& g, const String& name, Rectangle<int> area, Colour colour) const
    {
        if (! g.getClipBounds().intersects (area)) return;
        g.setColour (colour);
        if (const auto it = layers.find (name); it != layers.end())
        {
            const auto& layer = it->second;
            const bool tinted = colour == bone && layer.nativeSize.isValid();
            if (tinted && area.withZeroOrigin() == layer.nativeSize.getBounds()
                && g.getInternalContext().getPhysicalPixelScaleFactor() == 1.f)
                g.drawImageAt (layer.nativeSize, area.getX(), area.getY());
            else if (tinted)
                g.drawImage (layer.source, area.toFloat(), RectanglePlacement::stretchToFit);
            else
            {
                // The software renderer samples a tinted mask across the entire
                // clip. Limit it to the glyph plus a fringe for fractional zoom.
                Graphics::ScopedSaveState scope (g);
                g.reduceClipRegion (area.expanded (1));
                g.drawImage (layer.source, area.toFloat(), RectanglePlacement::stretchToFit, true);
            }
            return;
        }
        if (const auto it = marks.find (name); it != marks.end())
        {
            const auto box = area.toFloat();
            const auto fit = it->second.getTransformToScaleToFit (box, false);
            const int cut = area.getY() + area.getHeight() * 2 / 3;
            const int shift = std::max (1, area.getHeight() / 12);
            Graphics::ScopedSaveState scope (g);
            g.excludeClipRegion ({ area.getX() - shift, cut, area.getWidth() + 2 * shift, 1 });
            {
                Graphics::ScopedSaveState top (g);
                g.reduceClipRegion (area.withBottom (cut));
                g.fillPath (it->second, fit);
            }
            g.reduceClipRegion (area.translated (-shift, 0).withTop (cut + 1));
            g.fillPath (it->second, fit.translated ((float) -shift, 0));
        }
    }

    void number (Graphics& g, int amount, Colour colour) const
    {
        const String digits = String (amount).paddedLeft ('0', 2);
        const bool full = amount == 100;
        auto print = [&] (int offset)
        {
            int x = 28 + offset;
            for (auto ch : digits)
            {
                int width = full ? (ch == '1' ? 56 : 91) : 117;
                stamp (g, "num" + String::charToString (ch), { x, 89, width, 162 }, colour);
                x += width + 7;
            }
        };
        const int bands[][3] = { { 89, 38, 0 }, { 129, 5, 7 }, { 134, 61, 0 },
                                 { 197, 4, -7 }, { 201, 50, 0 } };
        for (auto& band : bands)
        {
            Graphics::ScopedSaveState scope (g);
            g.reduceClipRegion (0, band[0], 300, band[1]);
            print (band[2]);
        }
        stamp (g, "percent", { full ? 289 : 280, 202, 46, 49 }, colour);
    }

private:
    Layer read (const String& name) const
    {
        if (archive == nullptr) return {};
        const int index = archive->getIndexOfFileName (name + ".png");
        std::unique_ptr<InputStream> stream (index < 0 ? nullptr : archive->createStreamForEntry (index));
        if (stream == nullptr) return {};
        const auto mask = ImageFileFormat::loadFrom (*stream);
        const bool percent = name == "percent";
        if (mask.isNull() || (! percent && ! name.startsWith ("num"))) return { mask, {} };

        // NYLON draws each digit in five offset bands. Tint once, keeping the
        // original alpha for DRIVE and a 1:1 copy for standard-size editors.
        auto tint = [&] (int w, int h)
        {
            Image result (Image::ARGB, w, h, true);
            Graphics g (result);
            g.setColour (bone);
            g.drawImage (mask, result.getBounds().toFloat(), RectanglePlacement::stretchToFit, true);
            return result;
        };
        return { tint (mask.getWidth(), mask.getHeight()), percent ? tint (46, 49) : tint (117, 162) };
    }

    std::unique_ptr<ZipFile> archive;
    std::map<String, Layer> layers;
    std::map<String, Path> marks;
};

class Dial final : public Slider
{
public:
    Dial (AmpProcessor& owner, int index, String title, const Palette& colours, const Print& artwork)
        : id (index), caption (std::move (title)), plugin (owner), palette (colours), art (artwork)
    {
        history.fill (-100.f);
        setComponentID (controls[(size_t) id].id);
        setName (controls[(size_t) id].name);
        setOpaque (isRuler());
        setTextBoxStyle (Slider::NoTextBox, false, 0, 0);
        setSliderStyle (vertical() ? RotaryVerticalDrag : RotaryHorizontalDrag);
        attach = std::make_unique<SliderParameterAttachment> (*plugin.params[(size_t) id], *this);
        setDoubleClickReturnValue (! isRuler(), controls[(size_t) id].initial);
        if (id == nylon)
        {
            setDescription ("Clean pickup on the left, equal mix in the centre, nylon model on the right");
            setTooltip ("Drag left for clean pickup, right for the nylon model   |   Shift for fine control");
            textFromValueFunction = [] (double v) { return nylonPosition ((float) v); };
        }
        else if (id == drive)
            setTooltip ("DRIVE   |   Drag the scale left or right   |   Shift for slower drag");
        else
            setTooltip (getName() + "   |   Shift + drag or scroll for fine control   |   Right-click to type");
        setWantsKeyboardFocus (! isRuler());
        setMouseCursor (vertical() ? MouseCursor::UpDownResizeCursor : MouseCursor::LeftRightResizeCursor);
        addChildComponent (entry);
        entry.setFont (type (18));
        entry.setJustification (Justification::centred);
        entry.setBorder ({ 0, 0, 0, 0 });
        entry.setIndents (0, 0);
        entry.setColour (TextEditor::backgroundColourId, ink);
        entry.setColour (TextEditor::textColourId, bone);
        entry.onReturnKey = [this] { commit(); };
        entry.onFocusLost = [this] { commit(); };
        entry.onEscapeKey = [this] { editing = false; entry.setVisible (false); };
    }

    bool hitTest (int x, int y) override
    {
        // Include the tip and edges of the handle at both ends of the scale.
        return isRuler() ? rail().expanded (10, 3).contains (x, y) : Slider::hitTest (x, y);
    }

    void mouseDown (const MouseEvent& e) override
    {
        if (isRuler() || ! isEnabled()) return;
        if (overMeter (e))
        {
            heldPeak = 0;
            repaint();
            return;
        }
        if (e.getNumberOfClicks() > 1) return;
        if (e.mods.isPopupMenu() || valueBox().contains (e.getPosition()))
        {
            editing = true;
            entry.setColour (TextEditor::focusedOutlineColourId, palette.accent);
            entry.setBounds (valueBox());
            initialText = currentLabel (true);
            entry.setText (initialText, false);
            entry.setVisible (true);
            entry.grabKeyboardFocus();
            entry.selectAll();
            return;
        }
        gesture = std::make_unique<ScopedDragNotification> (*this);
        last = e.position;
        onRail = rail().contains (e.getPosition());
        if (onRail && ! e.mods.isShiftDown())
        {
            auto bar = rail().toFloat();
            const float t = vertical() ? (bar.getBottom() - last.y) / bar.getHeight()
                                       : (last.x - bar.getX()) / bar.getWidth();
            if (std::abs (t - position()) > .025f) apply (t);
        }
        dragPosition = position();
    }

    void mouseDrag (const MouseEvent& e) override
    {
        if (! gesture)
        {
            // The ruler begins a host gesture only after intentional horizontal
            // movement. A click or vertical drag must not write automation.
            const auto start = e.getMouseDownPosition();
            if (! isRuler() || ! isEnabled() || ! hitTest (start.x, start.y)
                || ! e.mods.isLeftButtonDown() || e.mods.isPopupMenu()
                || std::abs (e.getDistanceFromDragStartX()) < 3) return;
            gesture = std::make_unique<ScopedDragNotification> (*this);
            onRail = true;
            last = e.mouseDownPosition;
            dragPosition = position();
            const auto bar = rail().toFloat();
            const float pointer = (last.x - bar.getX()) / bar.getWidth();
            if (! e.mods.isShiftDown() && std::abs (pointer - dragPosition) * bar.getWidth() > 8.f)
                dragPosition = jlimit (0.f, 1.f, pointer);
        }
        const auto delta = e.position - last;
        last = e.position;
        const bool horizontal = ! vertical();
        const float pixels = horizontal ? delta.x : -delta.y;
        if (pixels == 0) return;
        const float extent = onRail ? (float) (horizontal ? rail().getWidth() : rail().getHeight()) : 240.f;
        // Accumulate motion smaller than a single snapped tone step.
        dragPosition = jlimit (0.f, 1.f, dragPosition + pixels * (e.mods.isShiftDown() ? .12f : 1.f) / extent);
        apply (dragPosition);
    }

    void mouseUp (const MouseEvent&) override { gesture.reset(); }
    void mouseDoubleClick (const MouseEvent& e) override
    {
        if (isRuler() || ! isEnabled() || overMeter (e)) return;
        editing = false;
        entry.setVisible (false);
        plugin.setValue (id, controls[(size_t) id].initial);
    }
    void mouseWheelMove (const MouseEvent& e, const MouseWheelDetails& wheel) override
    {
        if (isRuler() || ! isEnabled() || editing || gesture || wheel.isInertial || overMeter (e)) return;
        const auto delta = std::abs (wheel.deltaX) > std::abs (wheel.deltaY) ? -wheel.deltaX : wheel.deltaY;
        if (delta == 0) return;
        if (wheel.isSmooth)
        {
            smoothScroll += delta;
            if (std::abs (smoothScroll) < .12f) return;
            smoothScroll = 0;
        }
        stepValue ((delta > 0) != wheel.isReversed ? 1 : -1, e.mods.isShiftDown());
    }

    bool keyPressed (const KeyPress& k) override
    {
        if (isRuler()) return false;
        const auto key = k.getKeyCode();
        if (key == KeyPress::homeKey || key == KeyPress::endKey)
        {
            plugin.setValue (id, key == KeyPress::homeKey ? 0.f : 1.f);
            return true;
        }
        if (key == KeyPress::leftKey || key == KeyPress::rightKey || key == KeyPress::upKey || key == KeyPress::downKey)
        {
            stepValue (key == KeyPress::leftKey || key == KeyPress::downKey ? -1 : 1, k.getModifiers().isShiftDown());
            return true;
        }
        return Slider::keyPressed (k);
    }

    void updateLevels (const std::array<float, 2>& values, float peak)
    {
        if (values == levels && peak <= heldPeak) return;
        levels = values;
        heldPeak = std::max (heldPeak, peak);
        repaint (0, 0, getWidth(), 30);
    }

    void recordPeak (float peak)
    {
        if (peak < .00001f && activeBars == 0) return;
        activeBars = peak >= .00001f ? (int) history.size() : activeBars - 1;
        history[cursor] = Decibels::gainToDecibels (peak, -100.f);
        cursor = (cursor + 1) % history.size();
        if (isVisible()) repaint();
    }

    void paint (Graphics& g) override
    {
        const float value = (float) getValue();
        const bool cut = isStrip();
        const Colour fg = cut ? ink : bone;
        if (isRuler())
        {
            paintRuler (g, value);
            return;
        }
        if (isTone()) paintFader (g, value);
        else if (id == gate) paintGate (g, value);
        else
        {
            auto b = rail();
            lettering (g, caption, { 0, 0, b.getX() - 7, getHeight() }, cut ? 16.f : 18.f, fg);
            if (isTrim() && g.getClipBounds().getBottom() <= 30)
            {
                paintMeter (g);
                return;
            }
            g.setColour (cut ? Colour (0xff90949d) : line);
            const int y = b.getCentreY();
            int x = b.getX() + roundToInt (value * b.getWidth());
            g.fillRect (b.getX(), y - 2, b.getWidth(), 5);
            auto start = id == hiCut ? b.getRight() : (isTrim() || id == whammy) ? b.getCentreX() : b.getX();
            g.setColour (cut ? ink : palette.accent);
            g.fillRect (std::min (x, start), y - 2, std::abs (x - start), 5);
            g.setColour (cut ? ink : bone);
            g.fillRect (x - 5, y - 10, 10, 21);
            if (isTrim()) paintMeter (g);
        }
        auto label = currentLabel (isMouseOverOrDragging());
        if (id == gate && value <= .00001f) label = "OFF";
        if (label == "Off") label = "OFF";
        lettering (g, label, valueBox(), isTone() ? 23.f : 18.f,
                   cut ? ink : id == gate || isMouseOverOrDragging() ? palette.accent : bone);
    }

private:
    bool isRuler() const { return id == drive || id == nylon; }
    bool isTone() const { return controls[(size_t) id].unit == Unit::tone; }
    bool isStrip() const { return isCut() || id == body || id == soften || id == bridge; }
    bool isTrim() const { return id == input || id == output; }
    bool overMeter (const MouseEvent& e) const
    {
        return isTrim() && e.y < 30 && e.x >= rail().getX() && ! e.mods.isPopupMenu();
    }

    void stepValue (int direction, bool fine)
    {
        const auto current = physical (id, (float) getValue());
        float step = 1;
        switch (controls[(size_t) id].unit)
        {
            case Unit::tone:      step = .1f; break;
            case Unit::scaled:    step = controls[(size_t) id].interval * (fine ? 1.f : 2.f); break;
            case Unit::trim:      step = fine ? .1f : .5f; break;
            case Unit::semitones: step = fine ? .1f : 1.f; break;
            case Unit::hertz:
            case Unit::crossover: step = fine ? 1.f : std::max (1.f, std::round (current * .03f)); break;
            default: break;
        }
        const auto next = normalise (id, current + step * direction);
        if (next != (float) getValue()) plugin.setValue (id, next);
    }
    bool isCut() const { return id == loCut || id == hiCut; }
    String currentLabel (bool precise) const
    {
        const float raw = (float) getValue();
        const auto text = display (id, raw);
        if (text == "Off" || (controls[(size_t) id].unit != Unit::hertz && id != frequency)) return text;
        const auto hz = physical (id, raw);
        return precise || hz < 1000 ? String (roundToInt (hz)) + " Hz" : text;
    }
    bool vertical() const { return id == gate || isTone(); }
    float position() const
    {
        const float raw = (float) getValue();
        return id == gate ? std::pow (raw, gateCurve) : raw;
    }
    void apply (float t)
    {
        t = jlimit (0.f, 1.f, t);
        setValue (id == gate ? normalise (gate, 88 * t - 100) : t, sendNotificationSync);
    }
    Rectangle<int> rail() const
    {
        if (isRuler()) return { 28, 273, 580, 71 };
        if (id == gate) return { 40, 49, getWidth() - 46, 113 };
        if (isTone()) return { 18, 55, getWidth() - 36, 150 };
        const int x = isTrim() ? 61 : isCut() ? 76 : isStrip() ? 91 : 128;
        return { x, (isTrim() ? 46 : getHeight() / 2) - 12, getWidth() - x - (isStrip() ? 81 : 105), 24 };
    }
    Rectangle<int> valueBox() const
    {
        if (isTone()) return { 6, 226, getWidth() - 12, 35 };
        if (id == gate) return { getWidth() - 101, 1, 101, 32 };
        const int w = isStrip() ? 76 : 94;
        return { getWidth() - w, isTrim() ? 30 : (getHeight() - 32) / 2, w, 32 };
    }
    void commit()
    {
        if (! editing) return;
        editing = false;
        auto text = entry.getText().trim();
        if (text != initialText && (text.containsAnyOf ("0123456789") || text.equalsIgnoreCase ("Off")))
            plugin.setValue (id, parse (id, text));
        entry.setVisible (false);
    }

    void paintRuler (Graphics& g, float value)
    {
        g.fillAll (palette.plate);
        art.stamp (g, caption, { 28, 25, 156, 30 }, palette.text);
        const auto amount = (int) physical (id, value);
        if (g.getClipBounds().intersects (Rectangle<int> { 21, 89, 314, 162 }))
            art.number (g, amount, palette.text);

        // A host can send fractional values between the model's whole-percent steps.
        if (id == nylon) value = amount * .01f;
        const auto bar = rail();
        if (! g.getClipBounds().intersects (bar.expanded (10, 3))) return;
        const int indicator = bar.getX() + roundToInt (bar.getWidth() * value);
        const int origin = id == nylon ? bar.getCentreX() : bar.getX();
        const int start = std::min (origin, indicator);
        const int end = std::max (origin, indicator);
        for (int i = 0; i < 80; ++i)
        {
            const int x = bar.getX() + roundToInt (bar.getWidth() * i / 80.f);
            const bool lit = x >= start && x < end;
            const int h = i % 4 == 0 || lit ? 24 : 16;
            g.setColour (lit ? palette.text : palette.text.withAlpha (.38f));
            g.fillRect (x, 311 - h, 5, h);
        }
        if (id == nylon)
        {
            g.setColour (palette.text);
            g.fillRect (bar.getCentreX() - 1, 282, 2, 34);
        }
        g.setColour (palette.marker);
        g.fillRect (indicator - 3, 281, 6, 35);
        Path cursorMark;
        cursorMark.addTriangle ((float) indicator, 280.f, indicator - 8.f, 271.f, indicator + 8.f, 271.f);
        g.fillPath (cursorMark);

        if (id == nylon)
        {
            g.setFont (type (18.f, true, .035f));
            g.setColour (amount == 0 ? palette.marker : palette.text);
            g.drawText ("CLEAN PICKUP", bar.getX(), 318, 190, 26, Justification::centredLeft);
            g.setColour (amount == 100 ? palette.marker : palette.text);
            g.drawText ("NYLON MODEL", bar.getRight() - 190, 318, 190, 26, Justification::centredRight);
            lettering (g, "EQUAL MIX", { bar.getCentreX() - 70, 318, 140, 26 }, 16.f,
                       amount == 50 ? palette.marker : palette.text);
        }
        else
            for (int i = 0; i <= 4; ++i)
                lettering (g, String (25 * i), { 10 + 145 * i, 318, 38, 26 }, 16, palette.text);
    }

    void paintMeter (Graphics& g)
    {
        auto b = rail();
        const bool overload = heldPeak >= 1.f;
        const auto dbPeak = Decibels::gainToDecibels (heldPeak, -100.f);
        const auto peakText = dbPeak <= -100 ? String ("--") : String (dbPeak, 1);
        const auto readout = valueBox().withY (2).withHeight (27);
        if (overload)
        {
            g.setColour (signalRed);
            g.fillRect (readout);
        }
        lettering (g, peakText + " dBFS", readout, 15.f, overload ? ink : pale);
        for (int ch = 0; ch < 2; ++ch)
        {
            float db = Decibels::gainToDecibels (levels[(size_t) ch], -60.f);
            int count = roundToInt ((db + 60) * .8f);
            for (int i = 0; i < 48; ++i)
            {
                const int x = b.getX() + b.getWidth() * i / 48;
                const int w = b.getX() + b.getWidth() * (i + 1) / 48 - x - 2;
                g.setColour (i < count ? (i >= 44 ? palette.accent : bone) : line);
                g.fillRect (x, 9 + ch * 10, w, 8);
            }
        }
        if (dbPeak > -60.f)
        {
            g.setColour (overload ? signalRed : palette.accent);
            const int x = b.getX() + roundToInt (jlimit (0.f, 1.f, 1.f + dbPeak / 60.f) * (b.getWidth() - 3));
            g.fillRect (x, 7, 3, 22);
        }
    }
    void paintFader (Graphics& g, float v)
    {
        static const char* electric[] { "WEIGHT", "BODY", "BITE", "EDGE" };
        static const char* acoustic[] { "ROUND", "WOOD", "PLUCK", "AIR" };
        const auto* role = id >= sheepLow ? acoustic[id - sheepLow] : electric[id - low];
        lettering (g, caption, getLocalBounds().withHeight (25), 19);
        lettering (g, role, { 0, 23, getWidth(), 18 }, 14, isMouseOverOrDragging() ? palette.accent : pale, false);
        const auto track = rail();
        const int x = track.getCentreX();
        const int y = track.getBottom() - roundToInt (v * track.getHeight());
        for (int i = 0; i <= 20; ++i)
        {
            const int tick = track.getY() + roundToInt (track.getHeight() * i / 20.f);
            const int size = i % 5 == 0 ? 17 : i % 2 == 0 ? 12 : 7;
            g.setColour (i % 5 == 0 ? muted : line);
            g.fillRect (x - 30 - size, tick, size, 1);
            g.fillRect (x + 30, tick, size, 1);
        }
        g.setColour (Colour (0xff2d2d31));
        g.fillRect (x - 24, track.getY(), 48, track.getHeight());
        g.setColour (palette.accent);
        g.fillRect (x - 24, std::min (y, track.getCentreY()), 48, std::abs (y - track.getCentreY()));
        g.setColour (pale);
        g.fillRect (x - 54, track.getCentreY(), 108, 1);
        g.setColour (ink);
        g.fillRect (x - 46, y - 13, 92, 26);
        g.setColour (isMouseOverOrDragging() ? palette.accent : bone);
        g.fillRect (x - 44, y - 11, 88, 22);
        g.setColour (ink);
        g.fillRect (x - 15, y - 2, 30, 4);
    }
    void paintGate (Graphics& g, float v)
    {
        art.stamp (g, "GATE", { 4, 6, 98, 21 }, bone);
        const auto bar = rail();
        auto yFor = [&] (float db) { return bar.getBottom() - roundToInt ((db + 100) * bar.getHeight() / 88); };
        for (int db : { -12, -36, -60, -84 })
        {
            const int y = yFor ((float) db);
            g.setColour (line);
            g.fillRect (bar.getX(), y, bar.getWidth(), 1);
            lettering (g, String (db), { 0, y - 10, 32, 20 }, 14, pale, false);
        }
        const int y = yFor (physical (gate, v));
        for (int i = 0; i < (int) history.size(); ++i)
        {
            auto h = history[(cursor + i) % history.size()];
            int start = jmax (bar.getY(), yFor (h));
            int x = bar.getX() + i * 4;
            g.setColour (muted);
            g.fillRect (x, start, 3, bar.getBottom() - start);
            if (start < y)
            {
                g.setColour (bone);
                g.fillRect (x, start, 3, y - start);
            }
        }
        g.setColour (palette.accent);
        g.fillRect (bar.getX(), y - 1, bar.getWidth(), 2);
        Path pointer;
        float right = (float) bar.getRight();
        pointer.addTriangle (right - 14, (float) y, right, y - 8.f, right, y + 8.f);
        g.fillPath (pointer);
    }

    int id;
    String caption;
    AmpProcessor& plugin;
    const Palette& palette;
    const Print& art;
    int activeBars = 0;
    size_t cursor = 0;
    std::array<float, 104> history {};
    std::array<float, 2> levels {};
    TextEditor entry;
    String initialText;
    float heldPeak = 0, smoothScroll = 0, dragPosition = 0;
    bool editing = false, onRail = false;
    juce::Point<float> last;
    std::unique_ptr<SliderParameterAttachment> attach;
    std::unique_ptr<ScopedDragNotification> gesture;
};

class Key final : public Button
{
public:
    enum Style { action, powerLight, selector, learn, mode, arrow, tuner, toggle, strip, amp,
                 page, pagePower, voice, graph };
    Key (String text, Style look, const Palette& colours, const Print& artwork)
        : Button (text), style (look), palette (colours), art (artwork)
    {
        setButtonText (text);
        setMouseCursor (MouseCursor::PointingHandCursor);
    }

    void connect (AmpProcessor& p, int index)
    {
        setClickingTogglesState (true);
        setComponentID (controls[(size_t) index].id);
        setName (controls[(size_t) index].name);
        attach = std::make_unique<ButtonParameterAttachment> (*p.params[(size_t) index], *this);
    }

    void paintButton (Graphics& g, bool hover, bool down) override
    {
        const bool on = getToggleState();
        auto box = getLocalBounds();
        const auto text = getButtonText().toUpperCase();
        auto fg = hover || down ? palette.accent : bone;
        int y = getHeight() / 2;
        int x = getWidth() / 2;
        if (style == graph)
        {
            fg = on || down ? palette.accent : hover ? bone : pale;
            lettering (g, text, box, 14.f, fg);
            if (on)
            {
                g.setColour (fg);
                g.fillRect (6, getHeight() - 2, getWidth() - 12, 2);
            }
            return;
        }
        if (style == voice)
        {
            const auto& theme = palettes[text == "SHEEP" ? 1 : 0];
            g.fillAll (on || down ? theme.plate : panelBlack);
            if (! on)
            {
                g.setColour (theme.accent);
                g.fillRect (0, getHeight() - (hover ? 4 : 2), getWidth(), hover ? 4 : 2);
            }
            lettering (g, text, box, 19.f, on || down ? theme.text : hover ? theme.accent : bone, true, .055f);
            return;
        }
        if (style == page || style == pagePower)
        {
            if (selected) g.fillAll (palette.plate);
            fg = selected ? palette.text : hover ? palette.accent : bone;
        }
        if (style == page)
        {
            const int width = text == "PITCH" || text == "COMP" ? 100 : text.length() == 6 ? 128 : 116;
            art.stamp (g, text, { 5, y - 10, width, 21 }, fg);
            if (selected || hover)
            {
                g.setColour (fg);
                g.drawArrow (Line<float> (143.f, (float) y, 166.f, (float) y), 2.f, 13.f, 7.f);
            }
            return;
        }
        if (style == powerLight)
        {
            g.setColour (on ? palette.accent : muted);
            Path ring;
            ring.addCentredArc ((float) x, (float) y, 11, 11, 0, .6f, 5.683f, true);
            g.strokePath (ring, PathStrokeType (hover ? 3.f : 2.5f));
            g.fillRect (x - 1, y - 14, 3, 14);
            return;
        }
        if (style == learn)
        {
            g.setColour (isEnabled() ? palette.accent : line);
            g.drawRect (box);
            g.fillRect (0, getHeight() - 5, roundToInt (getWidth() * progress), 5);
            lettering (g, progress > 0 ? "LISTENING    " + String (5 * (1 - progress), 1) + "s    /    CANCEL" : text,
                       box, 19, isEnabled() ? fg : muted);
            return;
        }
        if (style == strip) fg = ink;
        if (style == amp) fg = palette.text;
        if (style == amp || style == toggle || style == strip || style == pagePower)
        {
            const int start = style == pagePower ? 26 : 7;
            Rectangle<int> mark (start, y - 7, 14, 14);
            g.setColour (fg);
            g.drawRect (mark, 2);
            if (on)
            {
                g.setColour ((style == pagePower && selected) || style == amp ? fg : palette.accent);
                if (style == strip) g.setColour (ink);
                g.fillRect (mark);
            }
            if (style == pagePower) return;
            if (style == strip && text == "CAB IR")
                art.stamp (g, "CABIR", { 34, y - 11, 121, 22 }, ink);
            else
                lettering (g, text, box.withTrimmedLeft (25), 18, fg);
            return;
        }
        if (style == arrow)
        {
            float d = text == "NEXT" ? 1.f : -1.f;
            g.setColour (fg);
            g.drawLine (x - 4*d, y - 8.f, x + 4*d, (float) y, 2.f);
            g.drawLine (x + 4*d, (float) y, x - 4*d, y + 8.f, 2.f);
            return;
        }
        if (style == selector)
        {
            if (light) fg = ink;
            const float right = (float) getWidth() - 17;
            g.setColour (fg);
            g.drawLine (right - 6, y - 3.f, right, y + 3.f, 1.6f);
            g.drawLine (right, y + 3.f, right + 6, y - 3.f, 1.6f);
            lettering (g, text, box.withTrimmedRight (28).reduced (3, 0), 18, fg);
            return;
        }
        if (style == mode)
        {
            if (! isEnabled())
            {
                lettering (g, "MONO INPUT", box, 17, bone);
                return;
            }
            lettering (g, "MONO", box.removeFromLeft (80), 17, on ? muted : bone);
            lettering (g, "STEREO", box.removeFromRight (90), 17, on ? bone : muted);
            g.setColour (palette.accent);
            g.fillRect (on ? x + 2 : x - 13, y - 6, 11, 12);
            return;
        }
        if (on || down)
        {
            g.fillAll (palette.plate);
            fg = palette.text;
        }
        lettering (g, text, box.reduced (2), style == tuner ? 19.f : 16.f, fg);
    }

    float progress = 0;
    bool selected = false, light = false;

private:
    Style style;
    const Palette& palette;
    const Print& art;
    std::unique_ptr<ButtonParameterAttachment> attach;
};

class OptionStrip final : public Component
{
public:
    OptionStrip (RangedAudioParameter& param, const StringArray& labels,
                 const Palette& palette, const Print& art, Key::Style style)
        : attachment (param, [this] (float value)
          {
              for (int i = 0; i < buttons.size(); ++i)
                  buttons[i]->setToggleState (i == roundToInt (value), dontSendNotification);
              if (onChange) onChange();
          })
    {
        setComponentID (param.getParameterID());
        setName (param.getName (64));
        for (int i = 0; i < labels.size(); ++i)
        {
            auto* key = buttons.add (new Key (labels[i], style, palette, art));
            key->onClick = [this, i] { attachment.setValueAsCompleteGesture ((float) i); };
            addAndMakeVisible (key);
        }
        attachment.sendInitialUpdate();
    }

    void resized() override
    {
        for (int i = 0; i < buttons.size(); ++i)
        {
            const int x = getWidth() * i / buttons.size();
            const int right = getWidth() * (i + 1) / buttons.size();
            buttons[i]->setBounds (x + 2, 2, right - x - 4, getHeight() - 4);
        }
    }

    void enablementChanged() override
    {
        for (auto* key : buttons) key->setVisible (isEnabled());
        repaint();
    }

    void paint (Graphics& g) override
    {
        g.fillAll (ink);
        if (! isEnabled())
            lettering (g, inactiveText, getLocalBounds(), 15.f, pale);
        g.setColour (line);
        g.drawRect (getLocalBounds());
    }

    String inactiveText;
    std::function<void()> onChange;

private:
    OwnedArray<Key> buttons;
    ParameterAttachment attachment;
};

File presetRoot()
{
    return File::getSpecialLocation (File::commonApplicationDataDirectory)
        .getChildFile ("Odeholm Audio/thall amp");
}

class ReferenceReader final : public Thread
{
public:
    ReferenceReader (File f, unsigned revision)
        : Thread ("WORM reference audio"), file (std::move (f)), requestedAt (revision) {}
    ~ReferenceReader() override { stopThread (-1); }
    void run() override { status = ReferenceMeter::read (file, levels, this); }

    const File file;
    const unsigned requestedAt;
    ToneCurve levels {};
    Result status = Result::fail ("Could not start reference analysis");
};

// The edges stay attached to their automation lanes even when they cross.
class WarmDisplay final : public Component
{
public:
    explicit WarmDisplay (AmpProcessor& owner) : plugin (owner)
    {
        setComponentID ("warm_display");
        setName ("Warm saturation band");
        update();
    }
    ~WarmDisplay() override { finishDrag(); }

    void update()
    {
        const std::array<float, 4> next { value (warmA), value (warmB), value (warmDepth), value (warmOn) };
        if (next != values)
        {
            values = next;
            repaint();
        }
    }

    void paint (Graphics& g) override
    {
        const auto box = plot();
        const auto colour = values[3] >= .5f ? palettes[0].accent : muted;
        lettering (g, "BAND SATURATION", { 0, 0, 161, 24 }, 16, bone, true, .07f);
        lettering (g, values[3] < .5f ? "BYPASS" : "WARM  /  4x", { getWidth() - 110, 0, 110, 24 }, 15, colour);
        g.setColour (panelBlack);
        g.fillRect (box);
        g.setColour (line);
        for (int i = 1; i < 4; ++i) g.drawHorizontalLine (roundToInt (box.getY() + box.getHeight() * i / 4), box.getX(), box.getRight());
        for (int hz : { 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000 })
        {
            const int x = roundToInt (at (normalise (warmA, (float) hz)));
            g.setColour (line);
            g.drawVerticalLine (x, box.getY(), box.getBottom());
            lettering (g, hz >= 1000 ? String (hz / 1000) + "k" : String (hz),
                       { x - 20, getHeight() - 22, 40, 22 }, 14, pale);
        }
        const auto x1 = at (values[0]), x2 = at (values[1]);
        const auto left = std::min (x1, x2), right = std::max (x1, x2);
        const auto y = box.getBottom() - 7.f - values[2] * (box.getHeight() - 14.f);
        g.setColour (colour.withAlpha (.10f));
        g.fillRect (left, box.getY(), right - left, box.getHeight());
        g.setGradientFill (ColourGradient (colour.withAlpha (.62f), left, y,
                                           colour.withAlpha (.05f), left, box.getBottom(), false));
        g.fillRect (left, y, right - left, box.getBottom() - y);
        g.setColour (colour);
        g.drawLine (left, y, right, y, 2.f);
        for (auto x : { x1, x2 })
        {
            g.drawLine (x, box.getY(), x, box.getBottom(), 2.f);
            g.fillRoundedRectangle (x - 4, box.getCentreY() - 12, 8, 24, 3);
        }
        g.setColour (bone);
        g.fillEllipse ((left + right) * .5f - 5, y - 5, 10, 10);
    }

    void mouseMove (const MouseEvent& e) override
    {
        setMouseCursor (hit (e.position.x) == warmDepth ? MouseCursor::UpDownResizeCursor : MouseCursor::LeftRightResizeCursor);
    }
    void mouseDown (const MouseEvent& e) override
    {
        finishDrag();
        drag = hit (e.position.x);
        start = value (drag);
        plugin.params[(size_t) drag]->beginChangeGesture();
    }
    void mouseDrag (const MouseEvent& e) override
    {
        if (drag < 0) return;
        const auto change = drag == warmDepth ? -e.getDistanceFromDragStartY() / (plot().getHeight() - 14.f)
                                              : e.getDistanceFromDragStartX() / plot().getWidth();
        plugin.params[(size_t) drag]->setValueNotifyingHost (jlimit (0.f, 1.f, start + change));
        update();
    }
    void mouseUp (const MouseEvent&) override { finishDrag(); }

private:
    float value (int id) const { return plugin.params[(size_t) id]->getValue(); }
    Rectangle<float> plot() const { return getLocalBounds().toFloat().reduced (20, 28); }
    float at (float t) const { return plot().getX() + t * plot().getWidth(); }
    int hit (float x) const
    {
        const auto a = std::abs (x - at (value (warmA))), b = std::abs (x - at (value (warmB)));
        const auto radius = std::min (10.f, .3f * std::abs (at (value (warmA)) - at (value (warmB))));
        if (std::min (a, b) <= std::max (3.f, radius)) return a <= b ? warmA : warmB;
        return warmDepth;
    }
    void finishDrag()
    {
        if (drag >= 0) plugin.params[(size_t) drag]->endChangeGesture();
        drag = -1;
    }
    AmpProcessor& plugin;
    std::array<float, 4> values {};
    int drag = -1;
    float start = 0;
};

class Panel final : public Component, private Timer
{
    using Graph = OutputSpectrum::View;

    // The display order is independent of the parameter order in saved projects.
    struct ModuleRow
    {
        const char* title;
        int powerId;
        const char* meter;
        const char* labels[5];
    };
    static constexpr ModuleRow rows[] {
        { "WARM", warmOn, nullptr, {} },
        { "SHAPE", shapeOn, nullptr, {} },
        { "PITCH", pitchOn, nullptr, {} },
        { "COMP", compOn, "REDUCTION", { "THRESHOLD", "RATIO", "ATTACK", "RELEASE", "MAKEUP" } },
        { "CHORUS", chorusOn, "LFO", { "MIX", "RATE", "DEPTH", "DELAY", "WIDTH" } },
        { "REVERB", verbOn, "TAIL", { "MIX", "DECAY", "PRE-DELAY", "TONE", "WIDTH" } }
    };

public:
    explicit Panel (AmpProcessor& owner) : plugin (owner)
    {
        setSize (panelWidth, panelHeight);
        setOpaque (true);
        auto* voices = addOptions (voiceMode, { "Worm", "Sheep" }, { 274, 17, 214, 46 });
        addKey ("Previous", Key::arrow, { 502, 14, 38, 52 }, [this] { stepPreset (-1); });
        preset = addKey ("Default", Key::selector, { 540, 14, 196, 52 }, [this] { presetMenu(); });
        addKey ("Next", Key::arrow, { 736, 14, 38, 52 }, [this] { stepPreset (1); });
        addKey ("Save", Key::action, { 780, 21, 62, 38 }, [this] { choose (FileKind::save); });
        addKey ("Reset", Key::action, { 842, 21, 72, 38 }, [this] { resetSound(); });
        soundA = addKey ("A", Key::tuner, { 926, 21, 40, 38 }, [this] { switchSound (false); });
        soundB = addKey ("B", Key::tuner, { 968, 21, 40, 38 }, [this] { switchSound (true); });
        copyKey = addKey ("Copy", Key::action, { 1010, 21, 74, 38 }, [this]
        {
            plugin.copySound();
            advise (plugin.usingB() ? "Copied B to A" : "Copied A to B");
        });
        soundA->setTooltip ("Recall sound A");
        soundB->setTooltip ("Recall sound B");
        tunerKey = addKey ("Tuner", Key::tuner, { 1093, 21, 100, 38 }, [this]
        {
            plugin.engine.meters.tuningHz.store (0);
            plugin.engine.meters.tuner.store (tunerKey->getToggleState());
            repaint (535, 4, 206, 75);
        });
        tunerKey->setClickingTogglesState (true);
        addSwitch (power, "Main power", Key::powerLight, { 1199, 0, 81, 80 });

        const char* toneNames[] { "LOW", "MID", "HIGH", "PRESENCE" };
        const char* ampRoles[] { "Palm-mute weight and low-end saturation", "Note body and mid scoop",
                                 "Treble drive and chord definition", "Power amp feedback and pick edge" };
        const char* nylonRoles[] { "Roundness of the bass strings", "Hollow or forward mids",
                                   "Finger and nail definition", "Brilliance of the upper partials" };
        constexpr int cabY = cabTop + 9;
        for (int mode = 0; mode < 2; ++mode)
        {
            const bool acoustic = mode == 1;
            activeGroup = &sections[mode];
            addDial (acoustic ? nylon : drive, acoustic ? "NYLON" : "DRIVE", { 0, 80, 636, 355 });
            addSwitch (acoustic ? modelOn : ampOn, acoustic ? "Model" : "Amp", Key::amp, { 209, 97, 111, 47 });
            addSwitch (acoustic ? sheepDouble : doubleOn, "Double", Key::toggle, { 821, 97, 111, 44 })
                ->setTooltip ("Two takes from one guitar   |   Requires a stereo output");
            const int delay = acoustic ? sheepSpread : spread;
            addOptions (delay, plugin.params[(size_t) delay]->getAllValueStrings(), { 939, 99, 214, 40 })
                ->inactiveText = "STEREO OUT REQUIRED";
            for (int index = 0; index < 4; ++index)
            {
                const auto id = (acoustic ? sheepLow : low) + index;
                auto* dial = addDial (id, toneNames[index], { 704 + 139 * index, 151, 137, 265 });
                const auto hint = acoustic ? nylonRoles[index] : ampRoles[index];
                dial->setTooltip (String (hint) + "   |   0.1 per step   |   Shift for slower drag");
            }
            for (int row = 0; row < 3; ++row)
            {
                const int y = moduleTop + row * tabHeight;
                const int id = 3 * mode + row;
                const String title (rows[id].title);
                pageSwitches[id] = addSwitch (rows[id].powerId, title, Key::pagePower, { 0, y, 50, tabHeight - 1 });
                pageSwitches[id]->setTooltip ("Enable or bypass " + title);
                tabs[id] = addKey (title, Key::page, { 50, y, 188, tabHeight - 1 }, [this, id] { showPage (id); });
                tabs[id]->setTooltip ("Edit " + title + "   |   Click the square to switch the effect");
            }
        }
        activeGroup = nullptr;
        addKey ("Noon", Key::action, { 1178, 98, 88, 42 }, [this]
        {
            const int first = showingSheep ? sheepLow : low;
            for (int i = 0; i < 4; ++i) plugin.setValue (first + i, .5f);
        })->setTooltip ("Return Low, Mid, High and Presence to 5");

        outputSpectrum.setBounds (342, 99, 274, 239);
        addAndMakeVisible (outputSpectrum);
        graphs[Graph::spectrum] = addKey ("Spectrum", Key::graph, { 348, 102, 114, 29 }, [this] { selectGraph (Graph::spectrum); });
        graphs[Graph::eq] = addKey ("EQ", Key::graph, { 462, 102, 55, 29 }, [this] { selectGraph (Graph::eq); });
        graphs[Graph::match] = addKey ("Profiles", Key::graph, { 517, 102, 93, 29 }, [this]
        {
            showPage (profilePage);
            selectGraph (Graph::match);
        });
        graphs[Graph::spectrum]->setTooltip ("Live output spectrum   |   20 Hz - 16 kHz, 60 dB range, 1.5 dB/oct display tilt");
        graphs[Graph::match]->setTooltip ("Edit Reference or DI correction and view its EQ curve");
        selectGraph (Graph::spectrum);

        activeGroup = &sections[0];
        addSwitch (cabOn, "Cab IR", Key::strip, { 21, cabY, 171, 60 });
        cab = addKey ("Internal Cab", Key::selector, { 215, cabY, 242, 60 }, [this] { cabMenu(); });
        cab->light = true;
        addDial (loCut, "LO CUT", { 480, cabY, 319, 60 });
        addDial (hiCut, "HI CUT", { 812, cabY, 319, 60 });
        addSwitch (loFi, "Lo-Fi", Key::strip, { 1152, cabY, 102, 60 });
        activeGroup = &sections[1];
        addDial (body, "BODY", { 15, cabY, 399, 60 })->setTooltip ("Resonance and weight of the soundboard");
        addDial (soften, "SOFTEN", { 440, cabY, 399, 60 })->setTooltip ("Soften pick attacks and tame string noise");
        addDial (bridge, "BLEND", { 866, cabY, 399, 60 })->setTooltip ("Blend in a brighter, piezo-like bridge signal");

        activeGroup = &pages[0];
        band.setBounds (254, moduleTop + 15, 483, 189);
        addAndMakeVisible (band);
        activeGroup->add (&band);
        addDial (warmA, "EDGE A", { 780, moduleTop + 20, 482, 55 });
        addDial (warmB, "EDGE B", { 780, moduleTop + 81, 482, 55 });
        addDial (warmDepth, "DEPTH", { 780, moduleTop + 142, 482, 55 })
            ->setTooltip ("Drive the selected band with automatic compensation");
        activeGroup = &pages[profilePage];
        addSwitch (matchOn, "EQ", Key::toggle, { 262, moduleTop + 18, 74, 41 });
        refTab = addKey ("Reference", Key::tuner, { 340, moduleTop + 18, 143, 41 }, [this] { editProfile (false); });
        diTab = addKey ("DI Profile", Key::tuner, { 486, moduleTop + 18, 135, 41 }, [this] { editProfile (true); });
        addKey ("Clear", Key::action, { 637, moduleTop + 18, 91, 41 }, [this]
        {
            if (plugin.editDI.load()) plugin.clearTone();
            else
            {
                reader.reset();
                plugin.clearReference();
            }
            syncLabels();
            advise (plugin.editDI.load() ? "DI profile cleared" : "Reference and its correction cleared");
            notifyStateChange();
        });
        activeGroup = &referencePage;
        refFile = addKey ("Load reference", Key::selector, { 266, moduleTop + 66, 462, 54 }, [this]
        {
            if (reader)
            {
                reader.reset();
                syncLabels();
                advise ("Analysis cancelled");
            }
            else choose (FileKind::reference);
        });
        refLearn = addKey ("Capture 5 s", Key::learn, { 266, moduleTop + 134, 462, 61 }, [this] { learn (false); });
        refCompare = addOptions (referenceOn, { "BEFORE", "AFTER" }, { 780, moduleTop + 18, 462, 41 });
        refCompare->inactiveText = "POST CAB   /   REFERENCE EQ";
        addDial (referenceAmount, "AMOUNT", { 780, moduleTop + 70, 482, 60 });
        addDial (referenceSmooth, "SMOOTH", { 780, moduleTop + 136, 482, 60 });
        activeGroup = &diPage;
        profile = addKey ("No profile", Key::selector, { 266, moduleTop + 66, 462, 54 }, [this] { toneMenu(); });
        learnButton = addKey ("Learn tone", Key::learn, { 266, moduleTop + 134, 462, 61 }, [this] { learn (true); });
        learnButton->setButtonText ("Learn DI    /    5 s");
        addDial (amount, "AMOUNT", { 780, moduleTop + 70, 482, 60 });
        addDial (smooth, "SMOOTH", { 780, moduleTop + 136, 482, 60 });
        activeGroup = &pages[1];
        detector = addDial (gate, "GATE", { 266, moduleTop + 19, 462, 181 });
        detector->setTooltip ("DI peak history   |   Drag the gate threshold vertically");
        addDial (chug, "CHUG", { 780, moduleTop + 20, 482, 55 });
        addDial (frequency, "FREQ", { 780, moduleTop + 81, 482, 55 });
        addDial (dirt, "LOW DIRT", { 780, moduleTop + 142, 482, 55 });
        activeGroup = &pages[2];
        addDial (whammy, "WHAMMY", { 260, moduleTop + 37, 468, 64 });
        addSwitch (cleanse, "Cleanse", Key::toggle, { 276, moduleTop + 122, 140, 49 });
        addSwitch (parallel, "Parallel", Key::toggle, { 436, moduleTop + 122, 150, 49 });
        addSwitch (latency, "Fast", Key::toggle, { 612, moduleTop + 122, 108, 49 });
        addDial (thicken, "THICKEN", { 780, moduleTop + 36, 482, 60 });
        addDial (pitchCut, "HI CUT", { 780, moduleTop + 118, 482, 60 });
        const Rectangle<int> positions[] {
            { 266, moduleTop + 81, 462, 55 }, { 266, moduleTop + 142, 462, 55 },
            { 780, moduleTop + 20, 482, 55 }, { 780, moduleTop + 81, 482, 55 },
            { 780, moduleTop + 142, 482, 55 }
        };
        for (int row = 0; row < 3; ++row)
        {
            const auto& effect = rows[row + 3];
            activeGroup = &pages[row + 3];
            for (int i = 0; i < 5; ++i)
                addDial (effect.powerId + 1 + i, effect.labels[i], positions[i]);
        }
        activeGroup = nullptr;

        if (plugin.standalone())
        {
            source = addKey ("Input 1  |  Mono", Key::selector, { 14, 742, 195, 54 }, [this] { inputMenu(); });
            source->setName ("Guitar input");
            source->setTooltip ("Select the input jack. Mono plays through both outputs.");
        }
        else
        {
            channelMode = addSwitch (stereo, "Mono / Stereo", Key::mode, { 14, 742, 195, 54 });
            latencyKey = addKey ("Low Latency", Key::graph, { 620, 807, 142, 30 }, [this]
            {
                plugin.setLowLatency (! plugin.lowLatency());
                latencyKey->setToggleState (plugin.lowLatency(), dontSendNotification);
                notifyStateChange();
                showLatencyMode();
            });
            latencyKey->setTooltip ("Low latency monitoring for this insert. Upward shifts need extra lookahead.");
        }
        autoInput = addKey ("Auto gain", Key::action, { 212, 749, 114, 40 }, [this]
        {
            auto& adjustment = plugin.engine.inputAdjustment;
            if (adjustment.state.exchange (InputAdjustment::idle) != InputAdjustment::idle)
            {
                advise ("Input measurement cancelled");
                return;
            }
            adjustment.remainingTenths.store (30);
            adjustment.state.store (InputAdjustment::start);
            advise ("Strum and palm mute for 3 seconds     |     Click again to cancel");
        });
        autoInput->setTooltip ("Play your loudest attacks for 3 seconds to set the peak near -12 dBFS");
        inMeter = addDial (input, "IN", { 344, 738, 445, 62 });
        outMeter = addDial (output, "OUT", { 808, 738, 455, 62 });
        voices->onChange = [this] { syncMode(); };
        status = idleText;
        scanPresets();
        syncLabels();
        startTimerHz (30);
    }
    ~Panel() override
    {
        plugin.engine.inputAdjustment.state.store (InputAdjustment::idle);
        plugin.engine.capture.cancel();
        plugin.engine.reference.cancel();
        stopTimer();
        plugin.engine.meters.tuner.store (false);
    }

    void loadFile (const File& f, Point<int> drop = {})
    {
        if (showingSheep && f.hasFileExtension ("wav;aiff;aif;flac;odtp"))
        {
            advise ("Select WORM to load cabinet files or Match profiles");
            return;
        }
        const bool audio = f.hasFileExtension ("wav;aiff;aif;flac");
        const bool overProfiles = graphs[Graph::match]->getBounds().contains (drop)
                               || (profilesVisible() && moduleBody.contains (drop));
        if (audio && overProfiles)
        {
            if (! profilesVisible()) showPage (profilePage);
            editProfile (false);
            loadReference (f);
            return;
        }
        // A drop on the former MATCH slot must not replace the current IR.
        if (audio && (tabs[0]->getBounds().contains (drop) || (tabs[0]->selected && moduleBody.contains (drop))))
        {
            advise ("Drop a reference on PROFILES or a cabinet impulse on CAB IR");
            return;
        }
        bool ok = false;
        if (f.hasFileExtension ("odtp"))
            ok = plugin.loadTone (f);
        else if (audio)
            ok = plugin.loadCab (f);
        else
            ok = plugin.openPreset (f);
        advise (ok ? "Loaded  " + f.getFileName() : "Could not load  " + f.getFileName());
        syncLabels();
        if (ok) notifyStateChange();
    }

    void paint (Graphics& g) override
    {
        g.fillAll (ink);
        art->stamp (g, "BLESSED", { 23, 22, 217, 36 }, bone);
        g.setColour (line);
        for (int x : { 262, 500, 777, 918, 1086, 1198 }) g.fillRect (x, 16, 1, 48);
        g.setColour (panelBlack);
        g.fillRect (636, 80, 644, 355);
        g.setColour (line);
        for (int x : { 813, 1166 }) g.fillRect (x, 101, 1, 36);
        if (ampStatus.isEmpty())
            art->stamp (g, "TONE", { 666, 105, 131, 28 }, bone);
        else
        {
            g.setColour (palette.plate);
            g.fillRect (666, 105, 131, 28);
            lettering (g, ampStatus, { 666, 105, 131, 28 }, 16, palette.text);
        }
        for (int i = 0; i < 3; ++i)
            lettering (g, String (10 - 5 * i),
                       { 660, 194 + 75 * i, 41, 24 }, 15, pale, false);
        g.setColour (palette.strip);
        g.fillRect (0, cabTop, panelWidth, cabHeight);
        g.setColour (muted);
        if (showingSheep)
        {
            for (int x : { 427, 853 }) g.fillRect (x, cabTop + 18, 1, 42);
        }
        else
            for (int x : { 202, 465, 805, 1144 }) g.fillRect (x, cabTop + 18, 1, 42);
        g.setColour (panelBlack);
        g.fillRect (0, moduleTop, 238, moduleHeight);
        g.fillRect (0, 806, panelWidth, 32);
        g.setColour (line);
        for (int i : { 1, 2 }) g.fillRect (0, moduleTop + i * tabHeight - 1, 238, 1);
        g.fillRect (238, moduleTop, 1, moduleHeight);
        g.fillRect (752, moduleTop + 22, 1, 175);
        g.fillRect (0, moduleTop + moduleHeight - 1, panelWidth, 1);
        if (showingSheep) drawEffectDisplay (g);
        if (profilesVisible() && plugin.editDI.load())
            lettering (g, "PRE AMP   /   DI NORMALISATION", { 780, moduleTop + 18, 462, 41 }, 15, pale);
        g.setColour (line);
        for (int x : { 333, 800 }) g.fillRect (x, 747, 1, 44);
        const int hintWidth = latencyKey != nullptr ? 600 : 748;
        if (peakTicks > 0)
            lettering (g, "DI PEAK   |   Input reached 0 dBFS. Lower the interface gain and check again.",
                       { 14, 807, hintWidth, 30 }, 15, signalRed);
        else
            lettering (g, status, { 14, 807, hintWidth, 30 }, 15, pale, false);
        lettering (g, timing, { 775, 807, 186, 30 }, 15, pale, false);
        lettering (g, "BLESSED   /   " + String (JucePlugin_VersionString), { 970, 807, 180, 30 }, 15, bone);
        lettering (g, showingSheep ? "SHEEP" : "WORM", { 1152, 807, 108, 30 }, 16, palette.accent, true, .10f);
        if (plugin.engine.meters.tuner.load()) drawTuner (g);
    }

private:
    // The host cannot infer edits to embedded IRs or profiles from automation.
    // Only notify for user edits, not host recall.
    void notifyStateChange()
    {
        plugin.updateHostDisplay (AudioProcessor::ChangeDetails().withNonParameterStateChanged (true));
    }

    void resetSound()
    {
        plugin.restoreDefaults();
        syncLabels();
        notifyStateChange();
    }

    static constexpr int profilePage = 6;
    bool profilesVisible() const { return ! showingSheep && lastPage[0] == profilePage; }

    void showPage (int selected)
    {
        lastPage[showingSheep ? 1 : 0] = selected;
        for (int i = 0; i < 6; ++i)
        {
            tabs[i]->selected = pageSwitches[i]->selected = i == selected;
            for (auto* item : pages[i]) item->setVisible (i == selected);
        }
        for (auto* item : pages[profilePage]) item->setVisible (profilesVisible());
        if (selected == 0 && graphs[Graph::match]->getToggleState()) selectGraph (Graph::spectrum);
        displayProfile();
        if (showingSheep) updateEffectDisplay();
        adviceTicks = 0;
        repaint (0, moduleTop, panelWidth, moduleHeight);
    }

    void selectGraph (Graph graph)
    {
        for (int i = 0; i < 3; ++i)
            graphs[i]->setToggleState (i == graph, dontSendNotification);
        outputSpectrum.selectView (graph);
        adviceTicks = 0;
    }

    void editProfile (bool di)
    {
        const bool changed = plugin.editDI.exchange (di) != di;
        displayProfile();
        adviceTicks = 0;
        if (changed) notifyStateChange();
    }

    void displayProfile()
    {
        const bool di = plugin.editDI.load();
        refTab->setToggleState (! di, dontSendNotification);
        diTab->setToggleState (di, dontSendNotification);
        for (auto* item : referencePage) item->setVisible (profilesVisible() && ! di);
        for (auto* item : diPage) item->setVisible (profilesVisible() && di);
        repaint (moduleBody);
    }

    void learn (bool di)
    {
        auto& capture = di ? plugin.engine.capture : plugin.engine.reference;
        if (capture.request.load() != 0)
        {
            capture.cancel();
            advise ("Capture cancelled");
            return;
        }
        const auto v = plugin.parameterValues();
        if (v[bypass] >= .5f || v[power] < .5f)
        {
            advise ("Enable WORM to start capturing audio");
            return;
        }
        if (di) plugin.learnTone();
        else if (reader || ! plugin.learnReference())
        {
            advise ("Load a processed guitar recording first");
            return;
        }
        advise (di ? "Play your guitar for 5 seconds   |   Click again to cancel"
                   : "Play the same riff for 5 seconds   |   Click again to cancel");
    }

    void loadReference (const File& file)
    {
        plugin.engine.reference.cancel();
        reader = std::make_unique<ReferenceReader> (file, plugin.engine.reference.revision.load());
        reader->startThread (Thread::Priority::low);
        syncLabels();
        advise ("Analysing reference guitar   |   Click the file name to cancel");
    }

    void checkReader()
    {
        if (! reader) return;
        if (reader->requestedAt != plugin.engine.reference.revision.load())
        {
            reader.reset();
            syncLabels();
            return;
        }
        if (reader->isThreadRunning()) return;
        auto job = std::move (reader);
        if (job->status.failed()) advise (job->status.getErrorMessage());
        else if (plugin.setReference (job->levels, job->file.getFileNameWithoutExtension(), job->requestedAt))
        {
            advise ("Reference ready   |   Click CAPTURE and play the same riff");
            notifyStateChange();
        }
        syncLabels();
    }

    void updateEffectDisplay()
    {
        const int base = rows[lastPage[1]].powerId;
        std::array<float, 7> values {};
        for (int i = 0; i < 6; ++i)
            values[(size_t) i] = physical (base + i, plugin.params[(size_t) (base + i)]->getValue());
        if (base == compOn)
            values.back() = std::round (10.f * plugin.engine.meters.compressionDb.load()) / 10.f;
        if (values == displayValues) return;
        displayValues = values;
        repaint (266, moduleTop + 16, 462, 61);
    }

    void drawEffectDisplay (Graphics& g)
    {
        const auto box = Rectangle<int> (266, moduleTop + 20, 462, 55);
        if (! g.getClipBounds().intersects (box)) return;
        const auto& effect = rows[lastPage[1]];
        const auto& v = displayValues;
        const Colour colour = v[0] > 0 ? palette.accent : muted;
        lettering (g, effect.meter, box.withWidth (121), 16, pale);
        const auto graph = box.withTrimmedLeft (128).withTrimmedRight (105).reduced (0, 5);
        auto value = box.withWidth (94).withRightX (box.getRight());
        const int x = graph.getX(), y = graph.getCentreY(), w = graph.getWidth();
        if (effect.powerId == compOn)
        {
            const float reduction = v.back();
            for (int i = 0; i < 32; ++i)
            {
                g.setColour (reduction > .5f * i ? colour : line);
                const int start = x + w * i / 32;
                g.fillRect (start, y - 7, x + w * (i + 1) / 32 - start - 2, 14);
                if (i % 8 == 0)
                {
                    g.setColour (muted);
                    g.fillRect (start, y + 11, 1, 5);
                }
            }
            lettering (g, String (reduction > 0 ? -reduction : 0.f, 1) + " dB", value, 17, colour);
            return;
        }
        if (effect.powerId == verbOn)
        {
            // Show the RT60 envelope over the full range of the decay control.
            const float tail = v[2] / controls[verbDecay].maximum;
            g.setColour (line);
            g.fillRect (x, y + 15, w, 1);
            for (int i = 0; i < 56; ++i)
            {
                const float t = i / 56.f;
                const float height = std::max (0.f, 1.f - t / tail);
                g.setColour (height > 0 ? colour : line);
                g.fillRect (x + i * w / 56, y + 13 - roundToInt (height * 30), 2, 2 + roundToInt (height * 30));
            }
            lettering (g, "-60 dB", value, 17, pale);
            return;
        }

        g.setColour (line);
        g.fillRect (x, y, w, 1);
        for (int channel = plugin.hasStereoOutput() ? 1 : 0; channel >= 0; --channel)
        {
            Path lfo;
            for (int i = 0; i <= w; ++i)
            {
                const float phase = MathConstants<float>::twoPi * v[2] * i * 3.f / w + channel * v[5] * .0125f;
                const float pos = y - std::sin (phase) * v[3] * .19f;
                if (i == 0) lfo.startNewSubPath ((float) x, pos);
                else lfo.lineTo ((float) (x + i), pos);
            }
            g.setColour (channel == 0 ? colour : Colour (0xff475bb6));
            g.strokePath (lfo, PathStrokeType (2.f));
        }
        lettering (g, "3 s VIEW", value, 15, pale);
    }

    void syncMode()
    {
        const bool sheep = plugin.isSheep();
        if (modeInitialised && showingSheep == sheep) return;
        modeInitialised = true;
        showingSheep = sheep;
        const int index = sheep ? 1 : 0;
        palette = palettes[(size_t) index];
        popupTheme.setColour (PopupMenu::highlightedBackgroundColourId, palette.plate);
        popupTheme.setColour (PopupMenu::highlightedTextColourId, palette.text);
        if (sheep)
        {
            reader.reset();
            plugin.engine.capture.cancel();
            plugin.engine.reference.cancel();
            if (graphs[Graph::match]->getToggleState()) selectGraph (Graph::spectrum);
        }
        for (int mode = 0; mode < 2; ++mode)
            for (auto* control : sections[mode]) control->setVisible (mode == index);
        graphs[Graph::match]->setVisible (! sheep);
        graphs[Graph::spectrum]->setBounds (348, 102, sheep ? 146 : 114, 29);
        graphs[Graph::eq]->setBounds (sheep ? 494 : 462, 102, sheep ? 116 : 55, 29);
        graphs[Graph::eq]->setTooltip (sheep ? "Small-signal response of the nylon model, bridge and Tone"
                                            : "Small-signal Tone relative to noon, plus profile EQ and the two output cuts");
        showPage (lastPage[index]);
        updateModeControls();
        outputSpectrum.update();
        repaint();
    }

    void updateModeControls()
    {
        const bool dry = plugin.params[bypass]->getValue() >= .5f || plugin.params[power]->getValue() < .5f;
        const bool enabled = plugin.params[showingSheep ? modelOn : ampOn]->getValue() >= .5f;
        const String label = dry ? "BYPASS" : enabled ? "" : showingSheep ? "MODEL OFF" : "AMP OFF";
        if (ampStatus != label)
        {
            ampStatus = label;
            repaint (662, 101, 139, 36);
        }
        const int first = showingSheep ? sheepLow : low;
        for (int i = 0; i < 4; ++i)
            parameterViews[(size_t) (first + i)]->setAlpha (ampStatus.isEmpty() ? 1.f : .5f);
        if (showingSheep)
        {
            parameterViews[nylon]->setAlpha (! dry && enabled ? 1.f : .65f);
            const bool strings = ! dry && enabled && physical (nylon, plugin.params[nylon]->getValue()) > 0;
            const bool soundboard = strings && physical (bridge, plugin.params[bridge]->getValue()) < 100;
            parameterViews[body]->setAlpha (soundboard ? 1.f : .5f);
            parameterViews[soften]->setAlpha (soundboard ? 1.f : .5f);
            parameterViews[bridge]->setAlpha (strings ? 1.f : .5f);
            updateEffectDisplay();
        }
        const bool stereoOut = plugin.hasStereoOutput();
        const int enable = showingSheep ? sheepDouble : doubleOn;
        const int delay = showingSheep ? sheepSpread : spread;
        parameterViews[(size_t) enable]->setAlpha (stereoOut && ! dry ? 1.f : .5f);
        const bool doubleActive = stereoOut && ! dry && plugin.params[(size_t) enable]->getValue() >= .5f;
        parameterViews[(size_t) delay]->setAlpha (doubleActive ? 1.f : .72f);
    }

    enum class FileKind { preset, save, cabinet, tone, reference };
    Key* addKey (String name, Key::Style style, Rectangle<int> bounds, std::function<void()> callback)
    {
        auto* key = keys.add (new Key (name, style, palette, *art));
        key->setBounds (bounds);
        key->onClick = std::move (callback);
        addAndMakeVisible (*key);
        if (activeGroup != nullptr) activeGroup->add (key);
        return key;
    }
    Key* addSwitch (int id, String title, Key::Style style, Rectangle<int> bounds)
    {
        auto* key = addKey (title, style, bounds, {});
        key->connect (plugin, id);
        parameterViews[(size_t) id] = key;
        return key;
    }
    OptionStrip* addOptions (int id, const StringArray& labels, Rectangle<int> bounds)
    {
        const auto style = id == voiceMode ? Key::voice : Key::tuner;
        auto* strip = options.add (new OptionStrip (*plugin.params[(size_t) id], labels, palette, *art, style));
        strip->setBounds (bounds);
        parameterViews[(size_t) id] = strip;
        addAndMakeVisible (*strip);
        if (activeGroup != nullptr) activeGroup->add (strip);
        return strip;
    }
    Dial* addDial (int id, String name, Rectangle<int> bounds)
    {
        auto* dial = dials.add (new Dial (plugin, id, name, palette, *art));
        parameterViews[(size_t) id] = dial;
        dial->setBounds (bounds);
        addAndMakeVisible (*dial);
        if (activeGroup != nullptr) activeGroup->add (dial);
        return dial;
    }
    void drawTuner (Graphics& g)
    {
        auto hz = plugin.engine.meters.tuningHz.load();
        if (hz < 24)
        {
            lettering (g, "Play a single string", { 540, 20, 196, 38 }, 15, pale);
            return;
        }
        float note = 69 + 12 * std::log2 (hz / 440.f);
        int midi = roundToInt (note);
        auto label = MidiMessage::getMidiNoteName (midi, true, true, 3);
        int cents = roundToInt (100 * (note - midi));
        auto colour = std::abs (cents) < 4 ? Colour (0xff90d4ad) : palette.accent;
        lettering (g, label, { 538, 19, 43, 38 }, 23, colour, true);
        lettering (g, (cents > 0 ? "+" : "") + String (cents) + " ct", { 678, 19, 58, 38 }, 15, colour);
        for (int n = -10; n <= 10; ++n)
        {
            float x = (float) (629 + n * 4);
            g.setColour (n == 0 ? bone : muted);
            float h = n % 5 == 0 ? 8.f : 4.f;
            g.drawLine (x, 39 - h, x, 39 + h, 1.f);
        }
        g.setColour (colour);
        g.fillEllipse (625 + cents * .8f, 35, 8, 8);
    }

    void updateAutoInput()
    {
        auto& a = plugin.engine.inputAdjustment;
        auto state = a.state.load();
        const bool pending = state == InputAdjustment::start || state == InputAdjustment::listening;
        autoInput->setButtonText (pending ? String (a.remainingTenths.load() * .1, 1) + " s" : "Auto gain");
        if (pending || state == InputAdjustment::idle) return;
        if (! a.state.compare_exchange_strong (state, InputAdjustment::idle)) return;
        if (state == InputAdjustment::atLimit)
        {
            advise ("Input reached full scale     |     Lower your interface gain and repeat Auto gain");
            return;
        }
        if (state == InputAdjustment::tooQuiet)
        {
            advise ("Input too quiet     |     Check your guitar input and try again");
            return;
        }
        const float next = normalise (input, a.adjustedDb.load());
        plugin.setValue (input, next);
        advise ("Input adjusted to " + display (input, next) + "     |     Target peak -12 dBFS");
    }

    String controlHint() const
    {
        auto value = [this] (int id) { return physical (id, plugin.params[(size_t) id]->getValue()); };
        auto over = [this] (int id)
        {
            auto* view = parameterViews[(size_t) id];
            return view != nullptr && view->isVisible() && view->isMouseOverOrDragging (true);
        };
        if (latencyKey != nullptr && latencyKey->isMouseOver())
            return plugin.timingFor (plugin.parameterValues()) == Engine::Timing::up
                ? "Low latency   /   Extra lookahead for pitch up"
                : "LOW LATENCY   |   Switch before recording. Your DAW may recalculate timing.";
        if (plugin.audioInterface.warning.isNotEmpty()) return plugin.audioInterface.warning;
        if (value (bypass) > 0) return "HOST BYPASS   |   Enable the insert in your DAW to hear processing";
        if (value (power) == 0) return "POWER OFF   |   Turn on Blessed to hear processing";
        if (graphs[Graph::spectrum]->isMouseOver()) return "SPECTRUM   |   Output and recent history   |   20 Hz - 16 kHz, 60 dB range, 1.5 dB/oct display tilt";
        if (graphs[Graph::eq]->isMouseOver())
            return showingSheep ? "EQ   |   Small-signal response of the soundboard, bridge and Tone"
                                : "EQ   |   Small-signal Tone relative to 5.0, profile EQ and output cuts";
        if (graphs[Graph::match]->isMouseOver()) return "PROFILES   |   Edit Reference or DI correction";
        if (over (doubleOn) || over (spread) || over (sheepDouble) || over (sheepSpread))
        {
            if (! plugin.hasStereoOutput()) return "DOUBLE   |   Select a stereo output to enable doubling";
            if (value (showingSheep ? sheepDouble : doubleOn) == 0) return "DOUBLE   |   Turn on for stereo width from a single guitar";
            return "DOUBLE   |   6 ms tight     12 ms natural     24 ms loose";
        }
        if (over (input) || over (output))
            return "Click the meter to clear its peak   |   Scroll to adjust gain   |   Shift for 0.1 dB";
        if (over (voiceMode)) return "WORM   /   High gain        SHEEP   /   Nylon acoustic        Both sounds keep their settings";
        if (showingSheep)
        {
            if (value (modelOn) == 0) return "MODEL OFF   |   The clean input goes straight to the effects";
            if (over (nylon))
                return nylonPosition (plugin.params[nylon]->getValue()).toUpperCase()
                     + "   |   Left for pickup, right for nylon   |   Shift for fine control";
            if (value (nylon) == 0 && (over (body) || over (soften) || over (bridge)))
                return "Slide towards NYLON MODEL to hear BODY, SOFTEN and BLEND";
            if ((over (body) || over (soften)) && value (bridge) == 100)
                return "Reduce BLEND to hear the soundboard";
            if (over (body)) return "BODY   |   Controls the low resonance of the soundboard";
            if (over (soften)) return "SOFTEN   |   Round off the pick transient and reduce string noise";
            if (over (bridge)) return "BLEND   |   Bring in a bright, direct bridge signal alongside the soundboard";
            const auto effect = rows[lastPage[1]].powerId;
            if (effect == compOn)
                return value (compOn) > 0 ? "COMP   |   Set the threshold for 2 to 4 dB of gain reduction on stronger notes"
                                         : "COMP OFF   |   Click the square beside COMP to enable compression";
            if (! plugin.hasStereoOutput() && (over (verbWidth) || over (chorusWidth)))
                return "WIDTH   |   Select a stereo output to control the stereo image";
            if (effect == verbOn)
                return value (verbOn) > 0 ? "REVERB   |   Decay sets the time for the tail to fall by 60 dB"
                                         : "REVERB OFF   |   Click the square beside REVERB to enable it";
            return value (chorusOn) > 0 ? "CHORUS   |   Rate sets the speed of the pitch movement, Depth sets its range"
                                       : "CHORUS OFF   |   Click the square beside CHORUS to enable it";
        }
        if (value (ampOn) == 0 && (over (drive) || over (low) || over (mid) || over (high) || over (presence)))
            return "AMP OFF   |   Enable AMP to hear Drive and Tone";
        if (over (drive)) return "DRIVE   |   Drag the scale left or right   |   Hold Shift for slower movement";

        const bool shifting = value (whammy) != 0;
        const bool cleaning = value (pitchOn) > 0 && shifting && value (cleanse) > 0;
        const bool octave = value (thicken) > 0;
        if (tabs[0]->selected)
        {
            if (value (warmOn) == 0) return "WARM OFF   |   Click the square next to WARM to enable saturation";
            if (std::abs (value (warmA) - value (warmB)) < .01f) return "WARM   |   Separate the two edges to select a band";
            return "WARM   |   Drag edges left/right for frequency, centre up/down for depth";
        }
        if (profilesVisible())
        {
            if (reader) return "Analysing reference guitar   |   Click the file name to cancel";
            if (value (matchOn) == 0) return "PROFILES OFF   |   Click EQ beside Reference to enable correction";
            if (! plugin.editDI.load())
            {
                const auto ref = plugin.engine.reference.readProfile();
                if (! ref.hasTarget) return "REFERENCE   |   Load or drop an isolated wet guitar WAV, AIFF or FLAC here";
                if (! ref.enabled) return "CAPTURE   |   Play the same riff for 5 seconds through your current amp";
                if (value (referenceOn) == 0) return "BEFORE   |   Click AFTER to hear the reference correction";
                if (value (referenceAmount) == 0) return "REFERENCE   |   Raise AMOUNT to hear the correction";
                if (over (referenceSmooth)) return "SMOOTH   |   Blend neighbouring bands to soften narrow changes";
                return "AFTER   |   AMOUNT blends in the correction. BEFORE bypasses only the reference EQ";
            }
            if (! plugin.engine.capture.readProfile().enabled) return "DI   |   Learn 5 seconds of dry guitar or load a .odtp profile";
            if (value (amount) == 0) return "DI   |   Raise AMOUNT to hear the profile and SMOOTH";
            if (over (smooth)) return "SMOOTH   |   Blends neighbouring bands in the learned curve";
            return "DI   |   Corrects the dry guitar towards a fixed tonal slope before the amp";
        }
        if (tabs[1]->selected)
        {
            if (value (shapeOn) == 0) return "SHAPE OFF   |   Click the square beside SHAPE to enable it";
            if (over (dirt) && cleaning) return "LOW DIRT   |   Muted by CLEANSE while WHAMMY is shifting";
            if (over (frequency) && value (chug) == 0) return "FREQ   |   Raise CHUG to hear the crossover";
            if (over (frequency)) return "FREQ   |   Crossover for low-end control on pick attacks";
        }
        if (tabs[2]->selected)
        {
            if (value (pitchOn) == 0) return "PITCH OFF   |   Click the square beside PITCH to enable it";
            if (over (cleanse) || (cleaning && (over (thicken) || over (pitchCut) || over (parallel))))
                return "CLEANSE   |   Mutes THICKEN and LOW DIRT while WHAMMY is shifting";
            if ((over (pitchCut) || over (parallel)) && ! octave)
                return "Raise THICKEN first   |   This control affects the lower octave";
            if (over (parallel) && value (ampOn) == 0) return "PARALLEL   |   Enable AMP for a separate octave amp";
            if (! shifting && ! octave) return "PITCH   |   Move WHAMMY or raise THICKEN to hear the pitch section";
            if (over (latency)) return "FAST   |   Shortens pitch history from 80 to 32 ms for quick attacks";
            if (over (pitchCut)) return "HI CUT   |   Filters only the lower octave";
        }
        return plugin.audioInterface.description.isNotEmpty() ? plugin.audioInterface.description : idleText;
    }

    void timerCallback() override
    {
        updateAutoInput();
        checkReader();
        // Hosts may keep a plug-in editor alive while its window is hidden.
        // Leave unattached editors active for off-screen rendering.
        auto* peer = getPeer();
        bool hidden = ! isVisible() || (peer != nullptr && (! isShowing() || peer->isMinimised()));
       #if JUCE_MAC
        if (peer != nullptr && ! hidden) hidden = windowIsOccluded (peer->getNativeHandle());
       #endif
        if (outputSpectrum.setSuspended (hidden)) startTimerHz (hidden ? 5 : 30);
        // Learning can finish while hidden. Notify the host of the new
        // profile even if the editor is closed before its next repaint.
        const bool toneChanged = toneRevision != plugin.engine.capture.revision.load();
        const bool referenceChanged = referenceRevision != plugin.engine.reference.revision.load();
        if (revision != plugin.uiRevision.load() || toneChanged || referenceChanged)
            syncLabels();
        updateCapture (plugin.engine.capture, *learnButton, toneChanged, "DI profile learned");
        updateCapture (plugin.engine.reference, *refLearn, referenceChanged,
                       "Reference matched   |   Click BEFORE and AFTER to compare");
        if (hidden) return;
        outputSpectrum.update();
        if (band.isVisible()) band.update();
        const auto rate = plugin.engine.outputFeed.sampleRate.load();
        const auto delay = plugin.engine.monitoringLatency();
        if ((rate != displayRate || delay != displayLatency) && rate > 0)
        {
            displayRate = rate;
            displayLatency = delay;
            timing = String (rate / 1000., std::fmod (rate, 1000.) == 0 ? 0 : 1) + " kHz   /   "
                   + String (delay * 1000. / rate, 2) + " ms";
            repaint (775, 807, 186, 30);
        }
        updateModeControls();
        auto& meters = plugin.engine.meters;
        if (meters.rawInputAtLimit.exchange (false))
        {
            if (peakTicks == 0) repaint (0, 806, panelWidth, 32);
            peakTicks = 60;
        }
        else if (peakTicks > 0 && --peakTicks == 0)
            repaint (0, 806, panelWidth, 32);
        float diPeak = 0, outPeak = 0;
        for (size_t i = 0; i < 2; ++i)
        {
            const auto current = meters.in[i].exchange (0);
            diPeak = std::max (diPeak, current);
            levelIn[i] = std::max (levelIn[i] * .886f, current);
            const auto currentOut = meters.out[i].exchange (0);
            outPeak = std::max (outPeak, currentOut);
            levelOut[i] = std::max (levelOut[i] * .886f, currentOut);
            if (levelIn[i] < .0004f) levelIn[i] = 0;
            if (levelOut[i] < .0004f) levelOut[i] = 0;
        }
        if (! showingSheep) detector->recordPeak (diPeak);
        inMeter->updateLevels (levelIn, diPeak);
        outMeter->updateLevels (levelOut, outPeak);
        const bool tuning = meters.tuner.load();
        const float hz = tuning ? meters.tuningHz.load() : 0.f;
        if (tuning == preset->isVisible() || hz != lastTunerHz)
        {
            lastTunerHz = hz;
            preset->setVisible (! tuning);
            repaint (535, 4, 206, 75);
        }
        if (adviceTicks > 0) --adviceTicks;
        if (adviceTicks == 0)
        {
            const auto hint = controlHint();
            if (hint != status)
            {
                status = hint;
                repaint (0, 806, panelWidth, 32);
            }
        }
    }
    void updateCapture (ToneCapture& capture, Key& button, bool changed, const char* success)
    {
        const float progress = capture.progress.load();
        if (capture.tooQuiet.exchange (false))
            advise ("Capture too quiet   |   Check the guitar signal and try again");
        else if (changed && progress == 0 && capture.readProfile().learned)
        {
            advise (success);
            notifyStateChange();
        }
        if (button.progress != progress)
        {
            button.progress = progress;
            button.repaint();
        }
    }

    void advise (const String& text)
    {
        status = text;
        adviceTicks = 150;
        repaint (0, 806, panelWidth, 32);
    }
    void switchSound (bool useB)
    {
        if (useB != plugin.usingB()) reader.reset();
        if (! plugin.switchSound (useB))
            advise ("Could not recall the other sound");
        syncLabels();
    }
    void syncLabels()
    {
        revision = plugin.uiRevision.load();
        syncMode();
        toneRevision = plugin.engine.capture.revision.load();
        referenceRevision = plugin.engine.reference.revision.load();
        displayProfile();
        const bool useB = plugin.usingB();
        soundA->setToggleState (! useB, dontSendNotification);
        soundB->setToggleState (useB, dontSendNotification);
        copyKey->setButtonText (useB ? "Copy > A" : "Copy > B");
        copyKey->setTooltip (useB ? "Overwrite A with B" : "Overwrite B with A");
        if (latencyKey != nullptr) latencyKey->setToggleState (plugin.lowLatency(), dontSendNotification);
        if (channelMode != nullptr) channelMode->setEnabled (! plugin.hasSingleInput());
        for (auto id : { doubleOn, spread, sheepDouble, sheepSpread, verbWidth, chorusWidth })
        {
            parameterViews[(size_t) id]->setEnabled (plugin.hasStereoOutput());
            if (id == verbWidth || id == chorusWidth)
                parameterViews[(size_t) id]->setAlpha (plugin.hasStereoOutput() ? 1.f : .45f);
        }
        if (source != nullptr)
        {
            const auto& device = plugin.audioInterface;
            const String pair = "Inputs " + String (device.first) + " + " + String (device.second);
            inputNames = StringArray { "Input " + String (device.first) + "  |  Mono",
                                       "Input " + String (device.second) + "  |  Mono",
                                       pair + "  |  Stereo", pair + "  |  Mono" };
            const int route = plugin.hasSingleInput() ? 0 : (int) plugin.getInputSource();
            source->setButtonText (device.first == 0 ? "Input setup" : inputNames[route]);
        }
        preset->setButtonText (plugin.presetName());
        auto impulse = plugin.cabName();
        cab->setButtonText (impulse.isEmpty() ? "Internal Cab" : impulse);
        const bool diActive = plugin.engine.capture.readProfile().enabled;
        profile->setButtonText (diActive ? plugin.profileName() : "Load DI profile");
        const auto ref = plugin.engine.reference.readProfile();
        refTab->setButtonText (ref.enabled ? "Reference +" : "Reference");
        diTab->setButtonText (diActive ? "DI Profile +" : "DI Profile");
        const auto fileName = ref.hasTarget ? plugin.referenceName() : String ("Load wet guitar");
        refFile->setButtonText (reader ? "Analysing    /    Cancel" : "01    " + fileName);
        refFile->setTooltip (ref.hasTarget ? fileName + "   |   Click to replace the reference guitar"
                                          : "Load or drop an isolated, processed guitar WAV, AIFF or FLAC");
        refLearn->setButtonText (ref.enabled ? "02    Re-capture    /    5 s" : "02    Capture    /    5 s");
        refLearn->setEnabled (ref.hasTarget && ! reader);
        refCompare->setEnabled (ref.enabled);
        for (int id : { referenceAmount, referenceSmooth })
            parameterViews[(size_t) id]->setAlpha (ref.enabled ? 1.f : .55f);
    }

    void scanPresets()
    {
        library.clear();
        auto stock = presetRoot().getChildFile ("Presets/Factory").findChildFiles (File::findFiles, true, "*.afx");
        stock.sort();
        for (const auto& f : stock) library.add (f);
        stockCount = library.size();
       #if JUCE_MAC
        const auto factory = File::getSpecialLocation (File::commonApplicationDataDirectory)
                                 .getChildFile ("Audio/Presets/Borderline Personality/Blessed");
        for (const auto* group : { "WORM", "SHEEP" })
        {
            auto files = factory.getChildFile (group).findChildFiles (File::findFiles, false, "*.worm;*.blessed");
            files.sort();
            library.addArray (files);
            if (String (group) == "WORM") wormEnd = library.size();
        }
       #endif
        factoryEnd = library.size();
        auto personal = userFolder.findChildFiles (File::findFiles, false, "*.blessed;*.worm;*.fjord");
       #if JUCE_MAC
        personal.addArray (documentsFolder.findChildFiles (File::findFiles, false, "*.blessed;*.worm;*.fjord"));
       #endif
        auto worm = documentsFolder.getParentDirectory().getSiblingFile ("WORM").getChildFile ("Presets");
        personal.addArray (worm.findChildFiles (File::findFiles, false, "*.worm;*.fjord"));
        auto legacy = documentsFolder.getParentDirectory().getSiblingFile ("Fjord Amp").getChildFile ("Presets");
        personal.addArray (legacy.findChildFiles (File::findFiles, false, "*.fjord"));
        personal.sort();
        for (const auto& f : personal) library.add (f);
    }
    void stepPreset (int direction)
    {
        int current = -1;
        for (int i = 0; i < library.size(); ++i)
            if (library.getReference (i).getFileNameWithoutExtension() == plugin.presetName())
                current = i;
        int next = current + direction;
        if (next < -1) next = library.size() - 1;
        if (next >= library.size()) next = -1;
        if (next < 0) resetSound();
        else loadFile (library.getReference (next));
    }

    template <typename F>
    void showMenu (Key* anchor, PopupMenu& menu, F callback)
    {
        menu.setLookAndFeel (&popupTheme);
        menu.showMenuAsync (PopupMenu::Options().withTargetComponent (anchor).withStandardItemHeight (26)
                                               .withMinimumWidth (200).withDeletionCheck (*this),
                            [safe = SafePointer<Panel> (this), callback] (int result)
        {
            if (safe != nullptr && result > 0) callback (*safe, result);
        });
    }

    void showLatencyMode()
    {
        advise (! plugin.lowLatency() ? "Standard latency"
                : plugin.timingFor (plugin.parameterValues()) == Engine::Timing::up
                    ? "Low latency   /   Extra lookahead for pitch up"
                    : "Low latency monitoring");
    }

    void inputMenu()
    {
        const auto& device = plugin.audioInterface;
        PopupMenu menu;
        menu.addSectionHeader (device.description.isEmpty() ? "Audio interface" : device.description);
        if (device.first != 0)
        {
            const bool single = plugin.hasSingleInput();
            for (int i = 0; i < (single ? 1 : inputNames.size()); ++i)
                menu.addItem (i + 1, inputNames[i], ! single, single || i == (int) plugin.getInputSource());
            if (device.settings) menu.addSeparator();
        }
        menu.addItem (7, "Low Latency", true, plugin.lowLatency());
        menu.addSeparator();
        if (device.retry && device.description.isEmpty()) menu.addItem (5, "Retry saved device");
        if (device.settings) menu.addItem (6, "Audio / MIDI Settings...");
        showMenu (source, menu, [] (Panel& p, int id)
        {
            auto& device = p.plugin.audioInterface;
            if (id == 7)
            {
                auto& amp = p.plugin;
                amp.setLowLatency (! amp.lowLatency());
                if (device.saveInput) device.saveInput();
                p.showLatencyMode();
                return;
            }
            if (id == 5) return device.retry();
            if (id == 6) return device.settings();
            p.plugin.selectInputSource ((AmpProcessor::InputSource) (id - 1));
            if (device.saveInput) device.saveInput();
            p.syncLabels();
            p.advise (p.inputNames[id - 1]);
        });
    }

    void presetMenu()
    {
        scanPresets();
        PopupMenu menu, stock;
        menu.addItem (1, "Default", true, plugin.presetName() == "Default");
        for (int i = 0; i < stockCount; ++i)
        {
            auto label = library.getReference (i).getFileNameWithoutExtension();
            stock.addItem (100 + i, label, true, label == plugin.presetName());
        }
        if (stockCount > 0) menu.addSubMenu ("Worm Factory  (" + String (stockCount) + ")", stock);
       #if JUCE_MAC
        auto addFactory = [&] (const String& label, int first, int end)
        {
            PopupMenu group;
            for (int i = first; i < end; ++i)
            {
                auto name = library.getReference (i).getFileNameWithoutExtension();
                group.addItem (100 + i, name, true, name == plugin.presetName());
            }
            if (end > first) menu.addSubMenu (label, group);
        };
        addFactory ("Blessed / WORM", stockCount, wormEnd);
        addFactory ("Blessed / SHEEP", wormEnd, factoryEnd);
       #endif
        if (library.size() > factoryEnd)
        {
            menu.addSeparator();
            for (int i = factoryEnd; i < library.size(); ++i)
            {
                auto label = library.getReference (i).getFileNameWithoutExtension();
                menu.addItem (100 + i, label, true, label == plugin.presetName());
            }
        }
        menu.addSeparator();
        menu.addItem (2, "Load preset...");
        menu.addItem (3, "Save as...");
        showMenu (preset, menu, [] (Panel& p, int id)
        {
            if (id == 1) p.resetSound();
            else if (id == 2) p.choose (FileKind::preset);
            else if (id == 3) p.choose (FileKind::save);
            else if (isPositiveAndBelow (id - 100, p.library.size())) p.loadFile (p.library[id - 100]);
        });
    }

    void toneMenu()
    {
        auto files = presetRoot().getChildFile ("Tone Match Presets").findChildFiles (File::findFiles, true, "*.odtp");
        files.sort();
        PopupMenu menu;
        menu.addItem (1, "Clear profile");
        menu.addItem (2, "Load tone profile...");
        if (! files.isEmpty()) menu.addSeparator();
        for (int i = 0; i < files.size(); ++i)
            menu.addItem (100 + i, files.getReference (i).getFileNameWithoutExtension());
        showMenu (profile, menu, [files] (Panel& p, int id)
        {
            if (id == 1)
            {
                p.plugin.clearTone();
                p.notifyStateChange();
            }
            else if (id == 2) p.choose (FileKind::tone);
            else if (isPositiveAndBelow (id - 100, files.size())) p.loadFile (files[id - 100]);
        });
    }
    void cabMenu()
    {
        PopupMenu menu;
        menu.addItem (1, "Internal Cab", true, plugin.cabName().isEmpty());
        menu.addItem (2, "Load impulse response...");
        showMenu (cab, menu, [] (Panel& p, int id)
        {
            if (id == 1)
            {
                p.plugin.resetCab();
                p.notifyStateChange();
            }
            if (id == 2) p.choose (FileKind::cabinet);
        });
    }
    void choose (FileKind kind)
    {
        const bool save = kind == FileKind::save;
        String title = save ? "Save Blessed preset" : "Open preset";
        String formats = save ? "*.blessed" : "*.blessed;*.worm;*.fjord;*.afx";
        auto directory = userFolder;
        if (kind == FileKind::cabinet || kind == FileKind::reference)
        {
            title = kind == FileKind::reference ? "Load reference guitar" : "Load cabinet impulse response";
            formats = "*.wav;*.aif;*.aiff;*.flac";
            directory = File::getSpecialLocation (File::userMusicDirectory);
        }
        if (kind == FileKind::tone)
        {
            title = "Load tone profile";
            formats = "*.odtp";
            directory = presetRoot().getChildFile ("Tone Match Presets");
        }
        if (save)
        {
            userFolder.createDirectory();
            directory = directory.getChildFile (File::createLegalFileName (plugin.presetName()) + ".blessed");
        }
        chooser = std::make_unique<FileChooser> (title, directory, formats, true, false, this);
        int flags = FileBrowserComponent::canSelectFiles
            | (save ? FileBrowserComponent::saveMode | FileBrowserComponent::warnAboutOverwriting
                    : FileBrowserComponent::openMode);
        chooser->launchAsync (flags, [safe = SafePointer<Panel> (this), save, kind] (const FileChooser& window)
        {
            auto file = window.getResult();
            if (safe == nullptr || file == File()) return;
            if (save)
            {
                file = file.withFileExtension (".blessed");
                bool ok = safe->plugin.savePreset (file);
                if (ok) safe->notifyStateChange();
                safe->advise (ok ? "Saved  " + file.getFileName() : "Could not save preset");
                safe->scanPresets();
            }
            else if (kind == FileKind::reference) safe->loadReference (file);
            else safe->loadFile (file);
        });
    }

    AmpProcessor& plugin;
    SharedResourcePointer<Print> art;
    Palette palette = palettes.front();
    std::array<Component*, controlCount> parameterViews {};
    Key *tabs[6] {}, *pageSwitches[6] {};
    WarmDisplay band { plugin };
    int lastPage[2] { 0, 5 };
    std::array<float, 7> displayValues {};
    bool showingSheep = false, modeInitialised = false;
    Key *graphs[3] {}, *refTab {}, *diTab {}, *refFile {}, *refLearn {};
    OptionStrip* refCompare {};
    Array<Component*> sections[2], pages[profilePage + 1], referencePage, diPage;
    Array<Component*>* activeGroup = nullptr;
    Dial* detector {};
    const String idleText = "SCROLL   /   STEP       SHIFT   /   FINE       DOUBLE CLICK   /   RESET       RIGHT CLICK   /   TYPE";
    LookAndFeel_V4 popupTheme { LookAndFeel_V4::getDarkColourScheme() };
    const File documentsFolder = File::getSpecialLocation (File::userDocumentsDirectory).getChildFile ("Blessed/Presets");
   #if JUCE_MAC
    const File userFolder = File::getSpecialLocation (File::userApplicationDataDirectory)
                                .getChildFile ("Audio/Presets/Borderline Personality/Blessed");
    int wormEnd = 0;
   #else
    const File userFolder = documentsFolder;
   #endif
    int factoryEnd = 0;
    Array<File> library;
    float lastTunerHz = 0;
    int stockCount = 0, revision = 0, adviceTicks = 0, peakTicks = 0;
    unsigned toneRevision = 0, referenceRevision = 0;
    std::array<float, 2> levelIn {}, levelOut {};
    String status, timing, ampStatus;
    double displayRate = 0;
    int displayLatency = 0;
    StringArray inputNames;
    OwnedArray<Key> keys;
    OwnedArray<OptionStrip> options;
    OwnedArray<Dial> dials;
    OutputSpectrum outputSpectrum { plugin, palette.accent };
    Key *preset {}, *cab {}, *profile {}, *learnButton {}, *tunerKey {}, *autoInput {}, *source {};
    Key *soundA {}, *soundB {}, *copyKey {}, *channelMode {}, *latencyKey {};
    Dial *inMeter {}, *outMeter {};
    std::unique_ptr<FileChooser> chooser;
    std::unique_ptr<ReferenceReader> reader;
    TooltipWindow tooltips { this, 1100 };
};

class Editor final : public AudioProcessorEditor, public FileDragAndDropTarget
{
public:
    explicit Editor (AmpProcessor& owner) : AudioProcessorEditor (owner), panel (owner)
    {
        addAndMakeVisible (panel);
        setResizable (true, true);
        setResizeLimits (832, 545, 1920, 1257);
        getConstrainer()->setFixedAspectRatio ((double) panelWidth / panelHeight);
        int initialWidth = 1120;
        if (auto* display = Desktop::getInstance().getDisplays().getPrimaryDisplay())
        {
            auto space = display->userArea.reduced (14, 50);
            initialWidth = jmax (832, jmin (initialWidth, space.getWidth(), space.getHeight() * panelWidth / panelHeight));
        }
        setSize (initialWidth, roundToInt (initialWidth * (double) panelHeight / panelWidth));
    }

    void resized() override
    {
        panel.setTransform (AffineTransform::scale (getWidth() / (float) panelWidth,
                                                    getHeight() / (float) panelHeight));
    }
    bool isInterestedInFileDrag (const StringArray& files) override
    {
        return files.size() == 1 && File (files[0]).hasFileExtension ("wav;aif;aiff;flac;odtp;afx;fjord;worm;blessed");
    }
    void filesDropped (const StringArray& files, int x, int y) override
    {
        if (isInterestedInFileDrag (files))
            panel.loadFile (File (files[0]), panel.getLocalPoint (this, Point<int> (x, y)));
    }

private:
    Panel panel;
};
}

juce::AudioProcessorEditor* AmpProcessor::createEditor()
{
    return new Editor (*this);
}
}
