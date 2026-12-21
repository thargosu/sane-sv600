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
"""Find documents on the SV600 black mat, straighten and crop them.

Works on a geometry-corrected 300-dpi image (PNG, JPEG, TIFF or PPM).  The
mat thresholds are tuned for raw device values (sv600-geometry.py apply
--no-colour); pass --to-srgb to convert each crop to sRGB afterwards.

1. Separate documents from the near-black mat by brightness, at 75 dpi.
2. Close gaps, fill holes, and keep the largest region (or every region
   larger than --minimum-area-cm2 with --multi).
3. Fit the minimum-area rotated rectangle to each region's convex hull and
   resample it upright at full resolution (deskew and crop in one step).
4. Optionally snap the crop to a standard paper size when the measured size is
   within --snap-tolerance of it, and turn the page upright with Tesseract's
   orientation detection when it is installed and confident.

Raised objects such as a closed book's cover appear a few per cent larger than
true size, so they rarely snap; flat sheets do.
"""

from __future__ import annotations

import argparse
import pathlib
import shutil
import subprocess
import sys
import tempfile

try:
    import numpy as np
    from PIL import Image
    from scipy import ndimage
    from scipy.spatial import ConvexHull
except ImportError as error:
    print("sv600-crop requires numpy, Pillow, and scipy", file=sys.stderr)
    raise SystemExit(2) from error

from sv600_image import DEFAULT_SHARPEN, IMAGE_FORMATS, finish, save_image

Image.MAX_IMAGE_PIXELS = None

PX_PER_MM = 300 / 25.4
REDUCE = 4  # detection runs at 75 dpi

# Detection thresholds, in raw device values (0-255) of the darkest
# component-maximum, relative to the mat level (its 1st percentile).
MAT_MARGIN = 12          # document pixels are at least this much above the mat
BRIGHT_MARGIN = 40       # "clearly bright" pixels, for rejecting mat patches
MINIMUM_BRIGHT = 0.15    # fraction of clearly bright pixels a document needs
CLOSE_MM, OPEN_MM = 3, 2  # bridge gaps, then drop specks
EDGE_FRACTION = 0.2      # tighten(): see its docstring
PAPER_MM = {
    "A3": (297, 420), "A4": (210, 297), "A5": (148, 210), "A6": (105, 148),
    "B5": (176, 250), "Letter": (215.9, 279.4), "Legal": (215.9, 355.6),
}


def mat_threshold(image: np.ndarray) -> float:
    small = ndimage.gaussian_filter(image[::REDUCE, ::REDUCE].max(axis=-1).astype(np.float32), 1.0)
    return float(np.percentile(small, 1)) + MAT_MARGIN


def find_regions(image: np.ndarray, multi: bool, minimum_area_cm2: float,
                 threshold: float | None = None) -> list[np.ndarray]:
    """Return boolean masks (at 1/REDUCE scale) of document regions."""
    small = image[::REDUCE, ::REDUCE].max(axis=-1).astype(np.float32)
    small = ndimage.gaussian_filter(small, 1.0)
    mat = float(np.percentile(small, 1))
    mask = small > (threshold if threshold is not None else mat_threshold(image))
    px_per_mm = PX_PER_MM / REDUCE

    def disk(mm: float) -> np.ndarray:
        return ndimage.iterate_structure(ndimage.generate_binary_structure(2, 1),
                                         max(1, round(mm * px_per_mm)))

    mask = ndimage.binary_closing(mask, disk(CLOSE_MM), border_value=0)
    mask = ndimage.binary_fill_holes(mask)
    mask = ndimage.binary_opening(mask, disk(OPEN_MM))
    labels, count = ndimage.label(mask)
    if count == 0:
        return []
    areas = ndimage.sum(mask, labels, range(1, count + 1)) / px_per_mm ** 2 / 100  # cm2
    # Faint mat patches pass the threshold but have almost no bright pixels;
    # even dark covers have lettering, highlights or a light edge.
    bright = ndimage.mean(small > mat + BRIGHT_MARGIN, labels, range(1, count + 1))
    order = np.argsort(areas)[::-1]
    keep = [i for i in order if areas[i] >= minimum_area_cm2 and bright[i] >= MINIMUM_BRIGHT]
    if not multi:
        keep = keep[:1]
    return [labels == i + 1 for i in keep]


def min_area_rectangle(mask: np.ndarray) -> tuple[np.ndarray, float, float, float]:
    """(centre xy, width, height, angle radians) in full-resolution pixels.

    The angle is the smallest rotation (|angle| <= 45 degrees) taking the
    rectangle's sides to the image axes."""
    ys, xs = np.nonzero(mask)
    points = (np.stack([xs, ys], axis=1).astype(np.float64) + 0.5) * REDUCE
    hull = points[ConvexHull(points).vertices]
    best = None
    edges = np.diff(np.vstack([hull, hull[:1]]), axis=0)
    for angle in np.unique(np.mod(np.arctan2(edges[:, 1], edges[:, 0]), np.pi / 2)):
        c, s = np.cos(angle), np.sin(angle)
        rotated = hull @ np.array([[c, -s], [s, c]])
        low, high = rotated.min(axis=0), rotated.max(axis=0)
        area = float(np.prod(high - low))
        if best is None or area < best[0]:
            centre = ((low + high) / 2) @ np.array([[c, s], [-s, c]])
            best = (area, centre, *(high - low), angle)
    _, centre, width, height, angle = best
    if angle > np.pi / 4:
        angle -= np.pi / 2
        width, height = height, width
    return centre, float(width), float(height), float(angle)


def tighten(image: np.ndarray, centre: np.ndarray, width: float, height: float, angle: float,
            threshold: float, minimum_fraction: float = EDGE_FRACTION) -> tuple[np.ndarray, float, float]:
    """Trim edge rows and columns of the rotated rectangle that are mostly mat.

    Closing the mask can join brighter mat texture (fabric stripes, dust) to a
    document; such strips have few pixels above the mat threshold, while a
    document's edge rows, even on dark covers, are mostly above it (measured:
    mat columns at most 0.09, partial objects 0.3 or more, cut-off 0.2)."""
    small = image[::REDUCE, ::REDUCE]
    page = extract(small, centre / REDUCE, width / REDUCE, height / REDUCE, angle)
    bright = ndimage.gaussian_filter(page.max(axis=-1).astype(np.float32), 1.0) > threshold
    def span(fraction: np.ndarray) -> tuple[int, int]:
        inside = np.nonzero(fraction >= minimum_fraction)[0]
        return (int(inside[0]), int(inside[-1]) + 1) if len(inside) else (0, len(fraction))
    left, right = span(bright.mean(axis=0))
    top, bottom = span(bright.mean(axis=1))
    w, h = page.shape[1], page.shape[0]
    # Shift of the new centre in the rotated frame, back to image coordinates.
    du = ((left + right) - w) / 2 * REDUCE
    dv = ((top + bottom) - h) / 2 * REDUCE
    c, s = np.cos(angle), np.sin(angle)
    new_centre = centre + np.array([c * du - s * dv, s * du + c * dv])
    return new_centre, (right - left) * REDUCE, (bottom - top) * REDUCE


def snap(width_px: float, height_px: float, tolerance: float) -> tuple[float, float, str | None]:
    w, h = width_px / PX_PER_MM, height_px / PX_PER_MM
    for name, (a, b) in PAPER_MM.items():
        for sw, sh in ((a, b), (b, a)):
            if abs(w - sw) <= tolerance * sw and abs(h - sh) <= tolerance * sh:
                return sw * PX_PER_MM, sh * PX_PER_MM, name
    return width_px, height_px, None


def extract(image: np.ndarray, centre: np.ndarray, width: float, height: float, angle: float) -> np.ndarray:
    w, h = int(round(width)), int(round(height))
    c, s = np.cos(angle), np.sin(angle)
    out = np.empty((h, w, image.shape[2]), dtype=np.uint8)
    for top in range(0, h, 512):
        jj, ii = np.meshgrid(np.arange(w) - (w - 1) / 2, np.arange(top, min(top + 512, h)) - (h - 1) / 2)
        x = centre[0] - 0.5 + c * jj - s * ii
        y = centre[1] - 0.5 + s * jj + c * ii
        for channel in range(image.shape[2]):
            out[top:top + len(jj), :, channel] = ndimage.map_coordinates(
                image[:, :, channel], [y, x], order=1, mode="constant", cval=0.0)
    return out


def upright_rotation(page: np.ndarray, minimum_confidence: float) -> int:
    """Clockwise degrees Tesseract suggests, or 0 when unsure or unavailable."""
    if shutil.which("tesseract") is None:
        return 0
    with tempfile.TemporaryDirectory() as work:
        path = pathlib.Path(work) / "page.png"
        Image.fromarray(page).convert("L").reduce(2).save(path, dpi=(150, 150))
        result = subprocess.run(["tesseract", str(path), "-", "--psm", "0"],
                                capture_output=True, text=True, check=False)
    rotate, confidence = 0, 0.0
    for line in result.stdout.splitlines():
        key, _, value = line.partition(":")
        if key.strip() == "Rotate":
            rotate = int(value)
        elif key.strip() == "Orientation confidence":
            confidence = float(value)
    return rotate if confidence >= minimum_confidence else 0


# Distinct from a crash (1) and a refused overwrite (2), so callers can fall
# back to the whole bed only when the mat really is empty.
EXIT_NO_DOCUMENT = 3


def output_paths(output: pathlib.Path, count: int) -> list[pathlib.Path]:
    if count == 1:
        return [output]
    return [output.with_name(f"{output.stem}-{n:02d}{output.suffix}") for n in range(1, count + 1)]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--input", type=pathlib.Path, required=True, help="corrected 300-dpi image")
    parser.add_argument("--output", type=pathlib.Path, required=True,
                        help="new image path; with several documents, -01, -02 ... are appended")
    parser.add_argument("--multi", action="store_true", help="crop every document, not only the largest")
    parser.add_argument("--minimum-area-cm2", type=float, default=20.0)
    parser.add_argument("--margin-mm", type=float, default=0.0, help="grow (or, negative, shrink) the crop")
    parser.add_argument("--snap-tolerance", type=float, default=0.02,
                        help="relative size difference to snap to A3/A4/A5/A6/B5/Letter/Legal (0 disables)")
    parser.add_argument("--threshold", type=float, help="mat/document brightness threshold (default: auto)")
    parser.add_argument("--to-srgb", action="store_true",
                        help="input holds device values; convert each crop to sRGB and sharpen it")
    parser.add_argument("--sharpen", type=float, help="with --to-srgb: detail boost (default as apply)")
    parser.add_argument("--no-orient", action="store_true", help="skip Tesseract upright detection")
    parser.add_argument("--orient-confidence", type=float, default=2.0)
    args = parser.parse_args()

    amount = DEFAULT_SHARPEN if args.sharpen is None else args.sharpen
    for path in output_paths(args.output, 2 if args.multi else 1):
        if path.suffix.lower() not in IMAGE_FORMATS:
            print(f"{path}: use a .png, .jpg, .tif or .ppm name", file=sys.stderr)
            return 2
    with Image.open(args.input) as source:
        image = np.asarray(source.convert("RGB"))
    regions = find_regions(image, args.multi, args.minimum_area_cm2, args.threshold)
    if not regions:
        print("No document found on the mat", file=sys.stderr)
        return EXIT_NO_DOCUMENT
    paths = output_paths(args.output, len(regions))
    for path in paths:
        if path.exists():
            print(f"Refusing to overwrite {path}", file=sys.stderr)
            return 2

    threshold = args.threshold if args.threshold is not None else mat_threshold(image)
    for region, path in zip(regions, paths, strict=True):
        centre, width, height, angle = min_area_rectangle(region)
        centre, width, height = tighten(image, centre, width, height, angle, threshold)
        margin = 2 * args.margin_mm * PX_PER_MM
        # A negative margin may shrink the crop, but not below 1 mm.
        width, height = max(width + margin, PX_PER_MM), max(height + margin, PX_PER_MM)
        width, height, paper = snap(width, height, args.snap_tolerance)
        page = extract(image, centre, width, height, angle)
        if args.to_srgb:
            page = finish(page, amount)
        turn = 0 if args.no_orient else upright_rotation(page, args.orient_confidence)
        if turn:
            page = np.rot90(page, k=-turn // 90)
            if turn in (90, 270):
                width, height = height, width
        try:
            save_image(path, np.ascontiguousarray(page))
        except FileExistsError as error:
            print(error, file=sys.stderr)
            return 2
        print(f"Wrote {path}: {width / PX_PER_MM:.0f} x {height / PX_PER_MM:.0f} mm"
              f"{f' ({paper})' if paper else ''}, deskewed {np.degrees(angle):+.2f} deg"
              f"{f', turned {turn} deg' if turn else ''}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
