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

"""Offline checks for scripts/sv600-scan.sh, with a fake sv600-acquire.

Usage: test_sv600_scan.py BUILD_DIR (for the real sv600-raw-to-ppm).
"""

import importlib.util
import json
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile

import numpy as np

ROOT = pathlib.Path(__file__).resolve().parent.parent
SCAN = ROOT / "scripts" / "sv600-scan.sh"
spec = importlib.util.spec_from_file_location("sv600_geometry", ROOT / "tools" / "sv600-geometry.py")
geometry = importlib.util.module_from_spec(spec)
spec.loader.exec_module(geometry)

FAKE_ACQUIRE = """#!/bin/sh
# Fake sv600-acquire: --execute [--wait-start] --output PATH
for last; do :; done
[ ! -e "$last" ] || exit 1
cp "$SV600_FAKE_RAW" "$last"
"""


def device_raw(path: pathlib.Path, sheet: bool) -> None:
    """A raw device frame (with its 8 padding rows): mat, optionally a sheet."""
    rows = geometry.DEVICE_HEIGHT + 8
    image = np.full((rows, geometry.DEVICE_WIDTH, 3), 8, dtype=np.uint8)
    if sheet:
        rng = np.random.default_rng(3)
        image[1200:3200, 1800:3300] = rng.integers(150, 250, (2000, 1500, 1), dtype=np.uint8)
    path.write_bytes(image.tobytes())


class Bench:
    def __init__(self, work: pathlib.Path, build: pathlib.Path):
        self.work = work
        fake = work / "build"
        fake.mkdir()
        (fake / "sv600-raw-to-ppm").symlink_to(build / "sv600-raw-to-ppm")
        acquire = fake / "sv600-acquire"
        acquire.write_text(FAKE_ACQUIRE)
        acquire.chmod(0o755)
        model = work / "model.json"
        model.write_text(json.dumps({"format": geometry.FORMAT, "output_frame": [5815, 4356],
                                     **geometry.SEED_MODEL}))
        self.tmp = work / "tmp"
        self.tmp.mkdir()
        self.env = dict(os.environ, SV600_BUILD=str(fake), SV600_MODEL=str(model), TMPDIR=str(self.tmp))
        self.out = work / "out"
        self.out.mkdir()
        self.sheet_raw, self.empty_raw = work / "sheet.raw", work / "empty.raw"
        device_raw(self.sheet_raw, sheet=True)
        device_raw(self.empty_raw, sheet=False)

    def scan(self, *args: str, raw: pathlib.Path | None = None) -> subprocess.CompletedProcess:
        env = dict(self.env, SV600_FAKE_RAW=str(raw or self.sheet_raw))
        return subprocess.run([str(SCAN), *args], cwd=self.out, env=env,
                              capture_output=True, text=True, check=False)

    def files(self) -> set[str]:
        return {p.name for p in self.out.iterdir()}

    def leftovers(self) -> list[pathlib.Path]:
        return list(self.tmp.iterdir())


def test_crop_writes_only_the_sheet(bench: Bench) -> None:
    result = bench.scan("-k", "page.png")
    assert result.returncode == 0, result.stderr
    assert bench.files() == {"page.png", "page.raw", "page.ppm"}, bench.files()
    from PIL import Image
    with Image.open(bench.out / "page.png") as page:
        assert page.size[0] < 2000 and page.size[1] < 2500, page.size
    assert (bench.out / "page.png").stat().st_mode & 0o077 == 0
    assert not bench.leftovers()


def test_refuses_existing_keep_files_before_scanning(bench: Bench) -> None:
    (bench.out / "taken.raw").write_text("mine")
    result = bench.scan("-k", "taken.png")
    assert result.returncode == 1 and "taken.raw" in result.stderr, result.stderr
    assert (bench.out / "taken.raw").read_text() == "mine"
    assert "taken.png" not in bench.files()


def test_refuses_existing_multi_files_before_scanning(bench: Bench) -> None:
    (bench.out / "cards-01.jpg").write_text("mine")
    result = bench.scan("-M", "cards.jpg")
    assert result.returncode == 1 and "cards-01.jpg" in result.stderr, result.stderr
    assert "Scanning" not in result.stdout


def test_empty_mat_falls_back_to_whole_bed(bench: Bench) -> None:
    result = bench.scan("bed.jpg", raw=bench.empty_raw)
    assert result.returncode == 0, result.stderr
    assert "whole bed" in result.stderr
    from PIL import Image
    with Image.open(bench.out / "bed.jpg") as page:
        assert page.size == (5815, 4356) and page.format == "JPEG", (page.size, page.format)
    assert not bench.leftovers()


def test_crop_failure_does_not_fall_back(bench: Bench) -> None:
    sub = bench.out / "locked"
    sub.mkdir()
    sub.chmod(0o500)
    try:
        result = bench.scan(str(sub / "page.png"))
    finally:
        sub.chmod(0o700)
        sub.rmdir()
    assert result.returncode != 0
    assert "Cropping failed" in result.stderr and "whole bed" not in result.stderr, result.stderr
    kept = bench.leftovers()
    assert len(kept) == 1 and (kept[0] / "scan.raw").exists(), kept
    shutil.rmtree(kept[0])


def main() -> int:
    if len(sys.argv) != 2:
        print(__doc__, file=sys.stderr)
        return 2
    build = pathlib.Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory() as work:
        bench = Bench(pathlib.Path(work), build)
        for name, test in sorted(globals().items()):
            if name.startswith("test_"):
                if name == "test_crop_failure_does_not_fall_back" and os.geteuid() == 0:
                    print(f"skip {name} (root ignores directory permissions)")
                    continue
                test(bench)
                print(f"ok {name}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
