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

#include <stdio.h>
#include <string.h>

static void
usage(const char *program)
{
  fprintf(stderr, "Usage: %s --execute\n", program);
  fputs("\nSends exactly one standard, read-only SCSI INQUIRY to 04c5:128e.\n"
        "Without --execute no device is opened or claimed.\n", stderr);
}

int
main(int argc, char **argv)
{
  struct sv600_device device;
  struct sv600_inquiry_identity identity;
  uint8_t status_frame[SV600_STATUS_FRAME_SIZE];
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
  status = sv600_read_standard_inquiry(device.handle, &identity, status_frame);
  sv600_device_close(&device);
  if (status != LIBUSB_SUCCESS) {
    fprintf(stderr, "INQUIRY failed: %s\n", libusb_error_name(status));
    return 1;
  }

  printf("peripheral-type=%u vendor=%s product=%s revision=%s\n",
         identity.peripheral_device_type, identity.vendor, identity.product,
         identity.revision);
  printf("transport-status=%02x (frame code=%02x)\n",
         status_frame[SV600_STATUS_OFFSET], status_frame[0]);
  return 0;
}
