#include "sv600/transport.h"
#include "sv600/usb.h"

#include <stdio.h>
#include <string.h>

static void
usage(const char *program)
{
  fprintf(stderr, "Usage: %s --execute\n", program);
  fputs("\nSends exactly one standard, read-only SCSI INQUIRY to 04c5:128e.\n"
        "Without --execute no device is opened or claimed.\n", stderr);
}

static libusb_device *
find_scanner(libusb_context *context)
{
  libusb_device **devices = NULL;
  libusb_device *scanner = NULL;
  ssize_t device_count;
  ssize_t index;

  device_count = libusb_get_device_list(context, &devices);
  if (device_count < 0)
    return NULL;
  for (index = 0; index < device_count; index++) {
    struct libusb_device_descriptor descriptor;
    if (libusb_get_device_descriptor(devices[index], &descriptor)
        == LIBUSB_SUCCESS
        && sv600_usb_function_for(descriptor.idVendor, descriptor.idProduct)
             == SV600_USB_SCAN_ENGINE) {
      scanner = libusb_ref_device(devices[index]);
      break;
    }
  }
  libusb_free_device_list(devices, 1);
  return scanner;
}

int
main(int argc, char **argv)
{
  libusb_context *context = NULL;
  libusb_device *scanner;
  libusb_device_handle *handle = NULL;
  struct sv600_inquiry_identity identity;
  uint8_t status_frame[SV600_STATUS_FRAME_SIZE];
  int status;

  if (argc != 2 || strcmp(argv[1], "--execute") != 0) {
    usage(argv[0]);
    return 2;
  }

  status = libusb_init(&context);
  if (status != LIBUSB_SUCCESS) {
    fprintf(stderr, "libusb initialization failed: %s\n",
            libusb_error_name(status));
    return 1;
  }
  scanner = find_scanner(context);
  if (!scanner) {
    fputs("ScanSnap SV600 scan engine (04c5:128e) not found\n", stderr);
    libusb_exit(context);
    return 1;
  }
  status = libusb_open(scanner, &handle);
  if (status != LIBUSB_SUCCESS) {
    fprintf(stderr, "cannot open scanner: %s\n", libusb_error_name(status));
    libusb_unref_device(scanner);
    libusb_exit(context);
    return 1;
  }
  status = libusb_claim_interface(handle, 0);
  if (status != LIBUSB_SUCCESS) {
    fprintf(stderr, "cannot claim scanner interface 0: %s\n",
            libusb_error_name(status));
    libusb_close(handle);
    libusb_unref_device(scanner);
    libusb_exit(context);
    return 1;
  }

  status = sv600_read_standard_inquiry(handle, &identity, status_frame);
  (void)libusb_release_interface(handle, 0);
  libusb_close(handle);
  libusb_unref_device(scanner);
  libusb_exit(context);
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
