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

#include <inttypes.h>

#define SV600_VENDOR_ID 0x04c5u
#define SV600_SCANNER_PRODUCT_ID 0x128eu
#define SV600_CAMERA_PRODUCT_ID 0x13bau

enum sv600_usb_function
sv600_usb_function_for(uint16_t vendor_id, uint16_t product_id)
{
  if (vendor_id != SV600_VENDOR_ID)
    return SV600_USB_UNKNOWN;
  if (product_id == SV600_SCANNER_PRODUCT_ID)
    return SV600_USB_SCAN_ENGINE;
  if (product_id == SV600_CAMERA_PRODUCT_ID)
    return SV600_USB_CAMERA;
  return SV600_USB_UNKNOWN;
}

const char *
sv600_usb_function_name(enum sv600_usb_function function)
{
  switch (function) {
  case SV600_USB_SCAN_ENGINE:
    return "scan engine";
  case SV600_USB_CAMERA:
    return "UVC camera";
  case SV600_USB_UNKNOWN:
  default:
    return "unknown";
  }
}

static bool
is_bulk_endpoint(const struct libusb_endpoint_descriptor *endpoint,
                 uint8_t direction)
{
  return (endpoint->bmAttributes & LIBUSB_TRANSFER_TYPE_MASK)
           == LIBUSB_TRANSFER_TYPE_BULK
      && (endpoint->bEndpointAddress & LIBUSB_ENDPOINT_DIR_MASK) == direction;
}

bool
sv600_find_scanner_transport(
  const struct libusb_config_descriptor *configuration,
  struct sv600_scanner_transport *transport)
{
  uint8_t interface_index;

  if (!configuration || !transport)
    return false;

  for (interface_index = 0; interface_index < configuration->bNumInterfaces;
       interface_index++) {
    const struct libusb_interface *interface =
      &configuration->interface[interface_index];
    int alternate_index;

    for (alternate_index = 0; alternate_index < interface->num_altsetting;
         alternate_index++) {
      const struct libusb_interface_descriptor *alternate =
        &interface->altsetting[alternate_index];
      const struct libusb_endpoint_descriptor *in_endpoint = NULL;
      const struct libusb_endpoint_descriptor *out_endpoint = NULL;
      uint8_t endpoint_index;

      if (alternate->bInterfaceClass != LIBUSB_CLASS_VENDOR_SPEC
          || alternate->bInterfaceSubClass != 0xff
          || alternate->bInterfaceProtocol != 0xff)
        continue;

      for (endpoint_index = 0; endpoint_index < alternate->bNumEndpoints;
           endpoint_index++) {
        const struct libusb_endpoint_descriptor *endpoint =
          &alternate->endpoint[endpoint_index];
        if (is_bulk_endpoint(endpoint, LIBUSB_ENDPOINT_IN))
          in_endpoint = endpoint;
        else if (is_bulk_endpoint(endpoint, LIBUSB_ENDPOINT_OUT))
          out_endpoint = endpoint;
      }

      if (in_endpoint && out_endpoint) {
        transport->interface_number = alternate->bInterfaceNumber;
        transport->bulk_in_endpoint = in_endpoint->bEndpointAddress;
        transport->bulk_out_endpoint = out_endpoint->bEndpointAddress;
        transport->bulk_in_packet_size = in_endpoint->wMaxPacketSize;
        transport->bulk_out_packet_size = out_endpoint->wMaxPacketSize;
        return true;
      }
    }
  }
  return false;
}

int
sv600_print_attached_devices(libusb_context *context, FILE *output)
{
  libusb_device **devices = NULL;
  ssize_t device_count;
  ssize_t index;
  int matches = 0;

  if (!context || !output)
    return LIBUSB_ERROR_INVALID_PARAM;

  device_count = libusb_get_device_list(context, &devices);
  if (device_count < 0)
    return (int)device_count;

  for (index = 0; index < device_count; index++) {
    struct libusb_device_descriptor descriptor;
    enum sv600_usb_function function;
    int status = libusb_get_device_descriptor(devices[index], &descriptor);

    if (status != LIBUSB_SUCCESS)
      continue;
    function = sv600_usb_function_for(descriptor.idVendor,
                                      descriptor.idProduct);
    if (function == SV600_USB_UNKNOWN)
      continue;

    fprintf(output, "%03u:%03u %04" PRIx16 ":%04" PRIx16 " %s\n",
            libusb_get_bus_number(devices[index]),
            libusb_get_device_address(devices[index]), descriptor.idVendor,
            descriptor.idProduct, sv600_usb_function_name(function));

    if (function == SV600_USB_SCAN_ENGINE) {
      struct libusb_config_descriptor *configuration = NULL;
      struct sv600_scanner_transport transport;

      status = libusb_get_config_descriptor(devices[index], 0, &configuration);
      if (status == LIBUSB_SUCCESS
          && sv600_find_scanner_transport(configuration, &transport)) {
        fprintf(output,
                "  interface=%u bulk-out=0x%02x (%u bytes) "
                "bulk-in=0x%02x (%u bytes)\n",
                transport.interface_number, transport.bulk_out_endpoint,
                transport.bulk_out_packet_size, transport.bulk_in_endpoint,
                transport.bulk_in_packet_size);
      } else {
        fprintf(output, "  scanner transport descriptor unavailable (%s)\n",
                libusb_error_name(status));
      }
      libusb_free_config_descriptor(configuration);
    }
    matches++;
  }

  libusb_free_device_list(devices, 1);
  return matches;
}
