#!/usr/bin/env python3
"""Offline checks for tools/sv600-geometry.py (no scanner, no captures)."""

import importlib.util
import pathlib
import sys

import numpy as np

ROOT = pathlib.Path(__file__).resolve().parent.parent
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


if __name__ == "__main__":
    for name, test in sorted(globals().items()):
        if name.startswith("test_"):
            test()
            print(f"ok {name}")
    sys.exit(0)
