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
"""Produce a privacy-preserving SV600 scan-engine timeline from USBPcap data.

This program never opens a USB device.  It asks tshark to read a pcap/pcapng
file and emits command/control metadata only.  Bulk-IN bytes are summarized by
length and are never printed, because they can contain scanned documents.
"""

import argparse
import collections
import pathlib
import shutil
import subprocess
import sys


COMMAND_FRAME_CODE = 0x43
STATUS_FRAME_CODE = 0x53
COMMAND_CDB_OFFSET = 19
OUT_ENDPOINT = 0x02
IN_ENDPOINT = 0x81

COMMAND_NAMES = {
    0x00: "TEST UNIT READY",
    0x03: "REQUEST SENSE",
    0x12: "INQUIRY",
    0x15: "MODE SELECT (6)",
    0x1B: "START SCAN",
    0x1C: "RECEIVE DIAGNOSTIC RESULTS",
    0x1D: "SEND DIAGNOSTIC",
    0x24: "SET WINDOW",
    0x28: "READ (10)",
    0x2A: "WRITE (10)",
    0xC2: "GET_HW_STATUS",
    0xF1: "VENDOR POLL",
}


def u16be(data, offset):
    return (data[offset] << 8) | data[offset + 1]


def u24be(data, offset):
    return (data[offset] << 16) | (data[offset + 1] << 8) | data[offset + 2]


def u32be(data, offset):
    return int.from_bytes(data[offset:offset + 4], byteorder="big")


def decode_set_window(payload):
    """Decode the stable, standard fields of an 8 + 64 byte window block."""
    if len(payload) != 72 or u16be(payload, 6) != 64:
        return None
    descriptor = payload[8:]
    return (
        f"window: id={descriptor[0]}, dpi={u16be(descriptor, 2)}×{u16be(descriptor, 4)}, "
        f"origin={u32be(descriptor, 6)}×{u32be(descriptor, 10)} units, "
        f"extent={u32be(descriptor, 14)}×{u32be(descriptor, 18)} units, "
        f"composition=0x{descriptor[0x19]:02x}, bpp={descriptor[0x1A]}, "
        f"vendor=0x{descriptor[0x28]:02x}, gamma=0x{descriptor[0x29]:02x}, "
        f"scan-order=0x{descriptor[0x2A]:02x}/0x{descriptor[0x2B]:02x}, "
        f"paper-selection=0x{descriptor[0x35]:02x}, "
        f"paper-extent={u32be(descriptor, 0x36)}×{u32be(descriptor, 0x3A)} units"
    )


def expected_transfer(cdb):
    """Return (direction, byte_count), where direction is IN, OUT, or None."""
    opcode = cdb[0]
    if opcode in (0x15, 0x1D):
        return "OUT", cdb[4]
    if opcode in (0x24, 0x2A):
        return "OUT", u16be(cdb, 7)
    if opcode == 0x1C:
        return "IN", u16be(cdb, 3)
    # Fujitsu scanner READ (10) uses a three-byte allocation length at CDB
    # offsets 6..8. The observed 0x07659c request is exactly the maximum
    # returned data length, so it is safe to report as a byte count.
    if opcode == 0x28:
        return "IN", u24be(cdb, 6)
    if opcode == 0xC2:
        return "IN", u16be(cdb, 7)
    if opcode == 0x12:
        return "IN", cdb[4]
    if opcode == 0x03:
        return "IN", cdb[4]
    return None, 0


def printable_label(data):
    """Return an ASCII label only for clearly textual, short control payloads."""
    if not data or len(data) > 64:
        return None
    text = bytes(data).rstrip(b"\0 ")
    if not text:
        return None
    if all(0x20 <= byte <= 0x7E for byte in text):
        return text.decode("ascii")
    return None


def run_tshark(capture, address):
    tshark = shutil.which("tshark")
    if not tshark:
        raise RuntimeError("tshark is required; install Wireshark's command-line tools")

    display_filter = (
        f"usb.device_address == {address} && usb.capdata && "
        f"(usb.endpoint_address == 0x{OUT_ENDPOINT:02x} || "
        f"usb.endpoint_address == 0x{IN_ENDPOINT:02x})"
    )
    command = [
        tshark,
        "-n",
        "-r",
        str(capture),
        "-Y",
        display_filter,
        "-T",
        "fields",
        "-E",
        "separator=\t",
        "-E",
        "occurrence=f",
        "-e",
        "frame.number",
        "-e",
        "frame.time_relative",
        "-e",
        "usb.endpoint_address",
        "-e",
        "usb.capdata",
    ]
    result = subprocess.run(command, check=True, text=True, capture_output=True)
    return result.stdout.splitlines()


def parse_rows(lines):
    for line in lines:
        fields = line.split("\t")
        if len(fields) != 4 or not all(fields):
            continue
        try:
            frame = int(fields[0])
            seconds = float(fields[1])
            endpoint = int(fields[2], 0)
            payload = bytes.fromhex(fields[3].replace(":", ""))
        except ValueError:
            continue
        yield frame, seconds, endpoint, payload


def render(capture, rows):
    pending_out = None
    command_counts = collections.Counter()
    status_counts = collections.Counter()
    image_reads = 0
    image_read_fields = collections.Counter()
    active_read = None
    completed_reads = []
    pixel_size_reports = []
    scan_sessions = []
    session = None
    non_read_input_bytes = 0
    status_polls = 0
    interesting = []
    first_time = None
    last_time = None

    for frame, seconds, endpoint, payload in rows:
        first_time = seconds if first_time is None else first_time
        last_time = seconds

        if endpoint == OUT_ENDPOINT and len(payload) >= COMMAND_CDB_OFFSET + 1 and payload[0] == COMMAND_FRAME_CODE:
            cdb = payload[COMMAND_CDB_OFFSET:]
            opcode = cdb[0]
            command_counts[opcode] += 1
            direction, length = expected_transfer(cdb)
            pending_out = (opcode, length) if direction == "OUT" else None

            if opcode == 0xC2:
                status_polls += 1
                continue
            if opcode == 0x28:
                if active_read is not None:
                    # A new command before the status phase means the capture
                    # is incomplete or the device changed state. Preserve only
                    # aggregate metadata, never the payload itself.
                    completed_reads.append(
                        (active_read[0], active_read[1], active_read[2], active_read[3], None)
                    )
                image_reads += 1
                field = u24be(cdb, 6)
                image_read_fields[field] += 1
                active_read = [field, cdb[2], 0, 0]
                continue
            if opcode == 0x1B:
                if session is not None:
                    scan_sessions.append(session)
                session = {
                    "frame": frame,
                    "start": seconds,
                    "image_reads": 0,
                    "image_bytes": 0,
                    "statuses": collections.Counter(),
                    "pixel_sizes": [],
                }
            if opcode == 0xF1:
                continue

            name = COMMAND_NAMES.get(opcode, f"UNKNOWN 0x{opcode:02x}")
            details = f"{seconds:9.6f}  frame {frame:>5}  {name}"
            if direction:
                details += f"  {direction} {length} bytes"
            details += f"  CDB={cdb.hex(' ')}"
            interesting.append(details)
            continue

        if endpoint == OUT_ENDPOINT and pending_out:
            opcode, expected = pending_out
            label = printable_label(payload)
            suffix = f" label={label!r}" if label else ""
            interesting.append(
                f"{seconds:9.6f}  frame {frame:>5}  OUT-DATA for "
                f"{COMMAND_NAMES.get(opcode, f'0x{opcode:02x}')} "
                f"({len(payload)} bytes; expected {expected}){suffix}"
            )
            if opcode == 0x24:
                decoded = decode_set_window(payload)
                if decoded:
                    interesting.append(f"{'':9}  {'':>5}  {decoded}")
            pending_out = None
            continue

        if endpoint == IN_ENDPOINT:
            if len(payload) == 13 and payload[0] == STATUS_FRAME_CODE:
                status_counts[payload[9]] += 1
                if active_read is not None:
                    completed_reads.append(
                        (active_read[0], active_read[1], active_read[2], active_read[3], payload[9])
                    )
                    if session is not None:
                        if active_read[1] == 0x00:
                            session["image_reads"] += 1
                            session["image_bytes"] += active_read[2]
                            session["statuses"][payload[9]] += 1
                    active_read = None
            elif active_read is not None:
                if (
                    active_read[0] == 0x0018
                    and active_read[1] == 0x80
                    and active_read[2] == 0
                    and len(payload) >= 16
                ):
                    pixel_size_reports.append(
                        (u32be(payload, 0), u32be(payload, 4), u32be(payload, 8), u32be(payload, 12))
                    )
                    if session is not None:
                        session["pixel_sizes"].append(pixel_size_reports[-1])
                active_read[2] += len(payload)
                active_read[3] += 1
            else:
                non_read_input_bytes += len(payload)

    if active_read is not None:
        completed_reads.append((active_read[0], active_read[1], active_read[2], active_read[3], None))
        if session is not None and active_read[1] == 0x00:
            session["image_reads"] += 1
            session["image_bytes"] += active_read[2]
            session["statuses"][None] += 1
    if session is not None:
        scan_sessions.append(session)

    title = pathlib.Path(capture).name
    print(f"Capture: {title}")
    if first_time is None:
        print("No matching scan-engine bulk payloads found.")
        return 1
    print(f"Duration represented: {last_time - first_time:.3f} s")
    print("Privacy: bulk-IN payload contents are never emitted.")
    print()
    print("Control timeline")
    for item in interesting:
        print(item)
    print()
    print("Summary")
    for opcode, count in sorted(command_counts.items()):
        print(f"  {COMMAND_NAMES.get(opcode, f'UNKNOWN 0x{opcode:02x}')}: {count}")
    print(f"  GET_HW_STATUS polls: {status_polls}")
    if image_read_fields:
        fields = ", ".join(
            f"0x{value:06x} ({value}) × {count}"
            for value, count in sorted(image_read_fields.items())
        )
        print(f"  READ (10) requests: {image_reads} (CDB allocation lengths: {fields} bytes)")
    else:
        print(f"  READ (10) requests: {image_reads}")
    if completed_reads:
        read_bytes = [item[2] for item in completed_reads]
        fragments = [item[3] for item in completed_reads]
        common_sizes = ", ".join(
            f"{size} × {count}"
            for size, count in collections.Counter(read_bytes).most_common(4)
        )
        read_statuses = collections.Counter(item[4] for item in completed_reads)
        status_summary = ", ".join(
            f"{('none' if code is None else f'0x{code:02x}')} × {count}"
            for code, count in sorted(read_statuses.items(), key=lambda item: -1 if item[0] is None else item[0])
        )
        print(
            "  READ (10) data phases: "
            f"{len(completed_reads)} completed; {sum(read_bytes)} aggregate bytes; "
            f"per phase {min(read_bytes)}..{max(read_bytes)} bytes in "
            f"{min(fragments)}..{max(fragments)} USB payloads"
        )
        print(f"  most common READ data lengths: {common_sizes}")
        print(f"  READ completion status byte 9: {status_summary}")
    if pixel_size_reports:
        reports = ", ".join(
            f"{pixels_x}×{pixels_y} pixels; paper {paper_x}×{paper_y}"
            for pixels_x, pixels_y, paper_x, paper_y in sorted(set(pixel_size_reports))
        )
        print(f"  pixel-size metadata (READ datatype 0x80): {reports}")
    if scan_sessions:
        print("  scan sessions:")
        for index, item in enumerate(scan_sessions, start=1):
            statuses = ", ".join(
                f"{('none' if code is None else f'0x{code:02x}')} × {count}"
                for code, count in sorted(item["statuses"].items(), key=lambda pair: -1 if pair[0] is None else pair[0])
            ) or "none"
            metadata = "; ".join(
                f"{width}×{height}" for width, height, _, _ in sorted(set(item["pixel_sizes"]))
            ) or "not observed"
            rgb8_expectation = ""
            if item["pixel_sizes"]:
                width, height, _, _ = item["pixel_sizes"][-1]
                expected_bytes = width * height * 3
                percent = 100.0 * item["image_bytes"] / expected_bytes
                rgb8_expectation = (
                    f"; RGB8-frame comparison {item['image_bytes']}/{expected_bytes} bytes ({percent:.1f}%)"
                )
            print(
                f"    {index}: START frame {item['frame']} at {item['start']:.6f}; "
                f"{item['image_reads']} image reads, {item['image_bytes']} bytes; "
                f"completion {statuses}; pixel metadata {metadata}{rgb8_expectation}"
            )
    print(f"  other bulk-IN non-status bytes observed: {non_read_input_bytes}")
    if status_counts:
        statuses = ", ".join(f"0x{code:02x} × {count}" for code, count in sorted(status_counts.items()))
        print(f"  transport status byte 9: {statuses}")
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", type=pathlib.Path, help="USBPcap pcap/pcapng file")
    parser.add_argument(
        "--device-address",
        type=lambda value: int(value, 0),
        default=2,
        help="USB address of 04c5:128e in this capture (default: 2)",
    )
    args = parser.parse_args()
    if not args.capture.is_file():
        parser.error(f"not a file: {args.capture}")
    try:
        return render(args.capture, parse_rows(run_tshark(args.capture, args.device_address)))
    except (RuntimeError, subprocess.CalledProcessError) as error:
        print(f"sv600 trace decoding failed: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
