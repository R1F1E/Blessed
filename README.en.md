# Blessed

[简体中文](README.md) · [User guide in Chinese](docs/guide.md) · [Six presets](Presets/) · [Build instructions in Chinese](docs/development.md#编译)

**Blessed** is a guitar effects processor with two signal chains for guitarists who play modern heavy music.

- **WORM · High-gain distortion for extreme down-tuning**
- **SHEEP · Nylon-string emulation**

Use the VST3 or AU plug-in for recording and mixing, or open the standalone app for practice.
The standalone app enables low-latency monitoring by default and remembers your audio device and channels.

| WORM | SHEEP |
| :---: | :---: |
| [![WORM high-gain amp and live spectrum](docs/WORM.png)](docs/WORM.png) | [![SHEEP nylon-string model and EQ curve](docs/SHEEP.png)](docs/SHEEP.png) |

## WORM · High-gain amp

| Module | What to listen for |
| :--- | :--- |
| **SHAPE** | **CHUG** tightens the low end as you pick. **FREQ** sets the range it affects. **LOW DIRT** blends in low-frequency distortion. **GATE** sets the noise gate threshold. |
| **PITCH** | **WHAMMY** shifts the whole part up or down. **THICKEN** adds a lower octave. Enable **PARALLEL** to run that octave through its own amp path. The **HI CUT** on this page affects only the lower octave. |
| **AMP / TONE** | **DRIVE** controls preamp saturation. Use **LOW** for the weight of palm mutes, **MID** for body and **HIGH** for definition in chords. **PRESENCE** shapes the edge of the pick attack and the brightness of sustained notes. |
| **CAB IR** | Choose a built-in cabinet or drag in your own impulse response (IR). Blessed embeds the IR in the preset or DAW session. Turn this module off if you use a separate cabinet plug-in. |
| **LO-FI / LO CUT / HI CUT** | **LO-FI** gives the guitar a narrow, radio-like sound. On the main output, use **LO CUT** to tame rumble and **HI CUT** to roll off high-end fizz. |
| **MATCH** | **DI PROFILE** corrects the pickup signal before the amp. **REFERENCE** brings the tonal balance closer to an isolated, processed guitar recording. Toggle **BEFORE / AFTER** to hear the change. |

## SHEEP · Nylon strings

| Module | What to listen for |
| :--- | :--- |
| **MODEL** | **NYLON** blends the dry pickup signal with the nylon-string model. **BODY** shapes the resonance and **SOFTEN** rounds off the attack. **BLEND** affects only the model, bringing out the brighter bridge sound as you turn it up. |
| **TONE** | Use **LOW** for rounder bass notes, **MID** for body, **HIGH** for pick definition and **PRESENCE** for upper harmonics. |
| **COMP** | Set the threshold and ratio to control peaks when you dig in. A slower attack lets more of the initial pluck through. Release sets how quickly the gain recovers. |
| **CHORUS** | Add a gentle pitch shimmer to sustained notes. Rate and depth control the speed and amount of modulation. Width sets the stereo spread. |
| **REVERB** | Increase pre-delay to leave space for each note of an arpeggio. Set the tail length with **DECAY**, then adjust the brightness and stereo width. |

## Tools in both modes

- **TUNER / AUTO GAIN** — Tune up, click **AUTO GAIN** and play as hard as you normally would for three seconds. Blessed adjusts the input gain for a target peak of −12 dBFS.
- **DOUBLE** — Widen one guitar track while keeping most of the low end in the center. Use stereo output and try 12 ms first, then compare 6 and 24 ms.
- **SPECTRUM / EQ** — Watch the output spectrum as you play. Switch to **EQ** to see the tone curve even when you stop. WORM also has **MATCH EQ** to show the matching curve on its own.
- **A/B and presets** — Load a sound into each slot and use **OUT** to match their loudness before switching. Your DAW session keeps both slots. **SAVE** exports the active slot as a `.blessed` preset.

[Control demo](docs/media/controls.gif) · [Changelog](CHANGELOG.md) · [Report an issue](https://github.com/R1F1E/Blessed/issues/new/choose) · [Contribute](CONTRIBUTING.md#english) · [AGPL-3.0-only](LICENSE) · [Third-party notices](THIRD_PARTY_NOTICES.md)
