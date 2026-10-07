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
