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

"""Shared image helpers for the SV600 tools: device values to sRGB,
sharpening, and writing new image files safely.

Imported by sv600-geometry.py and sv600-crop.py from this directory.
"""

from __future__ import annotations

import os
import pathlib
import tempfile

import numpy as np
from PIL import Image
from scipy import ndimage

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
