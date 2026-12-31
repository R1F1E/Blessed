"""Offline null tests for Fjord. Requires numpy, scipy and pedalboard."""
import argparse
import json
from pathlib import Path
import sys

root = Path(__file__).resolve().parents[1]
if (root / ".work/deps").is_dir():
    sys.path.insert(0, str(root / ".work/deps"))

import numpy as np
import pedalboard
from scipy import signal

reference = (Path("C:/Program Files/Common Files/VST3/Odeholm Audio/thall amp.vst3")
             / "Contents/x86_64-win/thall amp.vst3")
bare = dict(shape_power=0, pitch_power=0, tone_matching_power=0, amplifier_power=0, cab_power=0)
amp = dict(bare, amplifier_power=1, cab_power=1)


def binary(name):
    filename = "Blessed.vst3" if name == "Amp" else f"Fjord {name}.vst3"
    file = root / "Release" / filename
    if file.is_file():
        return file
    return (root / f".work/build/Fjord{name}_artefacts/Release/VST3"
            / file.name / "Contents/x86_64-win" / file.name)


def test_input(rate, channels, kind):
    rng = np.random.default_rng(77493)
    n = int(rate * 1.8)
    t = np.arange(n) / rate
    if kind == "impulse":
        x = np.zeros((channels, n))
        x[:, int(rate * .25)] = .1
    elif kind == "pluck":
        # Isolated synthetic string transients, deliberately aperiodic spacing.
        x = np.zeros((channels, n))
        for start, seconds, strength in [(.155, .255, .15), (.565, .067, .21), (.857, .65, .08)]:
            offset = round(start * rate)
            tt = t[:round(seconds * rate)]
            for ch in range(channels):
                y = np.zeros_like(tt)
                for harmonic in range(1, 42):
                    f = (72.75 + ch * 9.42) * harmonic * np.sqrt(1 + .000012 * harmonic**2)
                    envelope = np.exp(-tt * (3.75 + .36 * harmonic))
                    y += envelope * np.sin(2 * np.pi * f * tt + harmonic * .47) / harmonic**1.18
                y += .1 * rng.normal(size=len(y)) * np.exp(-tt * 155)
                attack = np.clip(tt * 950, 0, 1)
                mute = np.clip((seconds - tt) * 140, 0, 1)
                x[ch, offset:offset + len(y)] = strength * y * attack * mute
    else:
        noise = rng.normal(0, .045, (channels, n))
        x = signal.sosfilt(signal.butter(2, 2300, fs=rate, output="sos"), noise)
        x += .12 * np.sin(2 * np.pi * np.array([71.2, 121])[:channels, None] * t)
        x[:, :int(rate * .15)] = 0
        x[:, int(rate * 1.395):] = 0
        x[:, int(rate * .48):int(rate * .53)] = 0
    return x.astype(np.float32)


def load(file, params):
    processor = pedalboard.load_plugin(str(file))
    for key, value in params.items():
        processor.parameters[key].raw_value = float(value)
    return processor


def db(value):
    return float(20 * np.log10(max(float(value), 1e-12)))


def stats(a, b):
    a, b = a.astype(float), b.astype(float)
    if not (np.isfinite(a).all() and np.isfinite(b).all()):
        raise ValueError("Nonfinite samples")
    ref = np.linalg.norm(a)
    level = np.linalg.norm(b)
    corr = np.sum(a * b) / max(ref * level, 1e-20)
    return dict(peak=float(abs(a - b).max()), residual_db=db(np.linalg.norm(a - b) / max(ref, 1e-12)),
                level_db=db(level / max(ref, 1e-12)), correlation=float(corr))


def cases(mode):
    if mode == "quick":
        for label, settings in [("dry", bare), ("cab", dict(bare, cab_power=1)),
                                ("shape", dict(bare, shape_power=1)), ("amp", amp), ("default", {})]:
            for kind in ["noise", "pluck"]:
                yield label, 48000, 512, 2, settings, kind
        return
    for rate, bs in [(44100, 128), (48000, 512), (88200, 256), (96000, 1024)]:
        for label, settings, kind in [
                ("default", {}, "pluck"), ("default", {}, "noise"),
                ("cab", dict(bare, cab_power=1), "impulse"),
                ("amp", amp, "noise"), ("amp", amp, "pluck"),
                ("shape", dict(bare, shape_power=1), "pluck"),
                ("eq", dict(amp, amp_drive=.2, amp_lo=.77, amp_hi=.63, amp_mid=.3,
                            amp_presence=.8, lo_cut=.16, hi_cut=.8), "noise")]:
            yield label, rate, bs, 2, settings, kind
    for label, settings, channels, bs in [
            ("mono", {}, 1, 64), ("sum", dict(mono_stereo_toggle=0), 2, 256),
            ("power", dict(power=0), 2, 1024), ("bypass", dict(host_bypass=1), 2, 127),
            ("lofi", dict(lo_fi=1, low_dirt=.42, output_gain=.61), 2, 127),
            ("pitch", dict(pitch_whammy=.25, pitch_thicken=.5, pitch_cleanse=1,
                           pitch_latency=1, thicken_amp_parallel=1), 2, 64),
            ("detune", dict(pitch_whammy=.58, pitch_thicken=.4, pitch_hi_cut=.65), 2, 256)]:
        yield label, 48000, bs, channels, settings, "noise"


def compare(name, mode, out, capture_dir=None):
    results = []
    for label, rate, bs, chans, params, kind in cases(mode):
        x = test_input(rate, chans, kind)
        plugin = load(reference, params)
        test = load(binary(name), params)
        ref = plugin(x, rate, bs)
        result = test(x, rate, bs)
        metrics = stats(ref, result)
        if capture_dir:
            np.savez(capture_dir / f"{label}-{kind}-{rate}", x=x, a=ref, b=result)
        row = dict(label=label, rate=rate, block=bs, channels=chans, params=params, kind=kind,
                   original_latency=plugin.reported_latency_samples,
                   measured_latency=test.reported_latency_samples, **metrics)
        results.append(row)
        print(f"{name} {label:8} {kind:7} {rate}  delta {row['residual_db']:7.2f} dB "
              f"level {row['level_db']:+6.2f} dB  corr {row['correlation']:.6f}  "
              f"latency {row['original_latency']}/{row['measured_latency']}", flush=True)
        del plugin, test
    if out:
        out.write_text(json.dumps(results, indent=2), encoding="utf-8")
    if any(r["measured_latency"] != r["original_latency"] for r in results):
        raise RuntimeError("Latency mismatch")
    if name == "Link" and any(r["peak"] != 0 for r in results):
        raise RuntimeError("Link did not null")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("version", choices=["Amp", "Link"])
    parser.add_argument("--quick", action="store_true")
    parser.add_argument("--out", type=Path)
    parser.add_argument("--capture-dir", type=Path)
    args = parser.parse_args()
    compare(args.version, "quick" if args.quick else "full", args.out, args.capture_dir)
