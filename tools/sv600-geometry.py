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

``apply`` writes a new corrected PPM from a baseline PPM and a model.  It does
no colour or illumination correction and keeps device component order.
"""

from __future__ import annotations

import argparse
import json
import pathlib
import sys

try:
    import numpy as np
    from PIL import Image
    from scipy import ndimage
except ImportError as error:
    print("sv600 geometry requires numpy, Pillow, and scipy", file=sys.stderr)
    raise SystemExit(2) from error

Image.MAX_IMAGE_PIXELS = None

FORMAT = "sv600-geometry/1"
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


def robust_fit(matches: np.ndarray, rounds: int = 4, cutoff: float = 3.0) -> tuple[Model, np.ndarray]:
    keep = np.ones(len(matches), dtype=bool)
    for _ in range(rounds):
        model = Model.fit(*matches[keep, :4].T)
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
        if len(matches) < 8 * (X_DEGREE + 1):
            print(f"Only {len(matches)} fine matches; need more texture", file=sys.stderr)
            return 1
        model, keep = robust_fit(matches)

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
    args.model.write_text(json.dumps(report, indent=1) + "\n")
    fit = report["fit"]
    print(f"Model written to {args.model}: {fit['inliers']}/{fit['matches']} inliers, "
          f"RMS {fit['rms_x_px']:.2f}/{fit['rms_y_px']:.2f} px, rows "
          f"{fit['covered_rows'][0]:.0f}-{fit['covered_rows'][1]:.0f}")
    return 0


def command_apply(args: argparse.Namespace) -> int:
    report = json.loads(args.model.read_text())
    if report.get("format") != FORMAT:
        print(f"{args.model} is not a {FORMAT} model", file=sys.stderr)
        return 2
    if args.output.exists():
        print(f"Refusing to overwrite {args.output}", file=sys.stderr)
        return 2
    model = Model(report["x_coefficients"], report["y_coefficients"])
    width, height = report["output_frame"]
    with Image.open(args.input) as image:
        if image.mode != "RGB" or image.size != (DEVICE_WIDTH, DEVICE_HEIGHT):
            print(f"{args.input} is not a {DEVICE_WIDTH}x{DEVICE_HEIGHT} RGB baseline PPM", file=sys.stderr)
            return 2
        source = np.asarray(image)
    output = np.zeros((height, width, 3), dtype=np.uint8)
    chunk = 256
    xs = np.arange(width, dtype=np.float64)
    for top in range(0, height, chunk):
        ys = np.arange(top, min(top + chunk, height), dtype=np.float64)
        grid_x, grid_y = np.meshgrid(xs, ys)
        u, v = model.inverse(grid_x, grid_y)
        for channel in range(3):
            output[top:top + len(ys), :, channel] = ndimage.map_coordinates(
                source[:, :, channel], [v, u], order=args.order, mode="constant", cval=0.0)
    with open(args.output, "xb") as handle:
        handle.write(f"P6\n{width} {height}\n255\n".encode("ascii"))
        handle.write(output.tobytes())
    args.output.chmod(0o600)
    print(f"Wrote {args.output}: {width}x{height} geometrically corrected, device component order")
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

    apply = commands.add_parser("apply", help="write a corrected PPM using a model")
    apply.add_argument("--input", type=pathlib.Path, required=True, help="5572x4429 baseline PPM")
    apply.add_argument("--model", type=pathlib.Path, required=True)
    apply.add_argument("--output", type=pathlib.Path, required=True, help="new PPM path")
    apply.add_argument("--order", type=int, choices=[1, 3], default=1, help="interpolation order")
    apply.set_defaults(handler=command_apply)

    args = parser.parse_args()
    return args.handler(args)


if __name__ == "__main__":
    raise SystemExit(main())
