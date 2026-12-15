# ScanSnap SV600 on Linux

Experimental, open development workspace for a Linux userspace backend for the
Fujitsu ScanSnap SV600. The initial goal is to document and reproduce the
scanner transport for the high-resolution USB function without modifying the
device firmware or installing a system-wide driver.

## Hardware model

An SV600 normally enumerates as two USB devices:

| USB ID | Role | First milestone |
| --- | --- | --- |
| `04c5:128e` | Scan engine: scan control and full-resolution RGB transfer | Support |
| `04c5:13ba` | UVC camera for motion/page-turn features | Observe only |

The camera is not required for an ordinary single-page scan. Linux's standard
UVC stack should own it when/if camera work becomes necessary; the project must
not detach or claim it during the scanner-transport work.

## First evidence collection

With the scanner attached, run:

```sh
./scripts/probe-sv600.sh
```

It creates a timestamped report in `captures/probe-*`. It only reads USB/sysfs
metadata and kernel/udev state: it never opens an interface for I/O, sends scan
commands, changes a driver binding, or writes to the scanner. Review the
report before sharing it because USB serial numbers may be included.

The same first milestone also has a small C/libusb inspection tool:

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
./build/sv600-inspect
```

`sv600-inspect` only enumerates libusb's device/configuration metadata. Its
source contains no `libusb_open`, `libusb_claim_interface`, control transfer,
bulk transfer, or configuration-changing call.

`sv600-inquiry-frame` prints the exact, **unsent**, bulk frame for a standard
SCSI INQUIRY. It is the first testable transport artifact; live I/O is not
implemented yet.

`sv600-inquiry --execute` is the sole live probe currently available. It sends
one read-only standard INQUIRY and checks its data/status phases. It neither
detaches drivers nor retries, resets, scans, writes settings, or asks for
additional diagnostic data after an error.

`sv600-vpd --execute` is the next read-only probe. It uses the same verified
transport to request vendor page `0xf0`, the capability page requested by the
SANE Fujitsu backend. It prints the raw reply for versioned decoding.

`sv600-status --execute --watch` uses the `GET_HW_STATUS` poll observed in a
Windows ScanSnap Home trace. It reports the physical START switch as a level
change and has no START/STOP command path.

`sv600-scan-plan` prints the observed A3/Auto, 300-dpi control sequence, but
is structurally unable to open USB or send it. It is a review/test artifact,
not a scan command.

`sv600-acquire --dry-run` is also USB-inert. Its separate, explicit execution
mode (`--execute --output PATH`) waits for the physical START button, runs one
fixed observed A3/Auto 300-dpi acquisition, and writes unprocessed scan-engine
bytes to a *new* mode-0600 file. It never sends STOP, power-off, reset, or
firmware commands; use the physical STOP button to end a scan. Do not run it
while the scan engine is attached to the Windows VM.

The controlled Linux acquisition path has completed one full physical scan:
153 image reads, the normal terminal `0x02`, a clean `REQUEST SENSE`, and pixel
metadata of 5572×4429. The output remains a forensic raw stream, not an image
format. Its transport length is currently eight RGB row strides larger than the
metadata height, so consumers must preserve it unchanged until that framing is
explained.

`sv600-raw-inspect --input RAW --metadata-height 4429` reports only framing
metadata for an acquired raw file. For the currently observed 153-block stream,
it identifies the eight surplus row strides without reading or printing pixel
values. `sv600-raw-to-ppm` is an explicit offline preview exporter: it requires
the expected geometry and an explicit trailing-row count, writes a new
mode-0600 PPM only, and does no colour reordering or optical correction.
The first exported 5572×4429 PPM has been visually validated as plausible in
device component order; this is the baseline output path, not a claim of
factory-equivalent geometric or colour correction.

`tools/sv600-pair-register.py` is an offline first-stage calibration helper.
Given a Linux baseline PPM and an embedded image extracted from a paired
Windows PDF, it writes only a JSON global scale/translation estimate and phase
correlation confidence, plus a grid of local residual measurements. It does
not alter either image or create corrected pixels; local optical fitting is
intentionally a later, separately validated step.

`tools/sv600-geometry.py` is that step. `fit` derives a geometric model from a
paired Linux PPM and Windows reference image of the same unmoved objects. It
undoes ScanSnap's automatic rotation and refuses to overwrite its JSON output.
`apply` writes a new geometrically corrected PPM from a baseline PPM and a
model. It does no colour, illumination, or channel-registration correction.
The model and its measured limits are described in
[`docs/calibration.md`](docs/calibration.md).

`tools/sv600-trace-timeline.py CAPTURE.pcapng` decodes a USBPcap capture
offline. It invokes `tshark` and prints only command/control metadata, transfer
lengths, and status codes; it intentionally never prints bulk-IN contents,
which may be document pixels. The scan-engine USB address can be supplied with
`--device-address` when it is not `2` in that capture.

`tools/sv600-trace-image-stats.py CAPTURE.pcapng` reports only aggregate image
transfer statistics (entropy, zero ratio, and modulo-three channel-position
statistics). It requires `python3-numpy`, does not write an image, and never
prints pixel values.

## Development rules

- Keep raw captures and vendor software out of Git. Store only a manifest with
  SHA-256, provenance, capture conditions, and a redaction note.
- Treat `04c5:128e` as stateful: begin by replaying no commands. Capture a
  known-good Windows scan before experimenting with one command at a time.
- Never send firmware-update or undocumented write commands during transport
  discovery.
- Separate transport acquisition from image processing. The vendored reference
  project is useful protocol evidence, but its Wine/proprietary-DLL pipeline is
  not a dependency of an open transport backend.

The current observed hardware topology and the button/camera investigation plan
are in [`docs/roadmap.md`](docs/roadmap.md).

Host-side permissions for the unbound scan engine are covered in
[`docs/device-access.md`](docs/device-access.md). This development sandbox can
read its sysfs descriptors but deliberately has no `/dev/bus/usb` access, so
live probes must be run on the host after reviewing that document.

## Reference implementation

`vendor/scansnap-sv600` is a pinned submodule at a specific upstream commit.
It is research input only. Do not install its Debian package from this
workspace: that package diverts the system-wide Fujitsu SANE backend.
The specific static-review findings and reuse boundary are in
[`docs/vendor-audit.md`](docs/vendor-audit.md).

An open measurement path for future optical correction is documented in
[`docs/calibration.md`](docs/calibration.md). It does not use the vendored
package or proprietary runtime files.

## License

GNU General Public License, version 3 or (at your option) any later version,
with an additional permission under GPLv3 section 7 modelled on the SANE
exception, so any SANE front end can load a future backend built from this
code. See [`LICENSE`](LICENSE) and [`COPYING`](COPYING).

ScanSnap is a trademark of PFU Limited. This project is not affiliated with,
endorsed by, or supported by PFU Limited or Fujitsu.
