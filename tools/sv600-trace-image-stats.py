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
"""Measure SV600 image-transfer structure without emitting image pixels.

The tool reads a USBPcap capture through the timeline decoder and reports only
aggregate statistics for READ (10) image-data responses: byte count, entropy,
zero ratio, and mean/standard deviation for each position modulo three. It
does not write an image or print any image bytes.
"""

import argparse
import collections
import importlib.util
import math
import pathlib
import sys

try:
    import numpy as np
except ImportError as error:
    print("sv600 image statistics require python3-numpy", file=sys.stderr)
    raise SystemExit(2) from error


def load_timeline_module():
    path = pathlib.Path(__file__).with_name("sv600-trace-timeline.py")
    spec = importlib.util.spec_from_file_location("sv600_trace_timeline", path)
    if spec is None or spec.loader is None:
        raise RuntimeError(f"cannot load {path}")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class SessionStatistics:
    def __init__(self, frame, seconds):
        self.frame = frame
        self.seconds = seconds
        self.bytes = 0
        self.histogram = collections.Counter()
        self.count = np.zeros(3, dtype=np.int64)
        self.sums = np.zeros(3, dtype=np.float64)
        self.squares = np.zeros(3, dtype=np.float64)

    def add(self, payload):
        values = np.frombuffer(payload, dtype=np.uint8)
        offset = self.bytes % 3
        for channel in range(3):
            start = (channel - offset) % 3
            samples = values[start::3].astype(np.float64)
            self.count[channel] += samples.size
            self.sums[channel] += samples.sum()
            self.squares[channel] += np.dot(samples, samples)
        self.histogram.update(payload)
        self.bytes += len(payload)

    def render(self, index):
        if not self.bytes:
            return (
                f"  session {index}: START frame {self.frame} at {self.seconds:.6f}; "
                "no image-data bytes"
            )
        means = self.sums / self.count
        variance = self.squares / self.count - means * means
        stddev = np.sqrt(np.maximum(variance, 0.0))
        entropy = -sum(
            (count / self.bytes) * math.log2(count / self.bytes)
            for count in self.histogram.values()
        )
        return (
            f"  session {index}: START frame {self.frame} at {self.seconds:.6f}; "
            f"{self.bytes} bytes; entropy {entropy:.4f} bits/byte; "
            f"zero {self.histogram[0] / self.bytes:.2%}; "
            f"modulo-3 mean {means.round(2).tolist()}; "
            f"stddev {stddev.round(2).tolist()}"
        )


def analyze(capture, address):
    timeline = load_timeline_module()
    sessions = []
    session = None
    active_image_read = False

    for frame, seconds, endpoint, payload in timeline.parse_rows(
        timeline.run_tshark(capture, address)
    ):
        if (
            endpoint == timeline.OUT_ENDPOINT
            and len(payload) >= timeline.COMMAND_CDB_OFFSET + 1
            and payload[0] == timeline.COMMAND_FRAME_CODE
        ):
            cdb = payload[timeline.COMMAND_CDB_OFFSET:]
            if cdb[0] == 0x1B:
                if session is not None:
                    sessions.append(session)
                session = SessionStatistics(frame, seconds)
                active_image_read = False
            elif cdb[0] == 0x28:
                active_image_read = cdb[2] == 0x00
            else:
                active_image_read = False
            continue

        if endpoint != timeline.IN_ENDPOINT or not active_image_read:
            continue
        if len(payload) == 13 and payload[0] == timeline.STATUS_FRAME_CODE:
            active_image_read = False
            continue
        if session is not None:
            session.add(payload)

    if session is not None:
        sessions.append(session)
    print(f"Capture: {pathlib.Path(capture).name}")
    print("Privacy: reports aggregate statistics only; no pixels are emitted or written.")
    if not sessions:
        print("No START SCAN sessions found.")
        return 1
    for index, item in enumerate(sessions, start=1):
        print(item.render(index))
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
        return analyze(args.capture, args.device_address)
    except RuntimeError as error:
        print(f"sv600 image statistics failed: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
