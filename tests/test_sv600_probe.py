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

"""Offline checks for scripts/probe-sv600.sh, with a fake sysfs tree.

Stub udevadm and lsusb print the serial numbers the way the real tools do, so
the test checks that none of them reaches the files the script writes.
"""

import os
import pathlib
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
PROBE = ROOT / "scripts" / "probe-sv600.sh"

# sysfs serial -> udev's escaped ID_SERIAL_SHORT.  Spaces, glob and regex
# characters, and "&" (bash 5.2 patsub_replacement) must all match literally.
SERIALS = {
    "128e": ("AB12 CD34", "AB12_CD34"),
    "13ba": ("x*[1]&.?", "x__1____"),
}

UDEVADM = """#!/bin/sh
# Fake udevadm: info --query=property --path=SYSFS_PATH
for last; do :; done
dir=${last#--path=}
serial=$(cat "$dir/serial")
echo "ID_SERIAL=Fujitsu_ScanSnap_SV600_$(cat "$dir/udev_short")"
echo "ID_SERIAL_SHORT=$(cat "$dir/udev_short")"
echo "ID_USB_SERIAL_SHORT=$(cat "$dir/udev_short")"
echo "ID_MODEL=ScanSnap_SV600"
"""

LSUSB = """#!/bin/sh
# Fake lsusb: -v -s BUS:DEVICE
for dir in "$SV600_PROBE_SYSFS"/*; do
  [ -f "$dir/busnum" ] || continue
  [ "$(cat "$dir/busnum"):$(cat "$dir/devnum")" = "$3" ] || continue
  echo "  idProduct          0x$(cat "$dir/idProduct")"
  echo "  iSerial                 3 $(cat "$dir/serial")"
done
"""


def write(path: pathlib.Path, text: str, mode: int = 0o644) -> None:
    path.write_text(text)
    path.chmod(mode)


def fake_sysfs(root: pathlib.Path) -> pathlib.Path:
    sysfs = root / "sysfs"
    for index, (product, (serial, short)) in enumerate(SERIALS.items(), 1):
        device = sysfs / f"1-5.{index}"
        interface = sysfs / f"1-5.{index}:1.0"
        device.mkdir(parents=True)
        interface.mkdir()
        for name, value in {
            "idVendor": "04c5", "idProduct": product, "busnum": "1",
            "devnum": str(40 + index), "product": "ScanSnap SV600",
            "manufacturer": "Fujitsu", "serial": serial, "udev_short": short,
        }.items():
            write(device / name, value + "\n")
        for name in ("bInterfaceClass", "bInterfaceSubClass", "bInterfaceProtocol"):
            write(interface / name, "ff\n")
    other = sysfs / "1-6"
    other.mkdir()
    write(other / "idVendor", "1d6b\n")
    write(other / "idProduct", "0002\n")
    return sysfs


def probe(root: pathlib.Path, sysfs: pathlib.Path, output: pathlib.Path) -> subprocess.CompletedProcess:
    stubs = root / "bin"
    stubs.mkdir(exist_ok=True)
    write(stubs / "udevadm", UDEVADM, 0o755)
    write(stubs / "lsusb", LSUSB, 0o755)
    env = dict(os.environ, SV600_PROBE_SYSFS=str(sysfs),
               PATH=f"{stubs}{os.pathsep}{os.environ['PATH']}")
    return subprocess.run([str(PROBE), "--output", str(output)], env=env,
                          capture_output=True, text=True, check=False)


def test_serials_are_redacted(root: pathlib.Path) -> None:
    output = root / "report"
    result = probe(root, fake_sysfs(root), output)
    assert result.returncode == 0, result.stderr
    report = (output / "report.txt").read_text()
    devices = (output / "devices.tsv").read_text()
    for serial, short in SERIALS.values():
        for text in (report, devices):
            assert serial not in text and short not in text, (serial, text)
    # The places a serial normally appears are kept, with the value replaced.
    assert report.count("serial: <redacted>") == 2, report
    assert report.count("iSerial                 3 <redacted>") == 2, report
    assert report.count("ID_SERIAL=Fujitsu_ScanSnap_SV600_<redacted>") == 2, report
    assert devices.count("\t<redacted>\n") == 2, devices
    # Everything else survives.
    assert "ID_MODEL=ScanSnap_SV600" in report and "## 1-5.1 (04c5:128e)" in report
    assert "1-6" not in report, report
    assert "template=device-report.yml" in result.stdout, result.stdout


def test_no_scanner(root: pathlib.Path) -> None:
    empty = root / "empty-sysfs"
    empty.mkdir()
    output = root / "none"
    result = probe(root, empty, output)
    assert result.returncode == 0, result.stderr
    assert "No SV600 USB function found." in (output / "report.txt").read_text()
    assert "No SV600 found" in result.stdout, result.stdout


def test_refuses_existing_output(root: pathlib.Path) -> None:
    output = root / "exists"
    output.mkdir()
    result = probe(root, root / "no-sysfs", output)
    assert result.returncode == 2 and "refusing to overwrite" in result.stderr, result
    assert not any(output.iterdir())


def main() -> int:
    with tempfile.TemporaryDirectory() as work:
        root = pathlib.Path(work)
        for name, test in sorted(globals().items()):
            if name.startswith("test_"):
                test(root)
                print(f"ok {name}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
