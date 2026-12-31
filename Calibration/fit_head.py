"""Fine-tune the amplifier, including optional three-band dynamics, offline.

Input is capture_head.py's fixed-duration mono or dual-mono set. Output is a
separate candidate profile. Only the exported coefficients ship in the plug-in.
"""
import argparse
from pathlib import Path
import numpy as np
import torch
from torch import nn
from export import HERE, TRIM

BANDS = ("postLow", "postMid", "postHigh")


def soft_clip(x):
    u = x.clamp(-2, 2)
    return u * (1 - .25 * u.abs())


def response(profile, name, size):
    """Match the FIR pre-roll and the DC correction used by export.py."""
    impulse = profile[name].astype(float)
    start = TRIM.get(name, 0)
    h = impulse[start:].copy()
    h[0] += impulse[:start].sum()
    padded = np.pad(h, (0, size - len(h)))
    if name == "pre":
        padded = np.roll(padded, -3)
    return np.fft.rfft(padded)


def allocate_band_taps(profile, rate):
    """Move taps from a short treble response to the longer bass and mid tails."""
    for name, seconds in zip(BANDS, (.176, .176, .026)):
        length = TRIM[name] + round(seconds * rate)
        h = profile[name]
        if len(h) > length:
            h = h[:length].copy()
            fade = round(.006 * rate)
            h[-fade:] *= np.linspace(1, 0, fade)
        profile[name] = np.pad(h, (0, length - len(h)))


class BandFit(nn.Module):
    """Learn causal corrections in the existing audio and detector filters."""

    def __init__(self, rate, size, profile, post, real):
        super().__init__()
        self.size = size
        self.delta = nn.Parameter(real(np.zeros((*post.shape, 2))))
        self.early = nn.Parameter(real(np.zeros((3, 64))))
        self.sense = nn.Parameter(real(np.zeros((post.shape[-1], 2))))
        self.curve = nn.Parameter(real(np.zeros((3, 3))))
        self.scale = real([[1, 1, .015]])
        self.early_weight = real([[.002], [.005], [.06]])
        # Allow extra correction near the oversampling filter's cutoff.
        self.weight = post.abs() + .16
        self.weight[2] += real(32 * (np.fft.rfftfreq(size) * 2) ** 4)
        time = np.arange(size)
        lengths = np.array([len(profile[name]) - TRIM[name] for name in BANDS])
        mask = (time < lengths[:, None]) * (.35 + .65 * np.exp(-time / (.018 * rate)))
        mask[2] *= np.clip((lengths[2] - time) / (.006 * rate), 0, 1)
        self.support = real(mask)
        self.side_support = real((time < len(profile["sidechain"])) *
                                 (.18 + .82 * np.exp(-time / (.004 * rate))))

    def audio_ir(self):
        h = torch.fft.irfft(torch.view_as_complex(self.delta) * self.weight) * self.support
        early = nn.functional.pad(self.early * self.early_weight, (0, self.size - self.early.shape[1]))
        return h + early

    def detector_ir(self, side):
        return torch.fft.irfft(torch.view_as_complex(self.sense) * side) * self.side_support

    def regularization(self):
        return (.025 * self.delta.square().mean() + .05 * self.sense.square().mean()
                + .002 * self.curve.square().mean())


class Head(nn.Module):
    def __init__(self, rate, size, profile, device, fit_bands=False):
        super().__init__()

        def real(x):
            return torch.as_tensor(x, dtype=torch.float32, device=device)

        def spectrum(x):
            return torch.as_tensor(x, dtype=torch.complex64, device=device)

        self.drive = real(profile["drive"])
        self.dynamics = real(profile["dynamics"])
        self.saturation = nn.Parameter(real([float(profile["saturation"])]))
        self.trim = nn.Parameter(real(np.zeros((3, 1))))
        self.base = spectrum(response(profile, "pre", size))
        self.post = spectrum(np.stack([response(profile, name, size) for name in BANDS]))
        self.cab = spectrum(response(profile, "cab", size))
        self.side = spectrum(response(profile, "sidechain", size))
        self.bands = BandFit(rate, size, profile, self.post, real) if fit_bands else None

        # Use a smooth complex correction, with denser control points in the bass.
        freq = np.fft.rfftfreq(size, 1 / rate)
        knots = np.unique(np.rint(np.linspace(0, 1, 155)**2 * (len(freq) - 1)))
        positions = np.interp(np.arange(len(freq)), knots, np.arange(len(knots)))
        self.index = real(positions).long().clip(0, len(knots) - 2)
        self.frac = (real(positions) - self.index)[:, None]
        self.correction = nn.Parameter(real(np.zeros((len(knots), 2))))
        self.weight = real(np.clip(1800 / (freq + 1), .08, 1))
        t = np.fft.fftfreq(size) * size
        length = len(profile["pre"]) - TRIM["pre"]
        self.support = real(((t >= -3) & (t < length - 3)) * np.clip((.022 * rate - t) / (.006 * rate), 0, 1))
        if fit_bands:
            # Correct the short ring after a hard mute without moving the DC null.
            self.transient = nn.Parameter(real(np.zeros(length)))
            self.transient_weight = real(.000045 + .00084 * np.exp(-t.clip(0) / (.001 * rate)))

        # Four shifted FIR phases, matching the C++ interpolation and decimation.
        def phases(h):
            kernels = [np.roll(np.pad(h[i::4], (0, size - len(h[i::4]))), -4) for i in range(4)]
            return torch.fft.rfft(real(np.stack(kernels)))

        sinc = np.sinc(np.arange(-16, 17) / 4)
        self.up = phases(sinc * np.blackman(33))
        down = sinc * np.kaiser(33, 5.)
        self.down = phases(down / down.sum()).conj()
        pole = np.exp(-100 / rate)
        self.smoother = spectrum((1 - pole) / (1 - pole * np.exp(-2j * np.pi * freq / rate)))

    def correction_ir(self):
        values = torch.lerp(self.correction[self.index], self.correction[self.index + 1], self.frac)
        delta = self.base * torch.view_as_complex(values.contiguous()) * self.weight
        h = torch.fft.irfft(delta)
        if self.bands is not None:
            taps = nn.functional.pad(self.transient, (0, len(h) - len(self.transient)))
            h = h + torch.roll(taps, -3) * self.transient_weight
        return h * self.support

    def predict(self, x, drive, active_channels=2):
        scale = self.saturation
        first = soft_clip(x * scale) / scale
        correction = torch.fft.rfft(self.correction_ir())
        pre = self.base + correction - correction[0].real
        stage = torch.fft.rfft(first) * pre
        up = torch.fft.irfft(stage[:, None] * self.up)
        distorted = soft_clip(up * self.drive[drive, None, None])
        down = (torch.fft.rfft(distorted) * self.down).sum(1)
        post, side = self.post, self.side
        curve = self.dynamics[:, :3]
        if self.bands is not None:
            post = post + torch.fft.rfft(self.bands.audio_ir())
            side = side + torch.fft.rfft(self.bands.detector_ir(side))
            curve = curve + self.bands.curve * self.bands.scale
        bands = down[:, None] * post
        # Fit the detector jointly only when calibrating the three bands.
        detector_input = bands if self.bands is not None else bands.detach()
        key = torch.fft.irfft(detector_input * side)
        power = torch.fft.irfft(torch.fft.rfft(key.square() * active_channels) * self.smoother)
        if self.bands is not None:
            # FFT round-off near silence can destabilise the sidechain gradient.
            floor = power.detach().amax(dim=-1, keepdim=True) * 6.e-7
            power = torch.maximum(power, floor)
        level = 10 * torch.log10(power.clamp_min(1.e-11))
        low, high, slope = curve[:, :, None].unbind(1)
        trim = self.dynamics[:, 3:] + self.trim
        db = trim + .18377223 * (low - level).relu() - slope * (level - high).relu()
        return (torch.fft.irfft(bands) * torch.exp(.11512925465 * db.clamp_max(0))).sum(1)

    def forward(self, x, target, drive, active_channels=2):
        def relative_error(error, reference):
            return error.square().mean(1) / (reference.square().mean(1) + 2.e-14)

        error = self.predict(x, drive, active_channels) - target
        dry = relative_error(error, target)
        rendered = torch.fft.irfft(torch.fft.rfft(torch.cat([error, target])) * self.cab)
        wet = relative_error(*rendered.chunk(2, dim=0))
        return torch.stack([dry, wet])

    @torch.no_grad()
    def candidate(self, seed):
        data = {name: values.copy() for name, values in seed.items()}
        h = self.correction_ir().cpu().numpy().astype(float)
        h[0] -= h.sum()
        tail = data["pre"][TRIM["pre"]:]
        tail += np.roll(h, 3)[:len(tail)]
        data["dynamics"][:, 3] += self.trim.flatten().cpu().numpy()
        data["saturation"] = np.asarray(self.saturation.item(), dtype="<f4")
        if self.bands is not None:
            for name, impulse in zip(BANDS, self.bands.audio_ir().cpu().numpy()):
                tail = data[name][TRIM[name]:]
                tail += impulse[:len(tail)]
            detector = data["sidechain"]
            detector += self.bands.detector_ir(self.side)[:len(detector)].cpu().numpy()
            data["dynamics"][:, :3] += (self.bands.curve * self.bands.scale).cpu().numpy()
        return data


def fit(args):
    torch.manual_seed(6559)
    torch.set_num_threads(3)
    device = "cuda" if torch.cuda.is_available() else "cpu"
    with np.load(args.capture, allow_pickle=False) as data:
        rate = int(data["rate"])
        x = torch.as_tensor(data["x"], device=device)
        y = torch.as_tensor(data["y"], device=device)
        drives = torch.as_tensor(data["drive"], dtype=torch.long, device=device)
        channels = data.get("active_channels", np.full(len(x), 2))
        if channels.shape != (len(x),) or not np.isin(channels, (1, 2)).all():
            raise ValueError("Expected one or two active channels per burst")
        active = torch.as_tensor(channels, device=device, dtype=x.dtype)[:, None, None]
    if x.shape[0] != 96 or y.shape != (len(drives), *x.shape):
        raise ValueError("Expected the complete capture_head.py data set")
    with np.load(args.seed or HERE / "Data" / f"{rate}.npz", allow_pickle=False) as archive:
        seed = dict(archive)
    if args.bands:
        if x.shape[1] < .55 * rate:
            raise ValueError("Band calibration needs the longer --train-di / --validate-di capture")
        allocate_band_taps(seed, rate)
    model = Head(rate, x.shape[-1], seed, device, args.bands)
    groups = [
        dict(params=[model.correction], lr=.0001 if args.bands else .00018),
        dict(params=[model.saturation], lr=.0002 if args.bands else .0008),
        dict(params=[model.trim], lr=.001 if args.bands else .002),
    ]
    if args.bands:
        groups.extend([
            dict(params=[model.bands.delta], lr=.0009),
            dict(params=[model.bands.early, model.bands.sense], lr=.002),
            dict(params=[model.bands.curve], lr=.004),
            dict(params=[model.transient], lr=.0003),
        ])
    optimizer = torch.optim.Adam(groups)
    ids = torch.arange(y.shape[0] * len(x), device=device)
    train = ids[ids % len(x) < 80]
    valid = ids[ids % len(x) >= 80]

    def evaluate(indices):
        take = indices % len(x)
        setting = indices // len(x)
        return model(x[take], y[setting, take], drives[setting], active[take])

    print(f"{device} at {rate} Hz. Each Drive setting has 80 training and 16 validation bursts.")
    best_score = float("inf")
    best = None
    for step in range(args.steps + 1):
        if step in (args.steps // 2, args.steps * 4 // 5, args.steps * 19 // 20):
            for group in optimizer.param_groups:
                group["lr"] *= .33
        if step % 100 == 0 or step == args.steps:
            with torch.no_grad():
                errors = torch.cat([evaluate(batch) for batch in valid.split(10)], dim=1)
                score = torch.log(1.e-6 + errors).mean().item()
                db = 10 * torch.log10(errors.clamp_min(1.e-12)).mean(1)
                print(f"{step}  head {db[0]:.2f} dB  cab {db[1]:.2f} dB", flush=True)
                if score < best_score:
                    best_score = score
                    best = model.candidate(seed)
        if step == args.steps:
            break
        batch = torch.randint(len(train), (12 if rate < 60000 else 8,), device=device)
        dry, wet = evaluate(train[batch])
        if args.bands:
            loss = torch.log(.000004 + .60 * dry + .40 * wet).mean() + model.bands.regularization()
            loss += 12 * model.correction.square().mean() + 98 * model.correction.diff(dim=0).square().mean()
        else:
            loss = torch.log(.000015 + .58 * dry + .42 * wet).mean()
            loss += 15 * model.correction.square().mean() + 110 * model.correction.diff(dim=0).square().mean()
        optimizer.zero_grad(set_to_none=True)
        loss.backward()
        optimizer.step()
    if best is None:
        raise ValueError("No finite validation score")
    with args.out.open("xb") as file:
        np.savez_compressed(file, **best)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", type=Path)
    parser.add_argument("--seed", type=Path, help="Starting profile, same sample rate as the capture")
    parser.add_argument("--steps", type=int, default=1200)
    parser.add_argument("--bands", action="store_true", help="Jointly fit the band responses and dynamics to DI")
    parser.add_argument("--out", type=Path, required=True)
    options = parser.parse_args()
    if options.out.exists() or options.out.suffix != ".npz" or options.steps < 1:
        parser.error("Choose a new .npz path and a positive step count")
    fit(options)
