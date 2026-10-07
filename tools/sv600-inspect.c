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
