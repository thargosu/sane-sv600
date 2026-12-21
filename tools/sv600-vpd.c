/*
 * sane-sv600: open Linux support for the ScanSnap SV600 overhead scanner
 * Copyright (C) 2026 ThArGos
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 * Additional permission under GNU GPL version 3 section 7
 *
 * As a special exception, the copyright holders of sane-sv600 give
 * permission for additional uses of this program, modelled on the SANE
 * exception.  If you link this program's library code with other files
 * to produce an executable, such as a SANE front end that loads it as a
 * backend, this does not by itself cause the resulting executable to be
 * covered by the GNU General Public License.  Your use of that
 * executable is in no way restricted on account of linking this library
 * code into it.
 *
 * This exception does not, however, invalidate any other reasons why
 * the executable file might be covered by the GNU General Public
 * License.
 *
 * If you modify this program, you may extend this exception to your
 * version of it, but you are not obliged to do so.  If you do not wish
 * to do so, delete this exception statement from your version.
 */

#include "sv600/device.h"
#include "sv600/transport.h"
#include "sv600/vpd.h"

#include <stdio.h>
#include <string.h>

static void
usage(const char *program)
{
  fprintf(stderr, "Usage: %s --execute\n", program);
  fputs("\nSends one read-only SCSI INQUIRY EVPD page 0xf0 to 04c5:128e.\n"
        "Without --execute no device is opened or claimed.\n", stderr);
}

int
main(int argc, char **argv)
{
  uint8_t reply[204];
  uint8_t status_frame[SV600_STATUS_FRAME_SIZE];
  struct sv600_device device;
  size_t reply_size = 0;
  size_t index;
  struct sv600_vpd_summary summary;
  int status;

  if (argc != 2 || strcmp(argv[1], "--execute") != 0) {
    usage(argv[0]);
    return 2;
  }
  status = sv600_device_open(&device);
  if (status != LIBUSB_SUCCESS) {
    fprintf(stderr, "%s\n", sv600_device_open_error(status));
    return 1;
  }
  status = sv600_read_inquiry(device.handle, true, 0xf0, reply, sizeof(reply),
                              &reply_size, status_frame);
  sv600_device_close(&device);
  if (status != LIBUSB_SUCCESS) {
    fprintf(stderr, "VPD inquiry failed: %s\n", libusb_error_name(status));
    return 1;
  }

  printf("bytes=%zu transport-status=%02x frame-code=%02x\n", reply_size,
         status_frame[SV600_STATUS_OFFSET], status_frame[0]);
  for (index = 0; index < reply_size; index++)
    printf("%02x%s", reply[index], (index + 1) % 16 == 0 ? "\n" : " ");
  if (reply_size % 16 != 0)
    putchar('\n');
  if (!sv600_decode_vpd_f0(reply, reply_size, &summary)) {
    fputs("Unable to decode VPD page f0 summary\n", stderr);
    return 1;
  }
  printf("advertised-payload-bytes=%u basic-dpi=%ux%u "
         "min-dpi=%ux%u max-dpi=%ux%u standard-300=%s\n",
         summary.advertised_payload_length, summary.basic_x_resolution,
         summary.basic_y_resolution, summary.minimum_x_resolution,
         summary.minimum_y_resolution, summary.maximum_x_resolution,
         summary.maximum_y_resolution, summary.standard_300_dpi ? "yes" : "no");
  printf("advertised-window=%ux%u buffer-bytes=%u color=%s flatbed=%s "
         "operator-panel=%s hardware-status=%s scan=%s\n",
         summary.maximum_window_width, summary.maximum_window_length,
         summary.buffer_bytes, summary.color ? "yes" : "no",
         summary.flatbed ? "yes" : "no", summary.operator_panel ? "yes" : "no",
         summary.advertised_hardware_status ? "yes" : "no",
         summary.advertised_scan ? "yes" : "no");
  return 0;
}
