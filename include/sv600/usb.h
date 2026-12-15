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

#ifndef SV600_USB_H
#define SV600_USB_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include <libusb-1.0/libusb.h>

enum sv600_usb_function {
  SV600_USB_UNKNOWN = 0,
  SV600_USB_SCAN_ENGINE,
  SV600_USB_CAMERA,
};

struct sv600_scanner_transport {
  uint8_t interface_number;
  uint8_t bulk_in_endpoint;
  uint8_t bulk_out_endpoint;
  uint16_t bulk_in_packet_size;
  uint16_t bulk_out_packet_size;
};

enum sv600_usb_function sv600_usb_function_for(uint16_t vendor_id,
                                                uint16_t product_id);
const char *sv600_usb_function_name(enum sv600_usb_function function);

/*
 * Validate configuration metadata only. This never opens a libusb device,
 * claims an interface, changes a configuration, or submits a transfer.
 */
bool sv600_find_scanner_transport(
  const struct libusb_config_descriptor *configuration,
  struct sv600_scanner_transport *transport);

/* Enumerate cached libusb metadata. See the same no-I/O guarantee above. */
int sv600_print_attached_devices(libusb_context *context, FILE *output);

#endif
