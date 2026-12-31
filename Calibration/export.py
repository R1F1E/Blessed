"""Pack editable NumPy responses for the C++ engine. Run from any directory."""
from pathlib import Path
import numpy as np

HERE = Path(__file__).resolve().parent
BANK = HERE.parent / "Source" / "Profiles.bin"
RATES = (44100, 48000, 88200, 96000)
# Same order as Calibration::Filter in Engine.h. All impulses are mono.
KERNELS = ("pre", "postLow", "postMid", "postHigh", "sidechain", "cab", "lofi", "dirt")
# Offline fits include 40 and 72 pre-roll samples respectively. The live
# processor spends three samples here and eight in the 4x polyphase clipper.
TRIM = {"pre": 37, "postLow": 72, "postMid": 72, "postHigh": 72}


def pack():
    blocks = []
    for rate in RATES:
        with np.load(HERE / "Data" / f"{rate}.npz", allow_pickle=False) as profile:
            for key, shape in (("drive", (101,)), ("saturation", ()), ("dynamics", (3, 4)),
                               ("eq", (4, 25, 5)), ("cuts", (2, 101, 5)), ("octave", (101, 5))):
                table = profile[key]
                if table.shape != shape:
                    raise ValueError(f"{rate} Hz {key} must have shape {shape}")
                if key == "saturation" and table <= 0:
                    raise ValueError("Input saturation factor must be positive")
                blocks.append(table.ravel())
            for key in KERNELS:
                impulse = profile[key]
                if impulse.ndim != 1 or not 0 < impulse.size <= rate:
                    raise ValueError(f"{rate} Hz {key} needs 1..{rate} taps")
                if key in TRIM:
                    start = TRIM[key]
                    if impulse.size <= start:
                        raise ValueError(f"{key} needs more than {start} taps")
                    original = impulse
                    impulse = original[start:].copy()
                    impulse[0] += original[:start].sum(dtype=np.float64)
                blocks.append([impulse.size])
                blocks.append(impulse)
    values = np.concatenate(blocks).astype("<f4")
    if not np.isfinite(values).all():
        raise ValueError("Kernel or coefficient contains nonfinite data")
    return values.tobytes()


if __name__ == "__main__":
    payload = pack()
    if not BANK.exists() or BANK.read_bytes() != payload:
        BANK.write_bytes(payload)
    print(f"{BANK.name}  {len(payload)} bytes, {len(RATES)} sample rates")
