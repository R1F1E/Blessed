![Blessed — WORM high-gain amp and SHEEP nylon-string model for Windows and macOS, VST3, AU and standalone](docs/blessed.svg)

[![Build and test](https://github.com/R1F1E/Blessed/actions/workflows/build.yml/badge.svg?branch=main)](https://github.com/R1F1E/Blessed/actions/workflows/build.yml)
[![Repository checks](https://github.com/R1F1E/Blessed/actions/workflows/checks.yml/badge.svg?branch=main)](https://github.com/R1F1E/Blessed/actions/workflows/checks.yml)
[![License](https://img.shields.io/badge/license-AGPL--3.0--only-254bfa)](LICENSE)
[![JUCE 8.0.8 and C++17](https://img.shields.io/badge/JUCE_8.0.8-C%2B%2B17-16181d)](CMakeLists.txt)
[![Stars](https://img.shields.io/github/stars/R1F1E/Blessed)](https://github.com/R1F1E/Blessed/stargazers)

<p align="center">
  <a href="CHANGELOG.md">Changelog</a> &nbsp;·&nbsp;
  <a href="Presets/">Presets</a> &nbsp;·&nbsp;
  <a href="#build-and-test">Build and test</a> &nbsp;·&nbsp;
  <a href="README.md">简体中文</a>
</p>

**Blessed** is a guitar processor by Borderline Personality. Take a single electric guitar DI from tight, high-gain palm mutes in **WORM** to the softer attack and body resonance of nylon strings in **SHEEP**. Each mode remembers its settings. Blessed crossfades between them over approximately 22 ms.

<table>
  <tr>
    <th align="left" width="50%">WORM · High-gain amp</th>
    <th align="left" width="50%">SHEEP · Nylon strings</th>
  </tr>
  <tr>
    <td><a href="docs/WORM.png"><img src="docs/WORM.png" alt="WORM with DRIVE at 65% and the live spectrum visible"></a></td>
    <td><a href="docs/SHEEP.png"><img src="docs/SHEEP.png" alt="SHEEP with NYLON at 80% and the EQ response visible"></a></td>
  </tr>
  <tr>
    <td valign="top"><strong>DRIVE</strong> sets preamp saturation. LOW, MID and HIGH interact in the tone stack. PRESENCE responds to your picking dynamics. Use WARM to add saturation to a selected frequency band.</td>
    <td valign="top"><strong>NYLON</strong> blends your pickup with the string model. BODY shapes the resonance, SOFTEN rounds off the attack and BLEND adds the bridge signal. Finish with compression, chorus and reverb.</td>
  </tr>
</table>

## Hear the same input through both modes

[Dry](docs/media/dry.wav) · [WORM · SPLIT - Rhythm](docs/media/worm.wav) · [SHEEP · Sheep - Bare](docs/media/sheep.wav)

Each four-second WAV uses the same three synthetic plucks. Listen for the attack of the first two and the decay of the third. The processed clips use the Blessed 1.5.6 development build at 48 kHz and 64 frames. All three match in RMS level. Start at low volume.

<details>
<summary>Watch DRIVE and NYLON move from 20% to 92%</summary>

![Parameter sweep in the WORM and SHEEP editors](docs/media/controls.gif)

</details>

## Quick start

[Build Blessed from source](#build-and-test). The default Windows build works without the optional ASIO SDK.

- **Standalone** — On Windows, run `Release/Blessed.exe`. Open **Options → Audio/MIDI Settings**, select your audio device and enable your inputs and outputs. Select the guitar input at the bottom left. Blessed recalls your device and routing on the next launch.
- **VST3** — Copy the entire `Blessed.vst3` folder from `build/FjordAmp_artefacts/Release/VST3` to `%LOCALAPPDATA%\Programs\Common\VST3`. Rescan plug-ins in your DAW, insert **Blessed** on the guitar track and enable input monitoring.

Drag a preset from `Presets` onto the panel. Click **AUTO GAIN** and play your loudest passage for three seconds. Blessed adjusts input gain for a peak of −12 dBFS. For a wider sound from one guitar, enable stereo output and turn on **DOUBLE**. Start at 12 ms, then try 6 ms for a tighter feel or 24 ms for more separation.

## Compare sounds on one take

Loop a dry recording with both palm mutes and open chords. Select **A** and load the first preset, then select **B** and load the second. Use **OUT** to match their perceived loudness before switching between **A** and **B**.

| Listen for | A | B |
| :--- | :--- | :--- |
| Pick attack and the weight of palm mutes | SPLIT - Rhythm | SPLIT - Crush |
| Chorus width and the decay of the room | Sheep - Bloom | Sheep - Halo |
| The same chord through the amp and the nylon model | Dark Match | Sheep - Bare |

On **Sheep - Bare**, drag the scale below **NYLON** from 0% (pickup) through 50% (equal blend) to 100% (model). On **SPLIT - Rhythm**, use the scale below **DRIVE** to change saturation. Hold **Shift** for finer adjustments.

**SPECTRUM** follows the audio output. **EQ** shows the tone response even when you stop playing. In WORM, **PROFILES** opens the reference guitar and DI corrections.

Enable **WARM** with the square beside its name. Drag the two edges horizontally to choose a band, then drag the white dot vertically to set **DEPTH**. Start at 200 Hz–2 kHz and compare 40% with 70%. The saturation stage compensates for gain and leaves the original signal path in place. WARM defaults to off in older projects.

Save the DAW session to keep both A and B. **SAVE** writes the active slot to a `.blessed` preset, including the WORM and SHEEP settings in that slot.

## Build and test

On macOS, use Xcode and CMake 3.25 or newer. Run `cmake --workflow --preset mac` for a native build or `cmake --workflow --preset mac-universal` for arm64 and x86_64. Both build and test the standalone app, AU and VST3 processor code. Run `python3 packaging/macos/package.py` to generate a local PKG and DMG in `Release`. Local packages are for testing and have not been notarized.

### Windows x64

Blessed uses **C++17** and **JUCE 8.0.8**. Install Visual Studio 2022 with the *Desktop development with C++* workload, the Windows SDK, Git and CMake 3.22 or later. CMake fetches JUCE on the first build. For ASIO support, place the ASIO SDK 2.3.4 at `ThirdParty/ASIOSDK` before configuring.

```powershell
git clone https://github.com/R1F1E/Blessed.git
cd Blessed
.\build.ps1 -AmpOnly -Test
```

The script runs the processor tests and produces `Release/Blessed.exe`. The installable plug-in bundle is at `build/FjordAmp_artefacts/Release/VST3/Blessed.vst3`.

Blessed exposes **69 host parameters**. In this development build, **Low Latency** is on by default in the standalone app and available per instance in the AU and VST3 footer. At 48 kHz, normal playing, downward shifts and THICKEN alone use **59 samples (1.23 ms)** of base delay. Upward shifts use **190 samples (3.96 ms)**. Turn it off for fixed compensation of **371 samples (7.73 ms)**. Shifted attacks depend on the interval and input. Hardware, driver buffers and the host add to monitoring latency.

Version 1.5.4 passed **pluginval at strictness level 10**. All 926 VST3 comparisons against version 1.5.3 produced sample-identical output across seven sample rates.

[User guide in Chinese](docs/guide.md) · [Benchmarks and engineering notes in Chinese](docs/development.md) · [Source](Source/) · [Processor tests](Tests/ProcessorTest.cpp)

## Feedback and contributions

[Report a bug, suggest a feature or ask for help](https://github.com/R1F1E/Blessed/issues/new/choose) · [Open a PR](CONTRIBUTING.md#english) · [Build status](https://github.com/R1F1E/Blessed/actions/workflows/build.yml) · [Security](SECURITY.md#english)

For audio glitches, latency or recall issues, include the version, host or standalone app, sample rate, buffer size and shortest steps to reproduce. A factory preset name helps us try the same sound.

[Ask a question](https://github.com/R1F1E/Blessed/discussions/categories/q-a) · [Share presets](https://github.com/R1F1E/Blessed/discussions/categories/show-and-tell) · [Project board](https://github.com/users/R1F1E/projects/1) · [Roadmap](ROADMAP.md) · [Code of conduct](CODE_OF_CONDUCT.md#english) · [Third-party notices](THIRD_PARTY_NOTICES.md)

## License

Blessed’s source code, documentation, original artwork, presets and calibration data are licensed under the [GNU Affero General Public License, version 3 only](LICENSE) (`AGPL-3.0-only`).

Third-party dependencies, including [JUCE 8.0.8](https://github.com/juce-framework/JUCE/blob/8.0.8/LICENSE.md) and the optional ASIO SDK, retain their own licenses. Before distributing binaries, check the dependency terms, include the required notices and provide the corresponding source.
