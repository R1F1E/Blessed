"""Measure a cabinet impulse, Lo-Fi impulse and tone-stack coefficients via the audio ports."""
import argparse
from pathlib import Path
import sys
import numpy as np

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "Tests"))
import compare


def impulse(file, rate, control, seconds):
    position = rate // 4
    x = np.zeros((1, rate // 2), dtype=np.float32)
    x[0, position] = 1
    processor = compare.load(file, {**compare.bare, control: 1})
    y = processor(x, rate, 512)[0]
    # Pedalboard has already compensated reported plug-in latency.
    h = y[position:position + int(rate * seconds)]
    if not np.isfinite(h).all() or np.max(abs(h)) < 1.e-8:
        raise ValueError("No usable response from " + control)
    return h.copy()


def fit_section(neutral, processed, order):
    # y[n] = b0*x[n] + b1*x[n-1] + b2*x[n-2] - a1*y[n-1] - a2*y[n-2]
    x = neutral.astype(float)
    y = processed.astype(float)
    basis = [np.roll(x, k) for k in range(order + 1)]
    basis.extend(-np.roll(y, k) for k in range(1, order + 1))
    a = np.column_stack(basis)[order:]
    target = y[order:]
    coeff, _, rank, _ = np.linalg.lstsq(a, target, rcond=None)
    if rank < a.shape[1]:
        raise ValueError("Probe does not excite the full section")
    residual_db = compare.db(np.linalg.norm(a @ coeff - target) / np.linalg.norm(target))
    row = np.zeros(5)
    row[:order + 1] = coeff[:order + 1]
    row[3:3 + order] = coeff[order + 1:]
    if np.any(abs(np.roots([1, *row[3:]])) >= 1):
        raise ValueError("Unstable measured section")
    return row, residual_db


def tone_stack(file, rate):
    rng = np.random.default_rng(4108)
    # Reuse exactly the same noise and reset the processor for each measurement.
    n = max(8192, int(rate * .25))
    x = rng.normal(0, .03, (2, n)).astype(np.float32)
    processor = compare.load(file, dict(compare.bare, amplifier_power=1))
    neutral = processor(x, rate, 512)[0, n // 2:]
    for name in ("amp_lo", "amp_mid", "amp_hi", "amp_presence"):
        control = processor.parameters[name]
        rows = np.zeros((25, 5))
        errors = []
        for i in range(25):
            if i == 12:
                continue
            control.raw_value = i / 24
            y = processor(x, rate, 512)[0, n // 2:]
            rows[i], error = fit_section(neutral, y, 1 if name == "amp_presence" else 2)
            errors.append(error)
        control.raw_value = .5
        # At unity the filter is unidentifiable. Use cancelling, stable poles and zeros.
        a1, a2 = .5 * (rows[11, 3:] + rows[13, 3:])
        rows[12] = [1, a1, a2, a1, a2]
        print(f"{name} worst equation residual {max(errors):.1f} dB")
        yield rows


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--reference", type=Path, default=compare.reference)
    parser.add_argument("--rate", type=int, default=48000, choices=(44100, 48000, 88200, 96000))
    parser.add_argument("--out", type=Path, required=True, help="New .npz file, never replaces the live bank")
    options = parser.parse_args()
    source = options.reference.resolve()
    if options.out.suffix != ".npz" or options.out.exists():
        parser.error("Choose a new .npz file")
    cab = impulse(source, options.rate, "cab_power", .072)
    lofi = impulse(source, options.rate, "lo_fi", .025)
    eq = np.stack(list(tone_stack(source, options.rate))).astype("<f4")
    with options.out.open("xb") as handle:
        np.savez_compressed(handle, rate=options.rate, cab=cab, lofi=lofi, eq=eq)
    print(options.out, "cab", cab.shape, "lofi", lofi.shape, "eq", eq.shape)
