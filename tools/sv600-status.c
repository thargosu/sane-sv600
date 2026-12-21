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

#include <poll.h>
#include <stdio.h>
#include <string.h>

static void
usage(const char *program)
{
  fprintf(stderr, "Usage: %s --execute [--watch]\n", program);
  fputs("\nReads only GET_HW_STATUS (0xc2). --watch polls every 200 ms and "
        "prints scan-switch changes. It never starts, stops, or configures a scan.\n",
        stderr);
}

int
main(int argc, char **argv)
{
  const int watch = argc == 3 && strcmp(argv[2], "--watch") == 0;
  struct sv600_device device;
  int last_switch = -1;
  int status;

  if ((argc != 2 && argc != 3) || strcmp(argv[1], "--execute") != 0
      || (argc == 3 && !watch)) {
    usage(argv[0]);
    return 2;
  }
  status = sv600_device_open(&device);
  if (status != LIBUSB_SUCCESS) {
    fprintf(stderr, "%s\n", sv600_device_open_error(status));
    return 1;
  }
  while (status == LIBUSB_SUCCESS) {
    struct sv600_hardware_status hardware_status;
    uint8_t status_frame[SV600_STATUS_FRAME_SIZE];

    status = sv600_read_hardware_status(device.handle, &hardware_status,
                                        status_frame);
    if (status != LIBUSB_SUCCESS)
      break;
    if (!watch || last_switch != (int)hardware_status.scan_switch_pressed) {
      printf("scan-switch=%s sleeping=%s lamp=%s function=%u error=%u\n",
             hardware_status.scan_switch_pressed ? "pressed" : "released",
             hardware_status.sleeping ? "yes" : "no",
             hardware_status.flatbed_lamp_on ? "on" : "off",
             hardware_status.function, hardware_status.error_code);
      fflush(stdout);
      last_switch = hardware_status.scan_switch_pressed;
    }
    if (!watch)
      break;
    (void)poll(NULL, 0, 200);
  }
  sv600_device_close(&device);
  if (status != LIBUSB_SUCCESS) {
    fprintf(stderr, "GET_HW_STATUS failed: %s\n", libusb_error_name(status));
    return 1;
  }
  return 0;
}
