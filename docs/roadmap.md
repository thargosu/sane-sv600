# SV600 protocol notes and roadmap

## Evidence established locally

The attached SV600 enumerates as two independent USB functions:

| Function | USB topology | Linux owner | Purpose |
| --- | --- | --- | --- |
| Scan engine | `04c5:128e`, interface 0, vendor class `ff/ff/ff`, bulk OUT `0x02`, bulk IN `0x81`, 512-byte max packets | Unbound | Scan control and high-resolution image transfer |
| Camera | `04c5:13ba`, UVC video control + streaming | `uvcvideo` | 640×480 YUYV at 15 fps, plus UVC payload metadata |

The first function has no interrupt endpoint. VPD page `0xf0` does advertise an
operator panel, but does *not* advertise the standard `GET_HW_STATUS` command.
Despite that capability bit, Windows traces prove that `GET_HW_STATUS` (`0xc2`)
works as an SV600-specific bulk poll. Capability bits are therefore advisory;
protocol behaviour must be measured, not guessed.

## Evidence from passive Windows captures

Two local USBPcap captures establish the following command flow on the scan
engine. This is a decoding record, **not** a replay recipe:

1. Windows polls `GET_HW_STATUS` (`0xc2`, 32-byte reply) roughly every 200 ms.
2. A START-button press changes hardware-status reply byte 4 from `0x00` to
   `0x01` (`scan_switch_pressed`).
3. Windows then issues setup commands including `MODE SELECT (6)` (`0x15`),
   `SEND DIAGNOSTIC` (`0x1d`) with `SET SCAN`, `SET SCAN MODE`, and
   `CHANGE IRLED` payloads, `WRITE (10)` (`0x2a`) for a table, and
   `SET WINDOW` (`0x24`).
4. `START SCAN` (`0x1b`) is followed by vendor readiness polls (`0xf1`) and
   `READ (10)` (`0x28`) image transfers.

The setup commands are state-changing, so they were first decoded offline.
`tools/sv600-trace-timeline.py` produces a sanitized transaction timeline
(command, direction, transfer length, timing and status) without image pixels.
The controlled, opt-in scan in `sv600-acquire` was written only after that
decoder agreed across captures.

### Decoded scan contract (two capture corpus)

The offline decoder confirms the same contract for all six scans in the two
captures:

- `SET WINDOW` sends an 8-byte header plus a 64-byte descriptor. It selects
  300×300 dpi and an origin of zero. Its 1/1200-inch extent is
  `22288 × 17716`, exactly `5572 × 4429` pixels at 300 dpi.
- The descriptor selects 8 bits per sample and vendor colour mode `0xc1`.
  The pixel layout still requires reconstruction; do not assume conventional
  interleaved RGB merely from this field.
- Each session has 153 image-data `READ (10)` operations. Their allocation
  length is `0x07659c` (484,764 bytes), which is `5572 × 87`; shorter final
  responses are legal.
- 152 image reads complete with transport status `0x00`; the final image read
  completes with `0x02`. In this corpus, `0x02` is the normal end-of-scan
  marker, not proof of a STOP-button action.
- A final 24-byte `READ` of standard pixel-size metadata reports
  `5572 × 4429` for both image and paper dimensions.

Colour ordering and optical correction were handled as separate offline
work; see the Linux acquisition section below and
[`calibration.md`](calibration.md).

The current six sessions carry between 79% and 90% of the byte count of a
`5572 × 4429 × 3` RGB8 frame and vary between sessions. They are therefore
useful for transport recovery, but not a complete raw-frame oracle. Full
frames came later from the controlled Linux acquisition.

Two later controlled captures (bright shirt and dark table) confirm that the
USBPcap payload size equals the USB-reported data size: the varying length is
real device behaviour, not capture truncation. Their equal-sized byte phases
and scene-dependent modulo-three statistics are consistent with an 8-bit,
three-component interleaved stream. This is evidence for the layout, not yet a
complete reconstruction of its colour ordering or optical correction.

## First controlled Linux acquisition

The explicit host-side acquisition tool completes a full scan using
the observed A3/Auto, 300-dpi sequence. It saw six readiness responses of
`0x08`, then `0x00`; read 153 full 484,764-byte blocks; saw the expected
terminal `0x02`; successfully issued the standard `REQUEST SENSE`; and read
pixel metadata of 5572×4429.

The saved stream was 74,168,892 bytes, exactly 153 full blocks or 4437 RGB8
row strides at 5572 pixels. This is eight rows larger than the 4429 rows in
device metadata, consistent with padding in a fixed 29-row final block. Raw
files are kept byte-for-byte; the exporter drops the eight rows only when told
to explicitly. A previous malformed readiness CDB was diagnosed safely
via `REQUEST SENSE` (`key 0x05`, `ASC/ASCQ 0x24/0x00`); the checked-in CDB is
now regression-tested against the Windows trace.

The corresponding offline PPM, formed by retaining the first 4429 rows in
device component order and omitting the eight trailing rows, was visually
checked and is plausible. This validates a baseline open image path: 8-bit,
three-component dot-interleaved data with tail padding. Geometric correction is
now fitted and validated separately (see [`calibration.md`](calibration.md)).
Colour calibration, colour-channel registration, illumination correction,
deskew, crop and document detection remain open.

## Open: button-event experiment

Record a *passive* USB capture with the official Windows application/driver.
USBPcap + Wireshark is appropriate. Do not use an experimental Linux backend
for this first capture. The initial captures cover the START path; use this
experiment specifically to distinguish a normal STOP from power-off.

Keep each action separate and write down an approximate wall-clock timestamp:

1. Connect/power the SV600 and leave it idle for 15 seconds.
2. Press START once while no scan is active; wait 15 seconds.
3. Press STOP once while no scan is active; wait 15 seconds.
4. Start one known-good A4 scan from the official software.
5. Press STOP once during transfer; wait for the software/device to settle.
6. Run one complete A4 scan without touching a button.

For each interval, compare traffic on `04c5:128e` only. Record command bytes,
direction, transfer length, timings, and whether each bulk-IN message is an
unsolicited event or follows a host poll. Redact document image payloads before
sharing captures. Do not capture other USB devices.

The first implementation can then expose button state as a passive status API;
it must not make START/STOP a command until the protocol proves that behavior.

## Camera track

The camera is a normal V4L2 device and can be used independently of the scan
engine. It typically appears as two nodes (numbers vary by system):

- a video stream node (YUYV, 640×480, 15 fps);
- a `UVCH` UVC payload-header metadata node, not image frames.

Keep it in a separate process and leave `uvcvideo` bound. A future optional
camera module may use it for page-turn/motion detection, but it must not be a
dependency for a basic scan and must never claim the scan-engine interface.

Read-only capability inspection is safe:

```sh
v4l2-ctl --list-devices
v4l2-ctl --all --device=/dev/videoN
```

Live preview/recording is a separate, intentional action because it starts a
video stream.
