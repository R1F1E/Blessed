"""Channel-isolated amp-head sweep. No gate, pedal, matching, EQ boost or cabinet."""
import argparse
import json
from pathlib import Path

import numpy as np
from scipy import signal
from compare import bare, reference, binary, load, stats

RATES = (44100, 48000, 88200, 96000)
DRIVE = (0, 12, 25, 38, 50, 65, 80, 100)
LEVELS = (-42, -30, -18, -9, -3)


def excitation(rate):
    """Same dry string test at five levels with muted attacks and harmonics."""
    rng = np.random.default_rng(81539)
    burst = np.zeros(round(.72 * rate))
    # Two plucks at the same pitch and a short two-tone intermodulation probe.
    for onset, seconds, decay in ((.08, .108, 17.), (.251, .214, 7.)):
        t = np.arange(round(seconds * rate)) / rate
        tone = np.zeros_like(t)
        for n in range(1, 62):
            hz = 61.8 * n * np.sqrt(1 + .000021 * n ** 2)
            tone += np.sin(2 * np.pi * hz * t + .31 * n) * np.exp(-(decay + .64 * n) * t) / n**1.16
        edge = signal.sosfilt(signal.butter(2, 5000, fs=rate, output="sos"), rng.normal(size=len(t)))
        tone += .34 * edge * np.exp(-t * 213)
        first = round(rate * onset)
        burst[first:first + len(t)] = tone * np.clip(t * 1700, 0, 1) * np.clip((seconds - t) * 420, 0, 1)
    t = np.arange(round(rate * .084)) / rate
    probe = .53 * np.sin(2 * np.pi * 143 * t) + .43 * np.sin(2 * np.pi * 1873 * t)
    first = round(.50 * rate)
    burst[first:first + len(t)] = probe * signal.windows.tukey(len(t), .18)
    unit = burst / np.max(np.abs(burst))
    mono = np.concatenate([unit * 10**(db / 20) for db in LEVELS]).astype(np.float32)
    # Dupe the signal to keep the stereo-linked dynamics and the host layout
    # identical at all four sample rates, including high-rate VST3 hosts.
    return np.stack([mono, mono])


def render(path, rate, x, drive):
    settings = dict(bare, amplifier_power=1, amp_drive=drive / 100.)
    effect = load(path, settings)
    return effect(x.copy(), rate, 128)


def sweep(rate, plugin, cache=None):
    x = excitation(rate)
    rows = []
    for drive in DRIVE:
        path = cache / f"head-{rate}-{drive}.npz" if cache else None
        if path and path.exists():
            with np.load(path) as data:
                if not np.array_equal(data["x"], x):
                    raise ValueError("Cached stimulus differs. Use a new reference directory.")
                a = data["a"]
        else:
            a = render(reference, rate, x, drive)
            if path:
                np.savez(path, x=x, a=a)
        b = render(plugin, rate, x, drive)
        for level, left, right in zip(LEVELS, np.split(a[0], len(LEVELS)), np.split(b[0], len(LEVELS))):
            rows.append(dict(rate=rate, drive=drive, peak_dbfs=level, **stats(left, right)))
    print(f"{rate} Hz  {len(rows)} cases  median residual "
          f"{np.median([r['residual_db'] for r in rows]):.2f} dB  "
          f"max level deviation {max(abs(r['level_db']) for r in rows):.3f} dB", flush=True)
    return rows


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--plugin", type=Path, default=binary("Amp"))
    parser.add_argument("--rate", type=int, choices=RATES)
    parser.add_argument("--cache", type=Path, help="Keep reference captures for the next build")
    parser.add_argument("--out", type=Path, required=True)
    opts = parser.parse_args()
    results = []
    if opts.cache:
        opts.cache.mkdir(parents=True, exist_ok=True)
    for sample_rate in ([opts.rate] if opts.rate else RATES):
        results.extend(sweep(sample_rate, opts.plugin.resolve(), opts.cache))
    opts.out.write_text(json.dumps(results, indent=2, allow_nan=False), encoding="utf-8")
