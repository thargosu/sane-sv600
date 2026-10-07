#include "sv600/transport.h"
#include "sv600/usb.h"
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

static libusb_device *
find_scanner(libusb_context *context)
{
  libusb_device **devices = NULL;
  libusb_device *scanner = NULL;
  ssize_t count;
  ssize_t index;

  count = libusb_get_device_list(context, &devices);
  if (count < 0)
    return NULL;
  for (index = 0; index < count; index++) {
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
  uint8_t reply[204];
  uint8_t status_frame[SV600_STATUS_FRAME_SIZE];
  libusb_context *context = NULL;
  libusb_device *scanner;
  libusb_device_handle *handle = NULL;
  size_t reply_size = 0;
  size_t index;
  struct sv600_vpd_summary summary;
  int claimed = 0;
  int status;

  if (argc != 2 || strcmp(argv[1], "--execute") != 0) {
    usage(argv[0]);
    return 2;
  }
  status = libusb_init(&context);
  if (status != LIBUSB_SUCCESS)
    return 1;
  scanner = find_scanner(context);
  if (!scanner) {
    fputs("ScanSnap SV600 scan engine (04c5:128e) not found\n", stderr);
    libusb_exit(context);
    return 1;
  }
  status = libusb_open(scanner, &handle);
  if (status == LIBUSB_SUCCESS) {
    status = libusb_claim_interface(handle, 0);
    claimed = status == LIBUSB_SUCCESS;
  }
  if (status == LIBUSB_SUCCESS)
    status = sv600_read_inquiry(handle, true, 0xf0, reply, sizeof(reply),
                                 &reply_size, status_frame);
  if (handle) {
    if (claimed)
      (void)libusb_release_interface(handle, 0);
    libusb_close(handle);
  }
  libusb_unref_device(scanner);
  libusb_exit(context);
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
