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
"""Offline checks for tools/sv600-crop.py (synthetic images only)."""

import importlib.util
import pathlib
import sys

import numpy as np

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))  # for sv600_image
spec = importlib.util.spec_from_file_location("sv600_crop", ROOT / "tools" / "sv600-crop.py")
crop = importlib.util.module_from_spec(spec)
spec.loader.exec_module(crop)


def synthetic_sheet(width_mm: float, height_mm: float, degrees: float) -> np.ndarray:
    """A bright textured sheet rotated on a near-black mat, 300 dpi."""
    h, w = 4000, 3400
    y, x = np.mgrid[0:h, 0:w].astype(np.float64)
    angle = np.radians(degrees)
    cx, cy = w / 2 + 37, h / 2 - 21
    along = (x - cx) * np.cos(angle) + (y - cy) * np.sin(angle)
    across = -(x - cx) * np.sin(angle) + (y - cy) * np.cos(angle)
    inside = (np.abs(along) <= width_mm * crop.PX_PER_MM / 2) & (np.abs(across) <= height_mm * crop.PX_PER_MM / 2)
    rng = np.random.default_rng(7)
    image = np.where(inside, 200, 3) + rng.normal(0, 2, (h, w))
    return np.repeat(np.clip(image, 0, 255).astype(np.uint8)[:, :, None], 3, axis=2)


def test_rectangle_recovers_skew_and_size() -> None:
    image = synthetic_sheet(208, 300, 2.0)
    regions = crop.find_regions(image, multi=False, minimum_area_cm2=20)
    assert len(regions) == 1
    _, width, height, angle = crop.min_area_rectangle(regions[0])
    assert abs(np.degrees(angle) - 2.0) < 0.3, np.degrees(angle)
    assert abs(width / crop.PX_PER_MM - 208) < 3 and abs(height / crop.PX_PER_MM - 300) < 3, (width, height)


def test_snap_to_a4_only_when_close() -> None:
    w, h, name = crop.snap(208 * crop.PX_PER_MM, 300 * crop.PX_PER_MM, 0.02)
    assert name == "A4" and abs(w / crop.PX_PER_MM - 210) < 1e-6 and abs(h / crop.PX_PER_MM - 297) < 1e-6
    assert crop.snap(297 * crop.PX_PER_MM, 211 * crop.PX_PER_MM, 0.02)[2] == "A4"
    assert crop.snap(230 * crop.PX_PER_MM, 300 * crop.PX_PER_MM, 0.02)[2] is None


def test_faint_mat_patch_is_ignored() -> None:
    image = synthetic_sheet(150, 100, 0.0)
    image[100:700, 100:1500] = 18  # faint, featureless patch above the threshold
    assert len(crop.find_regions(image, multi=True, minimum_area_cm2=20)) == 1


def test_mat_stripes_next_to_sheet_are_trimmed() -> None:
    image = synthetic_sheet(150, 200, 0.0)
    sheet_left = int(image.shape[1] / 2 + 37 - 75 * crop.PX_PER_MM)
    # Fabric-like vertical stripes, just above the threshold, touching the sheet.
    top = int(image.shape[0] / 2 - 21 - 15 * crop.PX_PER_MM)
    for x in range(sheet_left - 300, sheet_left, 12):
        image[top:top + int(30 * crop.PX_PER_MM), x:x + 8] = 30
    regions = crop.find_regions(image, multi=False, minimum_area_cm2=20)
    centre, width, height, angle = crop.min_area_rectangle(regions[0])
    centre, width, height = crop.tighten(image, centre, width, height, angle, crop.mat_threshold(image))
    assert abs(width / crop.PX_PER_MM - 150) < 3, width / crop.PX_PER_MM


if __name__ == "__main__":
    for name, test in sorted(globals().items()):
        if name.startswith("test_"):
            test()
            print(f"ok {name}")
    sys.exit(0)
