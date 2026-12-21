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
"""Estimate a global SV600 Linux-to-Windows registration without exporting pixels.

The Windows ScanSnap PDF image is treated as a *style/geometry reference*, not
physical ground truth.  This first-stage estimator finds only independent X/Y
scale and translation.  It deliberately writes a JSON report, never a warped
or corrected image, so local optical correction remains separately reviewable.
"""

from __future__ import annotations

import argparse
import json
import math
import pathlib
import sys

try:
    import numpy as np
    from PIL import Image
    from scipy import ndimage
except ImportError as error:
    print("sv600 pair registration requires numpy, Pillow, and scipy", file=sys.stderr)
    raise SystemExit(2) from error


def load_edges(path: pathlib.Path, maximum_dimension: int) -> tuple[np.ndarray, tuple[int, int], tuple[int, int]]:
    """Return normalized grayscale edge energy and (width, height) dimensions."""
    with Image.open(path) as image:
        source = image.convert("L")
        original = source.size
        factor = min(1.0, maximum_dimension / max(source.size))
        reduced = (
            max(1, round(source.width * factor)),
            max(1, round(source.height * factor)),
        )
        if reduced != source.size:
            source = source.resize(reduced, Image.Resampling.BILINEAR)
        values = np.asarray(source, dtype=np.float32) / 255.0

    blurred = ndimage.gaussian_filter(values, sigma=0.8)
    horizontal = ndimage.sobel(blurred, axis=1)
    vertical = ndimage.sobel(blurred, axis=0)
    edges = np.hypot(horizontal, vertical)
    ceiling = float(np.percentile(edges, 99.5))
    if ceiling <= 0.0:
        raise ValueError(f"{path} has no usable image gradients")
    edges = np.clip(edges / ceiling, 0.0, 1.0)

    # Suppress image-file boundaries, which otherwise dominate phase matching.
    margin_y = max(2, round(edges.shape[0] * 0.01))
    margin_x = max(2, round(edges.shape[1] * 0.01))
    edges[:margin_y] = 0.0
    edges[-margin_y:] = 0.0
    edges[:, :margin_x] = 0.0
    edges[:, -margin_x:] = 0.0
    return edges, original, reduced


def embed_center(source: np.ndarray, target_shape: tuple[int, int]) -> tuple[np.ndarray, tuple[int, int]]:
    """Centre source in a zero target canvas, retaining its placement offset."""
    target_height, target_width = target_shape
    source_height, source_width = source.shape
    canvas = np.zeros(target_shape, dtype=np.float32)
    target_y = (target_height - source_height) // 2
    target_x = (target_width - source_width) // 2
    source_y = 0
    source_x = 0
    if target_y < 0:
        source_y = -target_y
        target_y = 0
    if target_x < 0:
        source_x = -target_x
        target_x = 0
    copied_height = min(target_height - target_y, source_height - source_y)
    copied_width = min(target_width - target_x, source_width - source_x)
    canvas[target_y:target_y + copied_height, target_x:target_x + copied_width] = source[
        source_y:source_y + copied_height, source_x:source_x + copied_width
    ]
    return canvas, (target_x - source_x, target_y - source_y)


def phase_shift(target: np.ndarray, source: np.ndarray) -> tuple[float, float, float, float]:
    """Return target-relative (x, y) shift and a peak/second-peak confidence."""
    spectrum = np.fft.fft2(target) * np.conj(np.fft.fft2(source))
    magnitude = np.abs(spectrum)
    correlation = np.fft.ifft2(spectrum / np.maximum(magnitude, 1e-12)).real
    peak_y, peak_x = np.unravel_index(np.argmax(correlation), correlation.shape)
    peak = float(correlation[peak_y, peak_x])

    def peak_offset(before: float, center: float, after: float) -> float:
        denominator = before - 2.0 * center + after
        if abs(denominator) < 1e-12:
            return 0.0
        return float(np.clip(0.5 * (before - after) / denominator, -0.5, 0.5))

    sub_y = peak_offset(
        float(correlation[(peak_y - 1) % correlation.shape[0], peak_x]), peak,
        float(correlation[(peak_y + 1) % correlation.shape[0], peak_x]),
    )
    sub_x = peak_offset(
        float(correlation[peak_y, (peak_x - 1) % correlation.shape[1]]), peak,
        float(correlation[peak_y, (peak_x + 1) % correlation.shape[1]]),
    )
    shift_y = peak_y + sub_y
    shift_x = peak_x + sub_x
    if shift_y > correlation.shape[0] / 2.0:
        shift_y -= correlation.shape[0]
    if shift_x > correlation.shape[1] / 2.0:
        shift_x -= correlation.shape[1]

    exclusion = 8
    masked = correlation.copy()
    original_y = peak_y % correlation.shape[0]
    original_x = peak_x % correlation.shape[1]
    for y in range(original_y - exclusion, original_y + exclusion + 1):
        for x in range(original_x - exclusion, original_x + exclusion + 1):
            masked[y % correlation.shape[0], x % correlation.shape[1]] = -math.inf
    second = float(np.max(masked))
    return shift_x, shift_y, peak, second


def score_scale(target: np.ndarray, source: np.ndarray, sx: float, sy: float) -> dict[str, float]:
    resized = ndimage.zoom(source, (sy, sx), order=1, mode="nearest", prefilter=False)
    embedded, origin = embed_center(resized, target.shape)
    dx, dy, peak, second = phase_shift(target, embedded)
    return {
        "sx": sx,
        "sy": sy,
        "tx": origin[0] + dx,
        "ty": origin[1] + dy,
        "peak": peak,
        "second_peak": second,
        "confidence": peak / max(second, 1e-12),
    }


def search(target: np.ndarray, source: np.ndarray) -> dict[str, float]:
    nominal_x = target.shape[1] / source.shape[1]
    nominal_y = target.shape[0] / source.shape[0]
    candidates: list[dict[str, float]] = []
    for sx in np.linspace(nominal_x * 0.92, nominal_x * 1.08, 15):
        for sy in np.linspace(nominal_y * 0.92, nominal_y * 1.08, 15):
            candidates.append(score_scale(target, source, float(sx), float(sy)))
    best = max(candidates, key=lambda item: item["peak"])

    refined: list[dict[str, float]] = []
    for sx in np.linspace(best["sx"] * 0.985, best["sx"] * 1.015, 9):
        for sy in np.linspace(best["sy"] * 0.985, best["sy"] * 1.015, 9):
            refined.append(score_scale(target, source, float(sx), float(sy)))
    return max(refined, key=lambda item: item["peak"])


def local_matches(
    target: np.ndarray, source: np.ndarray, affine: dict[str, float], grid_x: int, grid_y: int
) -> list[dict[str, float | bool]]:
    """Measure target-relative residuals after the global affine initialization."""
    registered = ndimage.affine_transform(
        source,
        matrix=((1.0 / affine["sy"], 0.0), (0.0, 1.0 / affine["sx"])),
        offset=(-affine["ty"] / affine["sy"], -affine["tx"] / affine["sx"]),
        output_shape=target.shape,
        order=1,
        mode="constant",
        cval=0.0,
        prefilter=False,
    )
    height, width = target.shape
    half_width = max(24, width // (grid_x + 1) // 2)
    half_height = max(24, height // (grid_y + 1) // 2)
    matches: list[dict[str, float | bool]] = []
    for center_y in np.linspace(half_height + 2, height - half_height - 3, grid_y):
        for center_x in np.linspace(half_width + 2, width - half_width - 3, grid_x):
            x = int(round(center_x))
            y = int(round(center_y))
            target_patch = target[y - half_height:y + half_height, x - half_width:x + half_width]
            source_patch = registered[y - half_height:y + half_height, x - half_width:x + half_width]
            dx, dy, peak, second = phase_shift(target_patch, source_patch)
            confidence = peak / max(second, 1e-12)
            accepted = bool(
                confidence >= 1.5
                and abs(dx) <= half_width // 2
                and abs(dy) <= half_height // 2
            )
            matches.append({
                "target_x": x,
                "target_y": y,
                "residual_x": dx,
                "residual_y": dy,
                "confidence_ratio": confidence,
                "accepted": accepted,
            })
    return matches


def summarize_matches(matches: list[dict[str, float | bool]]) -> dict[str, float | int]:
    accepted = [item for item in matches if item["accepted"]]
    if not accepted:
        return {"attempted": len(matches), "accepted": 0}
    x_values = np.asarray([float(item["residual_x"]) for item in accepted])
    y_values = np.asarray([float(item["residual_y"]) for item in accepted])
    confidence = np.asarray([float(item["confidence_ratio"]) for item in accepted])
    return {
        "attempted": len(matches),
        "accepted": len(accepted),
        "residual_x_mean": float(x_values.mean()),
        "residual_y_mean": float(y_values.mean()),
        "residual_magnitude_max": float(np.hypot(x_values, y_values).max()),
        "confidence_ratio_median": float(np.median(confidence)),
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--linux", type=pathlib.Path, required=True,
                        help="baseline Linux PPM or other Pillow-readable image")
    parser.add_argument("--windows", type=pathlib.Path, required=True,
                        help="embedded Windows PDF image, extracted without resampling")
    parser.add_argument("--report", type=pathlib.Path, required=True,
                        help="new JSON metadata report; must not already exist")
    parser.add_argument("--maximum-dimension", type=int, default=640,
                        help="largest working image dimension (default: 640)")
    parser.add_argument("--local-grid-x", type=int, default=9,
                        help="number of horizontal local residual samples (default: 9)")
    parser.add_argument("--local-grid-y", type=int, default=7,
                        help="number of vertical local residual samples (default: 7)")
    args = parser.parse_args()
    if args.maximum_dimension < 128:
        parser.error("--maximum-dimension must be at least 128")
    if args.local_grid_x < 2 or args.local_grid_y < 2:
        parser.error("local grid dimensions must each be at least 2")
    if not args.linux.is_file() or not args.windows.is_file():
        parser.error("both input images must exist")
    if args.report.exists():
        parser.error(f"refusing to overwrite existing report: {args.report}")

    try:
        source, source_full, source_reduced = load_edges(args.linux, args.maximum_dimension)
        target, target_full, target_reduced = load_edges(args.windows, args.maximum_dimension)
        best = search(target, source)
        matches = local_matches(target, source, best, args.local_grid_x, args.local_grid_y)
    except (OSError, ValueError) as error:
        print(f"sv600 pair registration failed: {error}", file=sys.stderr)
        return 1

    source_x_factor = source_reduced[0] / source_full[0]
    source_y_factor = source_reduced[1] / source_full[1]
    target_x_factor = target_reduced[0] / target_full[0]
    target_y_factor = target_reduced[1] / target_full[1]
    for item in matches:
        item["target_x"] = float(item["target_x"]) / target_x_factor
        item["target_y"] = float(item["target_y"]) / target_y_factor
        item["residual_x"] = float(item["residual_x"]) / target_x_factor
        item["residual_y"] = float(item["residual_y"]) / target_y_factor
    summary = summarize_matches(matches)
    report = {
        "purpose": "global initialization only; no corrected pixels were written",
        "inputs": {
            "linux": str(args.linux),
            "windows": str(args.windows),
            "linux_dimensions": list(source_full),
            "windows_dimensions": list(target_full),
            "working_linux_dimensions": list(source_reduced),
            "working_windows_dimensions": list(target_reduced),
        },
        "linux_to_windows_affine": {
            "x": {
                "scale": best["sx"] * source_x_factor / target_x_factor,
                "translation_pixels": best["tx"] / target_x_factor,
            },
            "y": {
                "scale": best["sy"] * source_y_factor / target_y_factor,
                "translation_pixels": best["ty"] / target_y_factor,
            },
        },
        "phase_correlation": {
            "peak": best["peak"],
            "second_peak": best["second_peak"],
            "confidence_ratio": best["confidence"],
            "interpretation": "higher is less ambiguous; inspect held-out local matches before applying a warp",
        },
        "local_residuals": {
            "coordinate_system": "Windows-output pixels; residual is the additional "
                                 "target-relative shift after global registration",
            "summary": summary,
            "matches": matches,
        },
    }
    args.report.parent.mkdir(parents=True, exist_ok=True)
    args.report.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print("Global registration report written; no pixel data was emitted.")
    print("Linux-to-Windows scale: "
          f"x={report['linux_to_windows_affine']['x']['scale']:.7f}, "
          f"y={report['linux_to_windows_affine']['y']['scale']:.7f}")
    print("Phase-correlation confidence ratio: "
          f"{report['phase_correlation']['confidence_ratio']:.3f}")
    print("Accepted local residual samples: "
          f"{summary['accepted']}/{summary['attempted']}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
