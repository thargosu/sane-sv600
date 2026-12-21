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
"""Offline checks for tools/sv600-geometry.py (no scanner, no captures)."""

import importlib.util
import pathlib
import sys

import numpy as np

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))  # for sv600_image
import sv600_image  # noqa: E402

spec = importlib.util.spec_from_file_location("sv600_geometry", ROOT / "tools" / "sv600-geometry.py")
geometry = importlib.util.module_from_spec(spec)
spec.loader.exec_module(geometry)


def test_inverse_round_trip() -> None:
    model = geometry.Model(**geometry.SEED_MODEL)
    v, u = np.mgrid[0:geometry.DEVICE_HEIGHT:97, 0:geometry.DEVICE_WIDTH:89].astype(np.float64)
    x, y = model.forward(u, v)
    u2, v2 = model.inverse(x, y)
    error = float(np.max(np.hypot(u2 - u, v2 - v)))
    assert error < 1e-3, f"inverse error {error} px"


def test_fit_recovers_coefficients() -> None:
    model = geometry.Model(**geometry.SEED_MODEL)
    rng = np.random.default_rng(600)
    u = rng.uniform(0, geometry.DEVICE_WIDTH, 400)
    v = rng.uniform(0, geometry.DEVICE_HEIGHT, 400)
    x, y = model.forward(u, v)
    fitted = geometry.Model.fit(u, v, x + rng.normal(0, 0.2, 400), y + rng.normal(0, 0.2, 400))
    fx, fy = fitted.forward(u, v)
    error = float(np.max(np.hypot(fx - x, fy - y)))
    assert error < 0.5, f"refit error {error} px"


def test_phase_shift_near_zero_is_confident() -> None:
    rng = np.random.default_rng(1)
    image = rng.normal(0, 30, (256, 256)).astype(np.float32)
    dx, dy, confidence = geometry.phase_shift(image, image)
    assert abs(dx) < 0.1 and abs(dy) < 0.1
    assert confidence > 5.0, f"zero-shift confidence {confidence}"


def test_phase_shift_sign() -> None:
    rng = np.random.default_rng(2)
    base = rng.normal(0, 30, (300, 300)).astype(np.float32)
    target = base[20:276, 20:276]
    source = base[17:273, 25:281]  # target(p) == source(p - d) with d = (dx 5, dy -3)
    dx, dy, _ = geometry.phase_shift(target, source)
    assert abs(dx - 5) < 0.2 and abs(dy + 3) < 0.2, (dx, dy)


def test_measure_channels_sign() -> None:
    # Component 0 lies at p + d and component 2 at p - d of component 1, so
    # apply must sample component 0 at p + d: measure must return +d.
    rng = np.random.default_rng(3)
    base = rng.normal(0, 30, (460, 460)).astype(np.float32)
    middle = base[30:430, 30:430]
    first = base[30 - 4:430 - 4, 30 - 1:430 - 1]   # c0(p) == c1(p - d), d = (dx 1, dy 4)
    last = base[30 + 4:430 + 4, 30 + 1:430 + 1]
    found = geometry.measure_channels(np.stack([first, middle, last], axis=-1))
    assert len(found) > 0
    assert np.allclose(np.median(found[:, 2:], axis=0), [1, 4], atol=0.2), found[:, 2:]


def test_default_channels_grow_away_from_foot() -> None:
    u = np.full(2, geometry.DEVICE_WIDTH / 2)
    _, dy = geometry.channel_offset(geometry.DEFAULT_CHANNELS, u, np.array([300.0, 4100.0]))
    assert 0 < dy[0] < 2 and 10 < dy[1] < 16, dy


def test_colour_keeps_black_and_clips_paper_white() -> None:
    device = np.array([[[0, 0, 0], [226, 225, 228], [128, 128, 128]]], dtype=np.uint8)
    srgb = sv600_image.to_srgb(device, sv600_image.DEFAULT_COLOUR)
    assert srgb[0, 0].max() == 0
    assert srgb[0, 1].min() >= 250, srgb[0, 1]  # ScanSnap maps paper white to white
    assert 150 < int(srgb[0, 2].mean()) < 230, srgb[0, 2]  # mid-grey is lifted


def test_sharpen_keeps_flat_areas_and_steepens_edges() -> None:
    image = np.full((40, 40, 3), 120, dtype=np.uint8)
    image[:, 20:] = 200
    soft = np.asarray(geometry.ndimage.gaussian_filter(image.astype(np.float32), (0, 1.5, 0)) + 0.5, dtype=np.uint8)
    sharp = sv600_image.sharpen(soft, 1.0)
    assert np.array_equal(sharp[:, :5], soft[:, :5]) and np.array_equal(sharp[:, -5:], soft[:, -5:])
    assert np.abs(np.diff(sharp[20, :, 1].astype(int))).max() > np.abs(np.diff(soft[20, :, 1].astype(int))).max()
    assert np.array_equal(sv600_image.sharpen(soft, 0), soft)


def test_sampling_maps_match_exact_inverse() -> None:
    model = geometry.Model(**geometry.SEED_MODEL)
    width, height = 1200, 900
    maps = geometry.SamplingMaps(model, geometry.DEFAULT_CHANNELS, width, height)
    for component, sign in ((0, 1.0), (1, 0.0), (2, -1.0)):
        u_map, v_map = maps.block(component, 300, 556)
        y, x = np.mgrid[300:556, 0:width].astype(np.float64)
        u, v = model.inverse(x, y)
        dx, dy = geometry.channel_offset(geometry.DEFAULT_CHANNELS, u, v)
        error = np.hypot(u_map - (u + sign * dx), v_map - (v + sign * dy)).max()
        assert error < 0.02, (component, error)


if __name__ == "__main__":
    for name, test in sorted(globals().items()):
        if name.startswith("test_"):
            test()
            print(f"ok {name}")
    sys.exit(0)
