#pragma once

#include "Amp.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace fjord::probe
{
// Optional offline instrument. No timers, allocations or tracing in the plug-in.
inline double threadMicros()
{
   #if defined(CLOCK_THREAD_CPUTIME_ID)
    timespec t {};
    if (clock_gettime (CLOCK_THREAD_CPUTIME_ID, &t) == 0)
        return t.tv_sec * 1.e6 + t.tv_nsec * .001;
   #endif
    return -1;
}

struct Block
{
    double wall = 0, cpu = -1;
    float step = 0;
    int sample = 0;
};

enum class Path { bypassed, pitchOnly, serial, parallelAmp, full };

inline void measure (int rate, int frames, Path path, bool noise)
{
    using namespace juce;
    AudioProcessor::setTypeOfNextNewPlugin (AudioProcessor::wrapperType_Standalone);
    auto processor = std::make_unique<AmpProcessor>();
    AudioProcessor::setTypeOfNextNewPlugin (AudioProcessor::wrapperType_Undefined);
    processor->selectInputSource (AmpProcessor::InputSource::mono1);
    processor->setValue (whammy, normalise (whammy, -5.f));
    processor->setValue (thicken, .32f);
    processor->setValue (fjord::parallel, path == Path::serial ? 0.f : 1.f);
    processor->setValue (ampOn, path == Path::pitchOnly ? 0.f : 1.f);
    processor->setValue (cabOn, path == Path::full || path == Path::bypassed ? 1.f : 0.f);
    processor->prepareToPlay (rate, frames);
    const int warmup = (rate + frames - 1) / frames;
    const int measured = 3 * rate / frames;
    const double budget = 1.e6 * frames / rate;
    std::vector<Block> trace ((size_t) measured);
    Samples audio (2, frames);
    MidiBuffer midi;
    Random random (5001);
    float previous = 0;
    for (int b = 0; b < warmup + measured; ++b)
    {
        for (int i = 0; i < frames; ++i)
        {
            const double phase = MathConstants<double>::twoPi * 110 * (b * frames + i) / rate;
            const float x = noise ? .08f * (random.nextFloat() - .5f) : (float) (.08 * std::sin (phase) + .02 * std::sin (3 * phase));
            audio.setSample (0, i, x);
            audio.setSample (1, i, x);
        }
        const double cpuStart = threadMicros();
        const auto begin = std::chrono::steady_clock::now();
        if (path == Path::bypassed) processor->processBlockBypassed (audio, midi);
        else processor->processBlock (audio, midi);
        const auto end = std::chrono::steady_clock::now();
        const double cpuEnd = threadMicros();
        Block result;
        result.wall = std::chrono::duration<double, std::micro> (end - begin).count();
        if (cpuStart >= 0 && cpuEnd >= cpuStart) result.cpu = cpuEnd - cpuStart;
        for (int i = 0; i < frames; ++i)
        {
            const float x = audio.getSample (0, i);
            if (! std::isfinite (x)) throw std::runtime_error ("Nonfinite probe output");
            const float delta = std::abs (x - previous);
            if (delta > result.step) { result.step = delta; result.sample = i; }
            previous = x;
        }
        if (b >= warmup) trace[(size_t) (b - warmup)] = result;
    }

    // Only sort a copy. Keep the original block indices for correlating
    // spikes with the convolution phase and the largest output step.
    constexpr const char* names[] { "host-bypass", "pitch", "serial", "parallel", "parallel+cab" };
    std::vector<double> elapsed;
    elapsed.reserve (trace.size());
    int late = 0, cpuLate = 0, worst = 0, jump = 0;
    bool cpuAvailable = true;
    for (int i = 0; i < measured; ++i)
    {
        const auto& block = trace[(size_t) i];
        elapsed.push_back (block.wall);
        if (block.wall > budget) ++late;
        if (block.cpu < 0) cpuAvailable = false;
        if (block.cpu > budget) ++cpuLate;
        if (block.wall > trace[(size_t) worst].wall) worst = i;
        if (block.step > trace[(size_t) jump].step) jump = i;
    }
    std::sort (elapsed.begin(), elapsed.end());
    const auto& peak = trace[(size_t) worst];
    const auto& edge = trace[(size_t) jump];
    std::cout << (noise ? "noise," : "tone,") << names[(int) path] << ',' << rate << ',' << frames << ',' << measured << ',' << budget
              << ',' << elapsed[elapsed.size() * 99 / 100] << ',' << elapsed[elapsed.size() * 999 / 1000]
              << ',' << peak.wall << ',' << peak.cpu << ',' << late << ',' << (cpuAvailable ? cpuLate : -1)
              << ',' << warmup + worst << ',' << ((warmup + worst) * frames) % AmpConvolution::block
              << ',' << peak.step << ',' << edge.step << ',' << (warmup + jump) * frames + edge.sample
              << ',' << edge.wall << '\n';
}

inline void run (bool noise)
{
    std::cout << "input,path,rate,frames,blocks,budget_us,p99_us,p999_us,max_us,cpu_at_max_us,late,cpu_late,"
                 "worst_block,phase_frame,step_at_max,max_step,step_sample,wall_at_step_us\n";
    for (int rate : { 48000, 96000 })
        for (int frames : { 32, 64 })
            for (auto path : { Path::bypassed, Path::pitchOnly, Path::serial, Path::parallelAmp, Path::full })
                measure (rate, frames, path, noise);
}
}
