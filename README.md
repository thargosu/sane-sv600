# sane-sv600

Open Linux support for the **Fujitsu/PFU ScanSnap SV600** overhead scanner.
Everything runs in userspace on top of libusb, with no vendor binaries, no Wine,
and no firmware or system-driver changes.

The project rebuilds the scanner's protocol from passive USB captures, then
measures the optics with ordinary objects (books, a ruler, a printed target).
The goal is a SANE backend, so the SV600 works in `scanimage`, Simple Scan,
gscan2pdf and other SANE front ends.

> **Status: experimental.** Scans work from the command line, and geometry
> correction works. There is no SANE backend yet.

## What works today

| Area | State |
| --- | --- |
| USB transport (scan engine `04c5:128e`) | ✅ INQUIRY, vendor VPD, hardware-status polling |
| START button detection | ✅ via the `GET_HW_STATUS` poll |
| Full scan: A3 / Auto, 300 dpi, colour | ✅ fixed observed sequence, 5572 × 4429 px |
| Raw stream → PPM | ✅ in device component order, uncorrected |
| Geometric correction | ✅ shape within about 0.2 px of ScanSnap; reference model ruler-anchored to about 0.02 % of true size (one unit so far) |
| Colour-channel registration | ✅ corrected by `apply` (built-in, 0.1/0.3 px RMS); remeasure with `sv600-geometry.py channels` |
| Colour (tone curve, white balance) | ✅ global sRGB conversion fitted to ScanSnap (about 11 of 255 RMS); `--no-colour` for raw values |
| Sharpening | ✅ luminance band boost shaped like ScanSnap's, half strength by default (`-s 0..1`) |
| Illumination / flat-field | ⏳ measured about 30 % fall-off across the bed; needs a full-bed white target |
| Document crop, deskew, upright turn | ✅ `sv600-crop.py`, one or several documents on the mat |
| Other resolutions and modes | ⏳ not started |
| SANE backend | ⏳ planned |
| UVC camera (`04c5:13ba`, page turning) | 👀 observed only, left to `uvcvideo` |

## How the SV600 scans

The SV600 enumerates as two USB devices:

| USB ID | Function |
| --- | --- |
| `04c5:128e` | Scan engine: vendor-class bulk interface for control and full-resolution image data |
| `04c5:13ba` | Standard UVC camera, used for motion and page-turn detection |

The head sits on the scanner's foot and rotates to sweep a scan line across
the bed. Each scan line looks a little further from the foot than the last. In
the raw image the device rows are already evenly spaced on the bed, but each
row's horizontal magnification falls with distance. A rectangular page
therefore comes out as a trapezoid with gently bowed sides. Correction
amounts to one smooth, uniform horizontal scale and offset per row. See
[`docs/calibration.md`](docs/calibration.md).

## Build

Requirements: CMake ≥ 3.20, a C11 compiler, and `libusb-1.0` (development
package). The Python tools need Python 3 with `numpy`, `Pillow` and `scipy`.

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

`cmake --install build` installs the C tools; `-DSV600_WERROR=OFF` stops
warnings from failing the build (useful with newer compilers). The Python
tools and the scan script run from the source tree.

The same checks run on GitHub Actions (`.github/workflows/ci.yml`) for every
push, with `shellcheck scripts/*.sh`, `ruff check tools tests` and `cppcheck`.
No test touches a scanner.

## Usage

### 1. Give your user access to the scan engine

The scan engine has no kernel driver. Allow your desktop session to open only
that USB function with a `uaccess` udev rule, described in
[`docs/device-access.md`](docs/device-access.md). Don't use `chmod 666` or a
rule covering every Fujitsu device.

### 2. Check the scanner without changing anything

```sh
./scripts/probe-sv600.sh          # sysfs, udev and lsusb report; sends no commands
./build/sv600-inspect             # libusb descriptors only, never opens the device
./build/sv600-inquiry --execute   # one read-only SCSI INQUIRY
./build/sv600-vpd --execute       # read the vendor capability page 0xf0
./build/sv600-status --execute --watch   # polls status only, shows START presses
```

### 3. Scan

The quick way is the one-shot script, which uses the reference geometry
model in `data/` (step 5). It scans straight away (`-w` waits for **START** instead), then
acquires, converts and corrects the
geometry. It then finds the document on the black mat, straightens and crops
it, and turns it upright when Tesseract is installed and recognises the text.
It writes a 300-dpi image and deletes the intermediate files. If no document
is found, it writes the whole bed instead. If any step fails, it keeps the
intermediate files, including the raw scan, and prints where they are:

```sh
scripts/sv600-scan.sh                  # ./scan-YYYYmmdd-HHMMSS.png
scripts/sv600-scan.sh letter.jpg       # PNG, JPEG or TIFF by extension
scripts/sv600-scan.sh -M cards.jpg     # every document: cards-01.jpg, cards-02.jpg ...
scripts/sv600-scan.sh -F bed.png       # whole bed, no cropping
scripts/sv600-scan.sh -s 1 page.png    # sharpen as much as ScanSnap (0 = off, default 0.5)
SV600_MODEL=model.json scripts/sv600-scan.sh   # or -m model.json
```

Flat sheets within 2 % of A3, A4, A5, A6, B5, Letter or Legal are cropped
to exactly that size. A closed book's crop includes its visible page edges,
and its cover comes out a few per cent large because it sits above the bed.
Documents that touch are found as one. For open books, use
[ScanTailor Advanced](https://github.com/ScanTailor-Advanced/scantailor-advanced)
on a `-F` scan.

The steps it runs are:

```sh
./build/sv600-acquire --execute --output scan.raw               # scan now
./build/sv600-acquire --execute --wait-start --output scan.raw  # after START
```

The tool runs one A3 / Auto 300-dpi colour scan, straight away or, with
`--wait-start`, once you press **START** on the scanner. Either way it sends
the same command sequence captured from Windows. It writes the raw
scan-engine stream to a new file with mode 0600. It never sends STOP, power, reset or firmware commands;
use the physical STOP button to end a scan early. Don't run it while the
scanner is passed through to a virtual machine.

### 4. Convert and correct

```sh
# Raw stream → uncorrected 5572×4429 PPM. The stream ends with 8 padding rows.
./build/sv600-raw-to-ppm --input scan.raw --output scan.ppm \
    --width 5572 --height 4429 --drop-trailing-rows 8

# Apply a geometry model (see below) → corrected 300-dpi PNG, JPEG, TIFF or PPM
tools/sv600-geometry.py apply --input scan.ppm --model model.json --output corrected.png
```

`apply` also realigns the three colour components, which otherwise drift up
to about 14 px apart towards the far edge, and converts the device values to
sRGB with a tone curve and colour matrix fitted to ScanSnap's output
(`--no-colour` keeps the raw values). It then sharpens lightly (`--sharpen`,
0 = off, 1 = as much as ScanSnap). No illumination correction is applied
yet.

### 5. Geometry model

`data/geometry-model-v1.json` is the reference model. It was fitted on one
SV600 against ScanSnap's output, then anchored to a ruler (see
[`docs/calibration.md`](docs/calibration.md)). On that unit it measures
within about 0.02 % of true size on the bed. Other units are probably close,
but this hasn't been checked yet. A raised object, such as a closed book's
cover, still comes out a few per cent large.

To build your own model, scan the same unmoved,
**texture-rich** objects (for example comic-book covers filling the bed) once
with `sv600-acquire` and once with ScanSnap on Windows. Then extract the
Windows image without resampling, and fit:

```sh
pdfimages -j windows.pdf windows          # writes windows-000.jpg
tools/sv600-geometry.py fit --linux scan.ppm --windows windows-000.jpg --model model.json
```

`fit` detects ScanSnap's automatic rotation and absorbs its per-session crop
offset. A model fitted this way follows ScanSnap's output, which measured
about 0.7–1.3 % larger than true size against a ruler. Anchoring the scale to a
ruler is described in [`docs/calibration.md`](docs/calibration.md), but it
isn't a tool yet.

## Tools

| Tool | Touches the scanner? | Purpose |
| --- | --- | --- |
| `scripts/probe-sv600.sh` | no (sysfs, udev, lsusb) | Identification report for device reports, serials redacted |
| `scripts/sv600-scan.sh` | yes (one scan) | One-shot scan to a corrected, cropped PNG/JPEG/TIFF |
| `tools/sv600-crop.py` | no | Find, deskew, crop and orient documents in a corrected image |
| `sv600-inspect` | no | libusb descriptor dump |
| `sv600-scan-plan` | no | Print the scan command sequence (cannot send it) |
| `sv600-inquiry --execute` | read-only | Standard INQUIRY |
| `sv600-vpd --execute` | read-only | Vendor capability page `0xf0` |
| `sv600-status --execute [--watch]` | read-only | Hardware status, START button |
| `sv600-acquire --execute [--wait-start] --output PATH` | **scans** | One full scan to a raw file |
| `sv600-raw-inspect` | no | Raw stream framing report, no pixels printed |
| `sv600-raw-to-ppm` | no | Raw stream → uncorrected PPM |
| `tools/sv600-geometry.py fit/channels/apply` | no | Fit and apply geometric and colour-registration correction |
| `tools/sv600-trace-timeline.py` | no | Decode a USBPcap capture into a command timeline, no pixel data |
| `tools/sv600-trace-image-stats.py` | no | Aggregate image-transfer statistics from a capture |

## Safety principles

- **Observe before acting.** Commands were decoded from passive captures of
  the official Windows software. A command is sent from Linux only after its
  behaviour is understood.
- **Never** send firmware-update, reset, or undocumented write commands.
- Tools that open the device require an explicit `--execute`. Tools that write
  files refuse to overwrite existing ones.
- **Keep captures private.** Raw scans, PDFs and USB captures can contain your
  documents and the scanner's serial number. `captures/`, `*.pdf` and `*.pcap*`
  are ignored by git. Share only reports you have reviewed.

## Documentation

- [`docs/roadmap.md`](docs/roadmap.md): decoded protocol, evidence and open questions
- [`docs/calibration.md`](docs/calibration.md): optical model, measurements, calibration procedures
- [`docs/device-access.md`](docs/device-access.md): udev permissions
- [`docs/vendor-audit.md`](docs/vendor-audit.md): why the earlier third-party
  `scansnap-sv600` package (which diverts the system SANE Fujitsu backend and
  uses proprietary DLLs under Wine) is not used, and what was learned from it

## Contributing

### Report your scanner

Reports from other SV600 units are especially welcome. Everything so far was
measured on a single scanner, and your report shows whether the protocol and
the optical model hold on others. You don't need to build anything. With the
scanner plugged in and switched on:

```sh
git clone https://github.com/thargosu/sane-sv600.git
cd sane-sv600
./scripts/probe-sv600.sh
```

The script only reads what Linux already knows about the USB devices. It
doesn't scan or send commands to the scanner. It replaces USB serial numbers
with `<redacted>` and prints the path of the report, `report.txt`.

Then open a
[device report](https://github.com/thargosu/sane-sv600/issues/new?template=device-report.yml)
(this needs a free GitHub account) and paste in the contents of `report.txt`.
The form also asks for your distribution and whether scanning worked. If you
have built the tools and set up device access, it asks for the output of
`sv600-inquiry --execute` and `sv600-vpd --execute` too. Both only read the
model, firmware version and capabilities.

Please don't attach raw scans, PDFs or USB captures. They can contain your
documents and the scanner's serial number.

### Code

Bug reports and pull requests are welcome too. CI runs the checks described in
[Build](#build); please run `ctest` before sending a change.

## License

GNU General Public License, version 3 or (at your option) any later version,
with an additional permission under GPLv3 section 7 modelled on the SANE
exception, so any SANE front end can load a future backend built from this
code. See [`LICENSE`](LICENSE) and [`COPYING`](COPYING).

ScanSnap is a trademark of PFU Limited. This project is not affiliated with,
endorsed by, or supported by PFU Limited or Fujitsu.
