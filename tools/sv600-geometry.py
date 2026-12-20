#!/usr/bin/env python3
# sane-sv600: open Linux support for the ScanSnap SV600 overhead scanner
# Copyright (C) 2026 ThArGos
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program.  If not, see <https://www.gnu.org/licenses/>.
#
# Additional permission under GNU GPL version 3 section 7
#
# As a special exception, the copyright holders of sane-sv600 give
# permission for additional uses of this program, modelled on the SANE
# exception.  If you link this program's library code with other files
# to produce an executable, such as a SANE front end that loads it as a
# backend, this does not by itself cause the resulting executable to be
# covered by the GNU General Public License.  Your use of that
# executable is in no way restricted on account of linking this library
# code into it.
#
# This exception does not, however, invalidate any other reasons why
# the executable file might be covered by the GNU General Public
# License.
#
# If you modify this program, you may extend this exception to your
# version of it, but you are not obliged to do so.  If you do not wish
# to do so, delete this exception statement from your version.
"""Fit and apply the SV600 geometric correction for baseline Linux PPMs.

Physical picture: the SV600 head sits on the scanner foot and rotates to sweep
a scan line across the bed, looking progressively further away from the foot.
Each device row is therefore one straight line on the bed seen from a
different distance.  Measured on paired scans, the device rows are already
evenly spaced on the bed, while the horizontal magnification of each row
falls with its distance.  The model is accordingly

    X = A(v) + S(v) * u          Y = B(v) + c1*u + c2*u*v + c3*u^2

with u, v the baseline-PPM column and row normalised by the 5572 x 4429 device
frame, A and S cubic in v, B quadratic in v and the c terms small.  There is no
in-row lens term: adding one did not reduce residuals.

``fit`` measures dense texture correspondences between a Linux baseline PPM and
the image embedded in a Windows ScanSnap PDF of the *same unmoved objects*, and
writes a JSON model.  The Windows output is a reference for ScanSnap's
correction, not physical ground truth; its crop also shifts by tens of pixels
between sessions, so a fitted model carries that session's offset.

The three colour components come from separate sensor lines that do not see
quite the same bed line: component 0 lands below component 1 and component 2
above it by the same amount, growing to about 11 px far from the foot.  The
offset is a property of the device, not of a session, so a built-in default
is used.  ``channels`` measures it again from any textured baseline PPM.

``apply`` writes a new corrected image (PPM, PNG, JPEG or TIFF) from a baseline PPM and a model, and
registers components 0 and 2 onto component 1.  By default it then converts
the device values to sRGB with a global tone curve and 3x3 matrix fitted to
ScanSnap's output (see DEFAULT_COLOUR) and sharpens the brightness with a
band boost shaped like ScanSnap's (see SHARPEN).  It does no illumination
(flat-field) correction yet.
"""

from __future__ import annotations

import argparse
import json
import os
import pathlib
import sys
import tempfile

try:
    import numpy as np
    from PIL import Image
    from scipy import ndimage
except ImportError as error:
    print("sv600 geometry requires numpy, Pillow, and scipy", file=sys.stderr)
    raise SystemExit(2) from error

Image.MAX_IMAGE_PIXELS = None

FORMAT = "sv600-geometry/1"
CHANNELS_FORMAT = "sv600-channels/1"
DEVICE_WIDTH = 5572
DEVICE_HEIGHT = 4429
X_DEGREE = 3
Y_DEGREE = 2

# Fitted on the 2026-12-15 four-album pair (226 inliers, 0.18/0.21 px RMS).
# Used only to seed a new fit; the Y/X offsets are session specific.
SEED_MODEL = {
    "x_coefficients": [
        -18.93316824824416, 352.76852305472767, -2131.507272067056, 481.32362721765065,
        5854.172738241694, -713.2164728545548, 4276.258819160908, -973.6671837483345,
    ],
    "y_coefficients": [
        -41.25219600920681, 4426.1591757666665, 2.7105348459799643,
        1.9583103043783012, 2.4058781036291066, 0.20445210364732702,
    ],
}

# Component 0 relative to component 1 (component 2 is the opposite), in device
# pixels: d = P(v) + u*(e0 + e1*v) + u^2*(e2 + e3*v), P cubic.  Fitted on 870
# patches from three 2026-12 sessions; RMS 0.11 px (x), 0.28 px (y).
CHANNEL_DEGREE = 3
DEFAULT_CHANNELS = {
    "dx_coefficients": [-1.7608, -0.0012, 0.9897, -0.3847, 3.9188, -1.9409, -0.5114, 1.5796],
    "dy_coefficients": [0.7229, -1.1311, 16.7761, -0.1815, 0.1134, -1.0844, -0.1865, 1.8892],
}

# Device values to sRGB: linear = (device/255)**gamma, rgb_linear = matrix @
# linear, then the sRGB transfer curve.  Fitted on 2026-12-16 against a
# ScanSnap Manager scan of the same unmoved comic cover (smooth areas, global
# fit, RMS 10.7 of 255; 25.5 without correction).  No illumination term yet.
DEFAULT_COLOUR = {
    "gamma": 1.4,
    "matrix": [[2.2573, -0.7428, -0.0972],
               [-0.0760, 1.7064, -0.3185],
               [-0.0925, -0.0278, 1.5137]],
}

# Luminance band boost: Y += amount * K * (G(s1) * Y - G(s2) * Y).  amount 1.0
# matches the detail boost measured on ScanSnap output (up to 3.3x at a 5 px
# period); ScanSnap also denoises, so the default is half of that.
SHARPEN = {"k": 6.933, "sigma_fine": 0.978, "sigma_coarse": 1.565}
DEFAULT_SHARPEN = 0.5

ROTATIONS = {
    0: None,
    90: Image.Transpose.ROTATE_90,
    180: Image.Transpose.ROTATE_180,
    270: Image.Transpose.ROTATE_270,
}


class Model:
    """Linux baseline (u, v) to corrected output (X, Y)."""

    def __init__(self, x_coefficients: list[float], y_coefficients: list[float]):
        self.x = np.asarray(x_coefficients, dtype=np.float64)
        self.y = np.asarray(y_coefficients, dtype=np.float64)
        # Degrees follow from the coefficient counts: 2*(dx+1) and (dy+1)+3.
        if self.x.ndim != 1 or self.x.size < 4 or self.x.size % 2 or self.y.ndim != 1 or self.y.size < 5:
            raise ValueError("model coefficient counts do not match this tool's model")
        self.x_degree = self.x.size // 2 - 1
        self.y_degree = self.y.size - 4

    @staticmethod
    def x_basis(un: np.ndarray, vn: np.ndarray, degree: int) -> np.ndarray:
        powers = [vn ** k for k in range(degree + 1)]
        return np.stack(powers + [un * p for p in powers], axis=-1)

    @staticmethod
    def y_basis(un: np.ndarray, vn: np.ndarray, degree: int) -> np.ndarray:
        powers = [vn ** k for k in range(degree + 1)]
        return np.stack(powers + [un, un * vn, un ** 2], axis=-1)

    @classmethod
    def fit(cls, u: np.ndarray, v: np.ndarray, x: np.ndarray, y: np.ndarray,
            x_degree: int = X_DEGREE, y_degree: int = Y_DEGREE) -> "Model":
        un, vn = u / DEVICE_WIDTH, v / DEVICE_HEIGHT
        px = np.linalg.lstsq(cls.x_basis(un, vn, x_degree), x, rcond=None)[0]
        py = np.linalg.lstsq(cls.y_basis(un, vn, y_degree), y, rcond=None)[0]
        return cls(px.tolist(), py.tolist())

    def forward(self, u: np.ndarray, v: np.ndarray) -> tuple[np.ndarray, np.ndarray]:
        un, vn = u / DEVICE_WIDTH, v / DEVICE_HEIGHT
        return (self.x_basis(un, vn, self.x_degree) @ self.x,
                self.y_basis(un, vn, self.y_degree) @ self.y)

    def shifted(self, dx: float, dy: float) -> "Model":
        x, y = self.x.copy(), self.y.copy()
        x[0] += dx
        y[0] += dy
        return Model(x.tolist(), y.tolist())

    def inverse(self, x: np.ndarray, y: np.ndarray, iterations: int = 8) -> tuple[np.ndarray, np.ndarray]:
        """Solve forward(u, v) == (x, y) for (u, v) by alternating solves."""
        n = self.x_degree + 1
        a, s = self.x[:n], self.x[n:]
        b, c1, c2, c3 = self.y[:self.y_degree + 1], self.y[-3], self.y[-2], self.y[-1]
        vn = (y - b[0]) / b[1]
        un = np.full_like(vn, 0.5)
        for _ in range(iterations):
            un = (x - np.polynomial.polynomial.polyval(vn, a)) / np.polynomial.polynomial.polyval(vn, s)
            residual = (np.polynomial.polynomial.polyval(vn, b) + c1 * un + c2 * un * vn + c3 * un ** 2) - y
            slope = np.polynomial.polynomial.polyval(vn, np.polynomial.polynomial.polyder(b)) + c2 * un
            vn = vn - residual / slope
        return un * DEVICE_WIDTH, vn * DEVICE_HEIGHT


def channel_basis(u: np.ndarray, v: np.ndarray) -> np.ndarray:
    un, vn = u / DEVICE_WIDTH, v / DEVICE_HEIGHT
    return np.stack([vn ** k for k in range(CHANNEL_DEGREE + 1)]
                    + [un, un * vn, un ** 2, un ** 2 * vn], axis=-1)


def channel_offset(channels: dict, u: np.ndarray, v: np.ndarray) -> tuple[np.ndarray, np.ndarray]:
    """Offset of component 0 from component 1 at device (u, v)."""
    basis = channel_basis(u, v)
    return (basis @ np.asarray(channels["dx_coefficients"]),
            basis @ np.asarray(channels["dy_coefficients"]))


ENCODE_STEPS = 4096
_SRGB_ENCODE = None


def to_srgb(device: np.ndarray, colour: dict) -> np.ndarray:
    """Device-order uint8 RGB to sRGB uint8 with the global colour model.

    The per-channel power curve and the sRGB transfer curve are lookup tables;
    only the 3x3 matrix is computed per pixel."""
    global _SRGB_ENCODE
    if _SRGB_ENCODE is None:
        level = np.linspace(0.0, 1.0, ENCODE_STEPS)
        encoded = np.where(level <= 0.0031308, 12.92 * level, 1.055 * level ** (1 / 2.4) - 0.055)
        _SRGB_ENCODE = (encoded * 255.0 + 0.5).astype(np.uint8)
    decode = (np.arange(256, dtype=np.float32) / 255.0) ** np.float32(colour["gamma"])
    linear = decode[device] @ np.asarray(colour["matrix"], dtype=np.float32).T
    index = np.clip(linear * (ENCODE_STEPS - 1) + 0.5, 0, ENCODE_STEPS - 1).astype(np.intp)
    return _SRGB_ENCODE[index]


def sharpen(image: np.ndarray, amount: float) -> np.ndarray:
    """Boost fine luminance detail of an sRGB uint8 image (no colour halos)."""
    if amount <= 0:
        return image
    luma = image.astype(np.float32) @ np.array([0.299, 0.587, 0.114], dtype=np.float32)
    detail = amount * SHARPEN["k"] * (ndimage.gaussian_filter(luma, SHARPEN["sigma_fine"])
                                      - ndimage.gaussian_filter(luma, SHARPEN["sigma_coarse"]))
    return np.clip(image + detail[..., None] + 0.5, 0, 255).astype(np.uint8)


def finish(device: np.ndarray, amount: float = DEFAULT_SHARPEN) -> np.ndarray:
    """Device values to the final sRGB look: colour model, then sharpening."""
    return sharpen(to_srgb(device, DEFAULT_COLOUR), amount)


def write_new(path: pathlib.Path, write) -> None:
    """Create path with write(handle), never replacing or half-writing a file.

    The data goes to a private (0600) temporary file in the same directory,
    which is then hard-linked to path; the link fails with FileExistsError if
    path appeared meanwhile.  Raises FileExistsError if path exists."""
    path = pathlib.Path(path)
    if path.exists():
        raise FileExistsError(f"refusing to overwrite {path}")
    fd, temporary = tempfile.mkstemp(dir=path.parent, prefix=f".{path.name}.", suffix=".part")
    try:
        with os.fdopen(fd, "wb") as handle:
            write(handle)
        os.link(temporary, path)
    finally:
        os.unlink(temporary)


IMAGE_FORMATS = {".png": "PNG", ".jpg": "JPEG", ".jpeg": "JPEG", ".tif": "TIFF", ".tiff": "TIFF",
                 ".ppm": "PPM"}


def save_image(path: pathlib.Path, image: np.ndarray, dpi: int = 300) -> None:
    """Write a new 8-bit RGB image; the format follows the suffix (PNG, JPEG, TIFF, PPM)."""
    form = IMAGE_FORMATS.get(pathlib.Path(path).suffix.lower())
    if form is None:
        raise ValueError(f"{path}: use a .png, .jpg, .tif or .ppm name")
    options = {"quality": 95} if form == "JPEG" else {}
    if form != "PPM":
        options["dpi"] = (dpi, dpi)
    write_new(path, lambda handle: Image.fromarray(image).save(handle, format=form, **options))


def load_gray(path: pathlib.Path, rotation: int = 0) -> np.ndarray:
    with Image.open(path) as image:
        image = image.convert("L")
        if ROTATIONS[rotation] is not None:
            image = image.transpose(ROTATIONS[rotation])
        return np.asarray(image, dtype=np.float32)


def phase_shift(target: np.ndarray, source: np.ndarray) -> tuple[float, float, float]:
    """Return (dx, dy, confidence) with target(p) ~= source(p - d)."""
    window = np.outer(np.hanning(target.shape[0]), np.hanning(target.shape[1]))
    spectrum = np.fft.fft2((target - target.mean()) * window) * np.conj(
        np.fft.fft2((source - source.mean()) * window))
    correlation = np.fft.ifft2(spectrum / np.maximum(np.abs(spectrum), 1e-9)).real
    index = np.unravel_index(np.argmax(correlation), correlation.shape)
    peak = correlation[index]
    shift = []
    for axis, size in enumerate(correlation.shape):
        before, after = list(index), list(index)
        before[axis] = (index[axis] - 1) % size
        after[axis] = (index[axis] + 1) % size
        y0, y2 = correlation[tuple(before)], correlation[tuple(after)]
        denominator = y0 - 2.0 * peak + y2
        sub = float(np.clip(0.5 * (y0 - y2) / denominator, -0.5, 0.5)) if denominator else 0.0
        whole = index[axis] if index[axis] <= size // 2 else index[axis] - size
        shift.append(whole + sub)
    # Centre the peak before masking it, so a near-zero shift's wrapped
    # shoulder is not mistaken for a competing peak.
    centred = np.roll(correlation, (correlation.shape[0] // 2 - index[0],
                                    correlation.shape[1] // 2 - index[1]), axis=(0, 1))
    cy, cx = correlation.shape[0] // 2, correlation.shape[1] // 2
    centred[cy - 3:cy + 4, cx - 3:cx + 4] = -np.inf
    return shift[1], shift[0], float(peak / max(float(centred.max()), 1e-9))


def correspond(linux: np.ndarray, reference: np.ndarray, model: Model, step: int, half: int,
               minimum_confidence: float, minimum_contrast: float = 10.0) -> np.ndarray:
    """Rows of (u, v, X, Y, confidence) for textured patches."""
    found = []
    offsets = np.mgrid[-half:half, -half:half].astype(np.float64)
    for v in range(half, linux.shape[0] - half, step):
        for u in range(half, linux.shape[1] - half, step):
            patch = linux[v - half:v + half, u - half:u + half]
            if patch.std() < minimum_contrast:
                continue
            xs, ys = model.forward(u + offsets[1], v + offsets[0])
            if (xs.min() < 0 or ys.min() < 0 or xs.max() > reference.shape[1] - 2
                    or ys.max() > reference.shape[0] - 2):
                continue
            sampled = ndimage.map_coordinates(reference, [ys, xs], order=1)
            if sampled.std() < minimum_contrast:
                continue
            dx, dy, confidence = phase_shift(patch, sampled)
            if confidence < minimum_confidence or abs(dx) > half / 2 or abs(dy) > half / 2:
                continue
            x, y = model.forward(np.array([u - dx]), np.array([v - dy]))
            found.append((u, v, float(x[0]), float(y[0]), confidence))
    return np.asarray(found, dtype=np.float64).reshape(-1, 5)


def robust_fit(matches: np.ndarray, x_degree: int, y_degree: int,
               rounds: int = 4, cutoff: float = 3.0) -> tuple[Model, np.ndarray]:
    keep = np.ones(len(matches), dtype=bool)
    for _ in range(rounds):
        model = Model.fit(*matches[keep, :4].T, x_degree=x_degree, y_degree=y_degree)
        x, y = model.forward(matches[:, 0], matches[:, 1])
        error = np.hypot(x - matches[:, 2], y - matches[:, 3])
        scale = 1.4826 * float(np.median(error[keep]))
        keep = error < max(cutoff * scale, 1.0)
    return model, keep


def coarse_shift(linux: np.ndarray, reference: np.ndarray, seed: Model) -> tuple[Model, int]:
    """Large-patch pass that absorbs the session-specific crop offset."""
    matches = correspond(linux, reference, seed, step=300, half=256, minimum_confidence=3.0)
    if len(matches) < 8:
        return seed, len(matches)
    x, y = seed.forward(matches[:, 0], matches[:, 1])
    return seed.shifted(float(np.median(matches[:, 2] - x)), float(np.median(matches[:, 3] - y))), len(matches)


def command_fit(args: argparse.Namespace) -> int:
    if args.model.exists():
        print(f"Refusing to overwrite {args.model}", file=sys.stderr)
        return 2
    linux = load_gray(args.linux)
    if linux.shape != (DEVICE_HEIGHT, DEVICE_WIDTH):
        print(f"{args.linux} is not a {DEVICE_WIDTH}x{DEVICE_HEIGHT} baseline PPM", file=sys.stderr)
        return 2
    seed = Model(**SEED_MODEL)
    if args.seed:
        seed = Model(**{k: json.loads(args.seed.read_text())[k] for k in ("x_coefficients", "y_coefficients")})

    rotations = [0, 90, 180, 270] if args.rotate == "auto" else [int(args.rotate)]
    best = None
    for rotation in rotations:
        reference = load_gray(args.windows, rotation)
        shifted, count = coarse_shift(linux, reference, seed)
        print(f"rotation {rotation}: {count} coarse matches", file=sys.stderr)
        if best is None or count > best[2]:
            best = (rotation, reference, count, shifted)
    rotation, reference, count, model = best
    if count < 8:
        print("Too few coarse matches; are both images of the same unmoved objects?", file=sys.stderr)
        return 1

    for _ in range(3):
        matches = correspond(linux, reference, model, step=args.step, half=args.half,
                             minimum_confidence=args.minimum_confidence)
        if len(matches) < 8 * (seed.x_degree + 1):
            print(f"Only {len(matches)} fine matches; need more texture", file=sys.stderr)
            return 1
        # The seed's polynomial degrees carry through to the new model.
        model, keep = robust_fit(matches, seed.x_degree, seed.y_degree)

    x, y = model.forward(matches[:, 0], matches[:, 1])
    rx, ry = (x - matches[:, 2])[keep], (y - matches[:, 3])[keep]
    inliers = matches[keep]
    report = {
        "format": FORMAT,
        "model": "X = A(v) + S(v)*u ; Y = B(v) + c1*u + c2*u*v + c3*u^2 ; "
                 "u = column/5572, v = row/4429 ; x_coefficients = A0..An, S0..Sn ; "
                 "y_coefficients = B0..Bm, c1, c2, c3 (degrees follow from the counts)",
        "device_frame": [DEVICE_WIDTH, DEVICE_HEIGHT],
        "output_frame": [int(reference.shape[1]), int(reference.shape[0])],
        "x_coefficients": model.x.tolist(),
        "y_coefficients": model.y.tolist(),
        "fit": {
            "linux": str(args.linux),
            "windows": str(args.windows),
            "windows_rotation_degrees_ccw": rotation,
            "matches": int(len(matches)),
            "inliers": int(keep.sum()),
            "rms_x_px": float(np.sqrt(np.mean(rx ** 2))),
            "rms_y_px": float(np.sqrt(np.mean(ry ** 2))),
            "covered_rows": [float(inliers[:, 1].min()), float(inliers[:, 1].max())],
            "covered_columns": [float(inliers[:, 0].min()), float(inliers[:, 0].max())],
        },
    }
    write_new(args.model, lambda handle: handle.write((json.dumps(report, indent=1) + "\n").encode()))
    fit = report["fit"]
    print(f"Model written to {args.model}: {fit['inliers']}/{fit['matches']} inliers, "
          f"RMS {fit['rms_x_px']:.2f}/{fit['rms_y_px']:.2f} px, rows "
          f"{fit['covered_rows'][0]:.0f}-{fit['covered_rows'][1]:.0f}")
    return 0


def measure_channels(image: np.ndarray, step: int = 100, half: int = 64) -> np.ndarray:
    """Rows of (u, v, dx, dy): half the component 0 minus component 2 shift."""
    found = []
    for v in range(half, image.shape[0] - half, step):
        for u in range(half, image.shape[1] - half, step):
            window = image[v - half:v + half, u - half:u + half]
            middle = window[:, :, 1]
            if middle.std() < 6:
                continue
            x0, y0, conf0 = phase_shift(window[:, :, 0], middle)
            x2, y2, conf2 = phase_shift(window[:, :, 2], middle)
            if min(conf0, conf2) < 2 or max(abs(x0), abs(x2)) > 20 or max(abs(y0), abs(y2)) > 30:
                continue
            found.append((u, v, (x0 - x2) / 2, (y0 - y2) / 2))
    return np.asarray(found, dtype=np.float64).reshape(-1, 4)


def command_channels(args: argparse.Namespace) -> int:
    if args.output.exists():
        print(f"Refusing to overwrite {args.output}", file=sys.stderr)
        return 2
    parts = []
    for path in args.input:
        with Image.open(path) as image:
            if image.mode != "RGB" or image.size != (DEVICE_WIDTH, DEVICE_HEIGHT):
                print(f"{path} is not a {DEVICE_WIDTH}x{DEVICE_HEIGHT} RGB baseline PPM", file=sys.stderr)
                return 2
            parts.append(measure_channels(np.asarray(image, dtype=np.float32)))
    found = np.concatenate(parts)
    if len(found) < 50:
        print(f"Only {len(found)} textured patches; scan something with more detail", file=sys.stderr)
        return 1
    basis = channel_basis(found[:, 0], found[:, 1])
    report = {"format": CHANNELS_FORMAT, "patches": int(len(found))}
    for name, column in (("dx", 2), ("dy", 3)):
        keep = np.ones(len(found), dtype=bool)
        for _ in range(4):
            coefficients = np.linalg.lstsq(basis[keep], found[keep, column], rcond=None)[0]
            error = basis @ coefficients - found[:, column]
            keep = np.abs(error) < max(3 * 1.4826 * float(np.median(np.abs(error[keep]))), 0.3)
        report[f"{name}_coefficients"] = coefficients.tolist()
        report[f"rms_{name}_px"] = float(np.sqrt(np.mean(error[keep] ** 2)))
    write_new(args.output, lambda handle: handle.write((json.dumps(report, indent=1) + "\n").encode()))
    far = channel_offset(report, np.array([DEVICE_WIDTH / 2]), np.array([DEVICE_HEIGHT - 300.0]))
    print(f"Wrote {args.output}: {len(found)} patches, RMS {report['rms_dx_px']:.2f}/"
          f"{report['rms_dy_px']:.2f} px, far-edge offset {far[0][0]:+.1f}/{far[1][0]:+.1f} px")
    return 0


GRID_STEP = 16


class SamplingMaps:
    """Per-component device (u, v) for output pixels, solved on a coarse grid.

    The mapping is smooth, so it is solved exactly every GRID_STEP output
    pixels and interpolated linearly in between (error about 0.001 px)."""

    def __init__(self, model: Model, channels: dict | None, width: int, height: int,
                 step: int = GRID_STEP):
        self.step = step
        gx = np.arange(0, width + 2 * step, step, dtype=np.float64)
        gy = np.arange(0, height + 2 * step, step, dtype=np.float64)
        u, v = model.inverse(*np.meshgrid(gx, gy))
        dx, dy = channel_offset(channels, u, v) if channels else (np.zeros_like(u), np.zeros_like(v))
        # Interpolate along x once: coarse rows x full width, per component.
        x = np.arange(width) / step
        i0 = x.astype(np.intp)
        t = (x - i0)[None, :]
        self.rows = [tuple(c[:, i0] * (1 - t) + c[:, i0 + 1] * t
                           for c in (u + sign * dx, v + sign * dy))
                     for sign in (1.0, 0.0, -1.0)]

    def block(self, component: int, top: int, bottom: int) -> tuple[np.ndarray, np.ndarray]:
        y = np.arange(top, bottom) / self.step
        j0 = y.astype(np.intp)
        s = (y - j0)[:, None]
        return tuple(r[j0] * (1 - s) + r[j0 + 1] * s for r in self.rows[component])


def command_apply(args: argparse.Namespace) -> int:
    report = json.loads(args.model.read_text())
    if report.get("format") != FORMAT:
        print(f"{args.model} is not a {FORMAT} model", file=sys.stderr)
        return 2
    if args.output.exists():
        print(f"Refusing to overwrite {args.output}", file=sys.stderr)
        return 2
    if args.output.suffix.lower() not in IMAGE_FORMATS:
        print(f"{args.output}: use a .png, .jpg, .tif or .ppm name", file=sys.stderr)
        return 2
    model = Model(report["x_coefficients"], report["y_coefficients"])
    width, height = report["output_frame"]
    channels = None
    if not args.no_channel_registration:
        channels = DEFAULT_CHANNELS
        if args.channels:
            channels = json.loads(args.channels.read_text())
            if channels.get("format") != CHANNELS_FORMAT:
                print(f"{args.channels} is not a {CHANNELS_FORMAT} file", file=sys.stderr)
                return 2
    with Image.open(args.input) as image:
        if image.mode != "RGB" or image.size != (DEVICE_WIDTH, DEVICE_HEIGHT):
            print(f"{args.input} is not a {DEVICE_WIDTH}x{DEVICE_HEIGHT} RGB baseline PPM", file=sys.stderr)
            return 2
        source = np.asarray(image)
    output = np.zeros((height, width, 3), dtype=np.uint8)
    maps = SamplingMaps(model, channels, width, height)
    chunk = 256
    for top in range(0, height, chunk):
        rows = slice(top, min(top + chunk, height))
        for channel in range(3):
            u, v = maps.block(channel, rows.start, rows.stop)
            output[rows, :, channel] = ndimage.map_coordinates(
                source[:, :, channel], [v, u], order=args.order, mode="constant", cval=0.0)
        if not args.no_colour:
            output[rows] = to_srgb(output[rows], DEFAULT_COLOUR)
    if not args.no_colour:
        output = sharpen(output, args.sharpen)
    save_image(args.output, output)
    print(f"Wrote {args.output}: {width}x{height} geometrically corrected"
          f"{', colour-registered' if channels else ''}"
          f"{', device values' if args.no_colour else ', sRGB'}")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True)

    fit = commands.add_parser("fit", help="fit a model from a Linux/Windows pair")
    fit.add_argument("--linux", type=pathlib.Path, required=True, help="5572x4429 baseline PPM")
    fit.add_argument("--windows", type=pathlib.Path, required=True,
                     help="image extracted from the Windows PDF with pdfimages, unresampled")
    fit.add_argument("--model", type=pathlib.Path, required=True, help="new JSON model path")
    fit.add_argument("--seed", type=pathlib.Path, help="previous model to start from (default: built-in)")
    fit.add_argument("--rotate", choices=["auto", "0", "90", "180", "270"], default="auto",
                     help="counter-clockwise rotation undoing ScanSnap auto-rotation (default: auto)")
    fit.add_argument("--step", type=int, default=150, help="patch grid spacing in device pixels")
    fit.add_argument("--half", type=int, default=128, help="half patch size in device pixels")
    fit.add_argument("--minimum-confidence", type=float, default=3.0)
    fit.set_defaults(handler=command_fit)

    channels = commands.add_parser("channels", help="measure colour-component registration")
    channels.add_argument("--input", type=pathlib.Path, nargs="+", required=True,
                          help="one or more textured 5572x4429 baseline PPMs")
    channels.add_argument("--output", type=pathlib.Path, required=True, help="new JSON path")
    channels.set_defaults(handler=command_channels)

    apply = commands.add_parser("apply", help="write a corrected PPM using a model")
    apply.add_argument("--input", type=pathlib.Path, required=True, help="5572x4429 baseline PPM")
    apply.add_argument("--model", type=pathlib.Path, required=True)
    apply.add_argument("--output", type=pathlib.Path, required=True,
                       help="new .ppm, .png, .jpg or .tif path (300 dpi)")
    apply.add_argument("--order", type=int, choices=[1, 3], default=1, help="interpolation order")
    apply.add_argument("--channels", type=pathlib.Path,
                       help="colour registration from the channels command (default: built-in)")
    apply.add_argument("--no-channel-registration", action="store_true",
                       help="sample all components at the same position")
    apply.add_argument("--no-colour", action="store_true",
                       help="keep raw device values instead of converting to sRGB (no sharpening)")
    apply.add_argument("--sharpen", type=float, default=DEFAULT_SHARPEN,
                       help=f"detail boost, 0 off, 1 ScanSnap-like (default {DEFAULT_SHARPEN})")
    apply.set_defaults(handler=command_apply)

    args = parser.parse_args()
    try:
        return args.handler(args)
    except FileExistsError as error:
        print(error, file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
