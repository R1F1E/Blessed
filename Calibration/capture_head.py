"""Record the amp head through normal host I/O using deterministic test bursts."""
import argparse
import hashlib
from itertools import zip_longest
from math import gcd
from pathlib import Path
import sys

import numpy as np
from scipy import signal

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "Tests"))
import compare
from reamp import read_di, settled_render

RATES = (44100, 48000, 88200, 96000)
DRIVES = (0, 18, 43, 66, 89, 100)


def excitation(rate, seed=974151):
    """96 different inputs. The last 16 are reserved for cross-validation."""
    size = 16384 if rate < 60000 else 32768
    rng = np.random.default_rng(seed)
    t = np.arange(size) / rate
    items = []
    for index in range(96):
        onset = .014 + rng.uniform(0, .025)
        duration = rng.uniform(.025, .145)
        age = np.maximum(0, t - onset)
        envelope = np.clip((t - onset) * 10**rng.uniform(2.5, 4.3), 0, 1)
        envelope *= np.clip((duration - age) * 10**rng.uniform(2., 4.6), 0, 1)
        f = 10**rng.uniform(1.50, 2.57)
        noise = rng.normal(size=size)
        kind = index % 6
        if kind == 0:
            lowpass = signal.butter(3, 10**rng.uniform(2., 4.), fs=rate, output="sos")
            wave = signal.sosfilt(lowpass, noise)
        elif kind == 1:
            wave = np.sin(2 * np.pi * f * t + rng.random() * 4)
        elif kind == 2:
            wave = np.sin(2 * np.pi * f * t) + .8 * np.sin(2 * np.pi * 10**rng.uniform(2.8, 3.6) * t)
        elif kind == 3:
            lowpass = signal.butter(2, 2100, fs=rate, output="sos")
            wave = signal.sosfilt(lowpass, noise) + np.sin(2 * np.pi * f * t)
            envelope = ((t > onset) & (age < duration)).astype(float)
        else:
            spectrum = np.zeros(size // 2 + 1, complex)
            harmonics = np.arange(1, min(70, 12000 / f))
            bins = np.rint(harmonics * f * size / rate).astype(int)
            magnitudes = harmonics ** rng.uniform(-1.8, -.91)
            phase = rng.normal(size=len(harmonics)) * .35 + harmonics * rng.uniform(-1., 1.)
            spectrum[bins] = magnitudes * np.exp(1j * phase)
            wave = np.fft.irfft(spectrum) * size + noise * np.exp(-245 * age) * .32
            wave *= np.exp(-age * rng.uniform(4, 25))
        wave *= envelope
        wave *= 10**rng.uniform(-1.85, -.02) / max(1.e-9, np.max(abs(wave)))
        items.append(wave.astype(np.float32))
    return np.stack(items)


def di_bursts(files, count, rate, size, rng, used):
    """Choose non-overlapping excerpts at their recorded level, balancing takes."""
    if len(files) > count:
        raise ValueError(f"Supply at most {count} takes for {count} windows")
    length = round(rate * .155)
    start = round(rate * .024)
    taper = signal.windows.tukey(length, .06).astype(np.float32)
    takes = []
    for path in files:
        file_rate, audio = read_di(path)
        if file_rate != rate:
            common = gcd(rate, file_rate)
            audio = signal.resample_poly(audio, rate // common, file_rate // common, axis=1)
        channels = set()
        choices = []
        for channel in audio:
            if np.max(np.abs(channel)) < .003:
                continue
            fingerprint = hashlib.sha256(np.ascontiguousarray(channel)).digest()
            if fingerprint in used:
                raise ValueError(f"{path} repeats audio already selected for this capture")
            if fingerprint in channels:
                continue
            channels.add(fingerprint)
            for offset in range(0, len(channel) - length + 1, length):
                window = channel[offset:offset + length]
                if np.max(np.abs(window)) < .9999 and np.mean(window ** 2) >= 1.e-5:
                    choices.append(window)
        if not choices:
            raise ValueError(f"No usable 155 ms DI window in {path}")
        used.update(channels)
        rng.shuffle(choices)
        # A long stereo take should not keep the entire WAV alive in RAM.
        takes.append([window.copy() for window in choices[-count:]])

    if sum(map(len, takes)) < count:
        raise ValueError(f"Supply at least {count} usable windows in total")
    result = np.zeros((count, size), dtype=np.float32)
    rounds = zip_longest(*(reversed(take) for take in takes))
    selected = (window for group in rounds for window in group if window is not None)
    for row, window in zip(result, selected):
        row[start:start + length] = window * taper
    return result


def challenge(rate, train_di=None, validate_di=None):
    x = excitation(rate)
    # The first 32 dual-mono probes retain a range of pitches and input levels.
    # Real guitar takes drive one detector channel, as in the standalone app.
    active_channels = np.full(len(x), 2, dtype=np.int32)
    if bool(train_di) != bool(validate_di):
        raise ValueError("Use separate training and validation WAV files together")
    if train_di:
        # Reserve the decay of the bass and mid filters after each short take.
        x = np.pad(x, ((0, 0), (0, x.shape[1])))
        used = set()
        rng = np.random.default_rng(6559)
        x[32:80] = di_bursts(train_di, 48, rate, x.shape[1], rng, used)
        x[80:] = di_bursts(validate_di, 16, rate, x.shape[1], rng, used)
        active_channels[32:] = 1
    return x, active_channels


def capture(source, rate, destination, train_di=None, validate_di=None):
    if destination.exists() or destination.suffix != ".npz":
        raise ValueError("Choose a new .npz output path")
    x, active_channels = challenge(rate, train_di, validate_di)
    right = np.where(active_channels[:, None] == 2, x, 0)
    stereo = np.stack([x.ravel(), right.ravel()])
    responses = []
    for drive in DRIVES:
        settings = dict(compare.bare, amplifier_power=1, amp_drive=drive / 100)
        effect = compare.load(source.resolve(), settings)
        result = settled_render(effect, stereo, rate, 2048)[0].reshape(x.shape)
        if not np.isfinite(result).all() or np.max(abs(result)) < 1.e-7:
            raise ValueError(f"Unusable response at Drive {drive}")
        responses.append(result)
        print(f"{rate} Hz  Drive {drive}  {len(x)} bursts", flush=True)
    with destination.open("xb") as output:
        np.savez_compressed(output, x=x, y=responses, drive=DRIVES, rate=rate,
                            active_channels=active_channels)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--reference", type=Path, default=compare.reference)
    parser.add_argument("--rate", type=int, choices=RATES, default=48000)
    parser.add_argument("--train-di", nargs="+", type=Path, help="Dry WAV takes for 48 training windows")
    parser.add_argument("--validate-di", nargs="+", type=Path, help="Separate takes for 16 validation windows")
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    capture(args.reference, args.rate, args.out, args.train_di, args.validate_di)
