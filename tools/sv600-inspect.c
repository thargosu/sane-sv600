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

#include "sv600/usb.h"

#include <stdio.h>

int
main(void)
{
  libusb_context *context = NULL;
  int status = libusb_init(&context);
  int matches;

  if (status != LIBUSB_SUCCESS) {
    fprintf(stderr, "libusb initialization failed: %s\n",
            libusb_error_name(status));
    return 1;
  }

  matches = sv600_print_attached_devices(context, stdout);
  libusb_exit(context);
  if (matches < 0) {
    fprintf(stderr, "enumeration failed: %s\n", libusb_error_name(matches));
    return 1;
  }
  if (matches == 0) {
    fprintf(stderr, "no ScanSnap SV600 USB functions found\n");
    return 2;
  }
  return 0;
}
