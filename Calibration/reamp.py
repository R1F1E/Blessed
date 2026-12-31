"""Re-amp ONE unchanged DI through two VST3s and write level-matched listening copies."""
from pathlib import Path
import argparse
import json
import sys
import tempfile
import warnings
import wave
import numpy as np
from scipy.io import wavfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "Tests"))
import compare


def read_di(file):
    # Cubase appends iXML metadata to the WAV. Keep warnings about audio data.
    with warnings.catch_warnings():
        warnings.filterwarnings("ignore", message=r"Chunk \(non-data\) not understood, skipping it\.",
                                category=wavfile.WavFileWarning)
        rate, raw = wavfile.read(file)
    if raw.ndim == 1:
        raw = raw[:, None]
    if raw.ndim != 2 or raw.shape[1] not in (1, 2) or len(raw) == 0:
        raise ValueError("Use a mono or stereo WAV")
    if raw.dtype == np.uint8:
        x = (raw.astype(np.float32) - 128) / 128
    elif np.issubdtype(raw.dtype, np.signedinteger):
        x = raw.astype(np.float32) / float(2 ** (8 * raw.itemsize - 1))
    else:
        x = raw.astype(np.float32)
    if not np.isfinite(x).all() or np.max(np.abs(x)) < 1e-7:
        raise ValueError("DI is silent or contains nonfinite samples")
    return rate, np.ascontiguousarray(x.T)


def settled_render(effect, x, rate, block):
    """Let the host deliver the initial parameters before the first DI sample."""
    lead = round(.1 * rate)
    padded = np.pad(x, ((0, 0), (lead, 0)))
    output = effect(padded, rate, block)
    if output.shape != padded.shape or not np.isfinite(output).all():
        raise RuntimeError("Invalid audio returned by the plug-in")
    return output[:, lead:].copy()


def matched_pair(a, b):
    # Measure BEFORE matching. Only these audition copies are gain compensated.
    peak_a = np.max(np.abs(a))
    peak_b = np.max(np.abs(b))
    if min(peak_a, peak_b) < 1e-7:
        raise ValueError("A plug-in returned silence. Check the input level, gate and reference.")
    scale_b = float(np.linalg.norm(a.astype(float)) / np.linalg.norm(b.astype(float)))
    master = min(1.0, .8 / max(float(peak_a), float(peak_b) * scale_b))
    return a * master, b * (scale_b * master)


def write_pcm24(path, rate, audio):
    """Write matched audio in blocks so a long take needs no second interleaved copy."""
    with wave.open(str(path), "wb") as output:
        output.setparams((len(audio), 3, rate, audio.shape[1], "NONE", "not compressed"))
        for start in range(0, audio.shape[1], 65536):
            frames = audio[:, start:start + 65536].T
            samples = np.rint(frames * (1 << 23)).astype("<i4", order="C")
            # Each signed sample uses its three least significant bytes, little endian.
            packed = samples.view(np.uint8).reshape(-1, 4)[:, :3]
            output.writeframesraw(packed.tobytes())


def render(args):
    if args.out.exists():
        raise FileExistsError(f"Choose a new output directory: {args.out}")
    if args.di:
        rate, x = read_di(args.di)
    else:
        rate = 48000
        x = compare.test_input(rate, 1, "pluck")
    if args.channel != "both":
        if len(x) != 2:
            raise ValueError("Select left or right only for stereo audio")
        x = x[:1] if args.channel == "left" else x[1:]
        if np.max(np.abs(x)) < 1e-7:
            raise ValueError("The selected DI channel is silent")
    frames = x.shape[1]
    # Equal tail for the gate, cabinet and delay compensation on both sides.
    x = np.pad(x, ((0, 0), (0, rate // 2)))
    if args.stage == "default":
        settings = dict(amp_drive=args.drive / 100, pitch_whammy=.5 + args.shift / 48)
    else:
        settings = dict(compare.bare, amplifier_power=1, amp_drive=args.drive / 100,
                        cab_power=int(args.stage == "cab"))
    ref = compare.load(args.reference.resolve(), settings)
    test = compare.load(args.plugin.resolve(), settings)
    # On this Windows host the reference can exit during native 88.2/96 kHz
    # mono processing. A silent right channel preserves the DI power at its input.
    reference_input = x
    if len(x) == 1 and rate in (88200, 96000):
        reference_input = np.vstack([x, np.zeros_like(x)])
    a = settled_render(ref, reference_input, rate, 128)[:len(x)]
    b = settled_render(test, x, rate, 128)
    if a.shape != x.shape or b.shape != x.shape:
        raise RuntimeError("Unexpected output length or channel layout")
    if args.aligned_24:
        a, b = a[:, :frames], b[:, :frames]
    metrics = compare.stats(a, b)
    metrics.update(sample_rate=int(rate), channels=x.shape[0], reference_channels=len(reference_input),
                   params=settings, stage=args.stage, channel=args.channel, preroll_ms=100,
                   input_frames=frames, output_frames=a.shape[1], aligned_24=args.aligned_24,
                   reference_latency=ref.reported_latency_samples,
                   plugin_latency=test.reported_latency_samples,
                   input_peak_dbfs=compare.db(np.max(np.abs(x))))
    listen_a, listen_b = matched_pair(a, b)
    results = json.dumps(metrics, indent=2, allow_nan=False)
    args.out.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=args.out.parent) as directory:
        staged = Path(directory) / "render"
        staged.mkdir()
        if args.aligned_24:
            write_pcm24(staged / "A-reference.wav", rate, listen_a)
            write_pcm24(staged / "B-Fjord.wav", rate, listen_b)
        else:
            for name, audio in (("DI", x), ("A-reference", listen_a), ("B-Fjord", listen_b)):
                wavfile.write(staged / (name + ".wav"), rate, audio.T.astype(np.float32))
        (staged / "measurement.json").write_text(results, encoding="utf8")
        staged.rename(args.out)
    print(results)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--di", type=Path, help="Mono or stereo dry WAV. Default is an isolated synthetic probe.")
    parser.add_argument("--out", type=Path, required=True, help="New directory for the results")
    parser.add_argument("--drive", type=float, default=50)
    parser.add_argument("--stage", choices=["default", "head", "cab"], default="default",
                        help="Default chain, head only, or head plus cabinet")
    parser.add_argument("--channel", choices=["both", "left", "right"], default="both",
                        help="Keep the file's layout or use one channel from a stereo DI")
    parser.add_argument("--aligned-24", action="store_true",
                        help="Write only the matched PCM24 pair and report, trimmed to the DI frame count")
    parser.add_argument("--shift", type=float, default=0, help="Semitones, -24 to +24")
    parser.add_argument("--reference", type=Path, default=compare.reference)
    parser.add_argument("--plugin", type=Path, default=compare.binary("Amp"))
    options = parser.parse_args()
    if not (0 <= options.drive <= 100 and -24 <= options.shift <= 24):
        parser.error("Use 0..100 for Drive and -24..24 for Shift.")
    if options.stage != "default" and options.shift != 0:
        parser.error("Pitch shift is only active in the default chain")
    render(options)
