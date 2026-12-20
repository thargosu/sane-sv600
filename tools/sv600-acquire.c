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

#include "sv600/scan_plan.h"
#include "sv600/transport.h"
#include "sv600/usb.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define SV600_BULK_OUT_ENDPOINT 0x02u
#define SV600_BULK_IN_ENDPOINT 0x81u
#define SV600_TIMEOUT_MS 30000u
#define SV600_IMAGE_READ_SIZE 484764u
#define SV600_MAX_IMAGE_READS 512u

static void
usage(const char *program)
{
  fprintf(stderr, "Usage: %s --dry-run\n       %s --execute [--wait-start] --output PATH\n",
          program, program);
  fputs("\n--dry-run performs no USB I/O. --execute runs one observed A3/Auto "
        "300-dpi acquisition straight away; with --wait-start it first waits "
        "for the physical START button. It never "
        "sends STOP, power, reset, or firmware commands. The physical STOP button "
        "ends the image-read loop. PATH must not already exist; raw, unprocessed "
        "bytes are written with mode 0600.\n", stderr);
}

static libusb_device *
find_scanner(libusb_context *context)
{
  libusb_device **devices = NULL;
  libusb_device *scanner = NULL;
  ssize_t count = libusb_get_device_list(context, &devices);
  ssize_t index;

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

static int
transfer_exact(libusb_device_handle *handle, unsigned char endpoint,
               uint8_t *bytes, size_t size)
{
  int transferred = 0;
  int status;

  if (size > INT32_MAX)
    return LIBUSB_ERROR_INVALID_PARAM;
  status = libusb_bulk_transfer(handle, endpoint, bytes, (int)size,
                                &transferred, SV600_TIMEOUT_MS);
  if (status != LIBUSB_SUCCESS)
    return status;
  return transferred == (int)size ? LIBUSB_SUCCESS : LIBUSB_ERROR_IO;
}

static int
send_step(libusb_device_handle *handle, const struct sv600_scan_plan_step *step,
          uint8_t *transport_status)
{
  uint8_t frame[SV600_COMMAND_FRAME_SIZE];
  uint8_t status_frame[SV600_STATUS_FRAME_SIZE];
  int status;

  if (!transport_status)
    return LIBUSB_ERROR_INVALID_PARAM;
  *transport_status = 0xff;
  if (!sv600_build_command_frame(frame, step->cdb, step->cdb_size))
    return LIBUSB_ERROR_INVALID_PARAM;
  status = transfer_exact(handle, SV600_BULK_OUT_ENDPOINT, frame, sizeof(frame));
  if (status != LIBUSB_SUCCESS)
    return status;
  if (step->payload_size) {
    status = transfer_exact(handle, SV600_BULK_OUT_ENDPOINT,
                            (uint8_t *)step->payload, step->payload_size);
    if (status != LIBUSB_SUCCESS)
      return status;
  }
  status = transfer_exact(handle, SV600_BULK_IN_ENDPOINT, status_frame,
                          sizeof(status_frame));
  if (status != LIBUSB_SUCCESS)
    return status;
  *transport_status = status_frame[SV600_STATUS_OFFSET];
  return *transport_status == 0
    ? LIBUSB_SUCCESS : LIBUSB_ERROR_IO;
}

static int
wait_for_start(libusb_device_handle *handle)
{
  fputs("Waiting for the physical START button (Ctrl-C cancels before scan setup)...\n",
        stdout);
  for (;;) {
    struct sv600_hardware_status hardware_status;
    uint8_t status_frame[SV600_STATUS_FRAME_SIZE];
    int status = sv600_read_hardware_status(handle, &hardware_status,
                                            status_frame);

    if (status != LIBUSB_SUCCESS)
      return status;
    if (hardware_status.scan_switch_pressed)
      return LIBUSB_SUCCESS;
    (void)poll(NULL, 0, 200);
  }
}

/* These timing/status checkpoints are present in every Windows capture. */
static int
status_checkpoint(libusb_device_handle *handle, int pre_delay_ms,
                  int post_delay_ms)
{
  struct sv600_hardware_status hardware_status;
  uint8_t status_frame[SV600_STATUS_FRAME_SIZE];
  int status;

  (void)poll(NULL, 0, pre_delay_ms);
  status = sv600_read_hardware_status(handle, &hardware_status, status_frame);
  if (status != LIBUSB_SUCCESS)
    return status;
  printf("Hardware-status checkpoint: scan-switch=%s\n",
         hardware_status.scan_switch_pressed ? "pressed" : "released");
  fflush(stdout);
  (void)poll(NULL, 0, post_delay_ms);
  return LIBUSB_SUCCESS;
}

static int
wait_for_image_ready(libusb_device_handle *handle)
{
  uint8_t cdb[10];
  uint8_t frame[SV600_COMMAND_FRAME_SIZE];
  uint8_t status_frame[SV600_STATUS_FRAME_SIZE];
  unsigned int attempts;
  uint8_t previous_transport_status = 0xff;

  sv600_build_image_ready_poll_cdb(cdb);
  if (!sv600_build_command_frame(frame, cdb, sizeof(cdb)))
    return LIBUSB_ERROR_OTHER;
  puts("Waiting for scanner image readiness...");
  fflush(stdout);
  for (attempts = 0; attempts < 120; attempts++) {
    int status = transfer_exact(handle, SV600_BULK_OUT_ENDPOINT, frame,
                                sizeof(frame));
    if (status != LIBUSB_SUCCESS) {
      fprintf(stderr, "Readiness poll %u command failed: %s\n", attempts + 1,
              libusb_error_name(status));
      return status;
    }
    status = transfer_exact(handle, SV600_BULK_IN_ENDPOINT, status_frame,
                            sizeof(status_frame));
    if (status != LIBUSB_SUCCESS) {
      fprintf(stderr, "Readiness poll %u status read failed: %s\n", attempts + 1,
              libusb_error_name(status));
      return status;
    }
    if (status_frame[SV600_STATUS_OFFSET] != previous_transport_status) {
      printf("Readiness poll %u: transport-status=0x%02x\n", attempts + 1,
             status_frame[SV600_STATUS_OFFSET]);
      fflush(stdout);
      previous_transport_status = status_frame[SV600_STATUS_OFFSET];
    }
    if (status_frame[SV600_STATUS_OFFSET] == 0)
      return LIBUSB_SUCCESS;
    if (status_frame[SV600_STATUS_OFFSET] != 0x08) {
      fprintf(stderr, "Readiness poll %u returned unexpected transport status 0x%02x\n",
              attempts + 1, status_frame[SV600_STATUS_OFFSET]);
      return LIBUSB_ERROR_IO;
    }
    (void)poll(NULL, 0, 50);
  }
  return LIBUSB_ERROR_TIMEOUT;
}

/* Standard read-only follow-up after the scanner returns status 0x02. */
static int
read_request_sense(libusb_device_handle *handle, uint8_t reply[18])
{
  static const uint8_t cdb[] = {0x03, 0, 0, 0, 0x12, 0};
  uint8_t frame[SV600_COMMAND_FRAME_SIZE];
  uint8_t status_frame[SV600_STATUS_FRAME_SIZE];
  int transferred = 0;
  int status;

  if (!sv600_build_command_frame(frame, cdb, sizeof(cdb)))
    return LIBUSB_ERROR_OTHER;
  status = transfer_exact(handle, SV600_BULK_OUT_ENDPOINT, frame, sizeof(frame));
  if (status == LIBUSB_SUCCESS)
    status = libusb_bulk_transfer(handle, SV600_BULK_IN_ENDPOINT, reply, 18,
                                  &transferred, SV600_TIMEOUT_MS);
  if (status == LIBUSB_SUCCESS && transferred != 18)
    status = LIBUSB_ERROR_IO;
  if (status == LIBUSB_SUCCESS)
    status = transfer_exact(handle, SV600_BULK_IN_ENDPOINT, status_frame,
                            sizeof(status_frame));
  if (status != LIBUSB_SUCCESS)
    return status;
  return status_frame[SV600_STATUS_OFFSET] == 0
    ? LIBUSB_SUCCESS : LIBUSB_ERROR_IO;
}

static void
print_sense(const uint8_t reply[18])
{
  printf("REQUEST SENSE: response=0x%02x, sense-key=0x%02x, ASC/ASCQ=0x%02x/0x%02x\n",
         reply[0] & 0x7f, reply[2] & 0x0f, reply[12], reply[13]);
}

static int
write_all(int fd, const uint8_t *bytes, size_t size)
{
  while (size) {
    ssize_t written = write(fd, bytes, size);
    if (written < 0) {
      if (errno == EINTR)
        continue;
      return -1;
    }
    bytes += (size_t)written;
    size -= (size_t)written;
  }
  return 0;
}

/* Retains one scanner image block and returns its separate transport status. */
static int
read_image_block(libusb_device_handle *handle, int output_fd,
                 size_t *bytes_written, size_t *block_bytes,
                 uint8_t *transport_status)
{
  static const uint8_t cdb[] = {0x28, 0, 0, 0, 0, 0, 0x07, 0x65, 0x9c, 0};
  uint8_t frame[SV600_COMMAND_FRAME_SIZE];
  uint8_t status_frame[SV600_STATUS_FRAME_SIZE];
  uint8_t *buffer;
  int transferred = 0;
  int write_errno = 0;
  int status;

  if (!block_bytes || !transport_status)
    return LIBUSB_ERROR_INVALID_PARAM;
  *block_bytes = 0;
  *transport_status = 0xff;
  buffer = malloc(SV600_IMAGE_READ_SIZE);
  if (!buffer)
    return LIBUSB_ERROR_NO_MEM;
  if (!sv600_build_command_frame(frame, cdb, sizeof(cdb))) {
    free(buffer);
    return LIBUSB_ERROR_OTHER;
  }
  status = transfer_exact(handle, SV600_BULK_OUT_ENDPOINT, frame, sizeof(frame));
  if (status == LIBUSB_SUCCESS)
    status = libusb_bulk_transfer(handle, SV600_BULK_IN_ENDPOINT, buffer,
                                  SV600_IMAGE_READ_SIZE, &transferred,
                                  SV600_TIMEOUT_MS);
  if (status != LIBUSB_SUCCESS)
    fprintf(stderr, "READ(10) data transfer failed: %s (received %d bytes)\n",
            libusb_error_name(status), transferred);
  if (status == LIBUSB_SUCCESS && transferred > 0
      && write_all(output_fd, buffer, (size_t)transferred) != 0)
    write_errno = errno;
  if (status == LIBUSB_SUCCESS && !write_errno) {
    *bytes_written += (size_t)transferred;
    *block_bytes = (size_t)transferred;
  }
  /* Collect the completion status even when the disk write failed, so no
   * stale reply is left queued on the bulk-in endpoint. */
  if (status == LIBUSB_SUCCESS) {
    status = transfer_exact(handle, SV600_BULK_IN_ENDPOINT, status_frame,
                            sizeof(status_frame));
    if (status != LIBUSB_SUCCESS)
      fprintf(stderr, "READ(10) completion-status transfer failed: %s\n",
              libusb_error_name(status));
  }
  free(buffer);
  if (write_errno) {
    fprintf(stderr, "Cannot write image data: %s\n", strerror(write_errno));
    return LIBUSB_ERROR_IO;
  }
  if (status != LIBUSB_SUCCESS)
    return status;
  *transport_status = status_frame[SV600_STATUS_OFFSET];
  return LIBUSB_SUCCESS;
}

static int
read_pixel_size(libusb_device_handle *handle, uint32_t *width, uint32_t *height)
{
  static const uint8_t cdb[] = {0x28, 0, 0x80, 0, 0, 0, 0, 0, 0x18, 0};
  uint8_t frame[SV600_COMMAND_FRAME_SIZE];
  uint8_t reply[24];
  uint8_t status_frame[SV600_STATUS_FRAME_SIZE];
  int transferred = 0;
  int status;

  if (!sv600_build_command_frame(frame, cdb, sizeof(cdb)))
    return LIBUSB_ERROR_OTHER;
  status = transfer_exact(handle, SV600_BULK_OUT_ENDPOINT, frame, sizeof(frame));
  if (status == LIBUSB_SUCCESS)
    status = libusb_bulk_transfer(handle, SV600_BULK_IN_ENDPOINT, reply,
                                  sizeof(reply), &transferred, SV600_TIMEOUT_MS);
  if (status == LIBUSB_SUCCESS && transferred != (int)sizeof(reply))
    status = LIBUSB_ERROR_IO;
  if (status == LIBUSB_SUCCESS)
    status = transfer_exact(handle, SV600_BULK_IN_ENDPOINT, status_frame,
                            sizeof(status_frame));
  if (status != LIBUSB_SUCCESS)
    return status;
  if (status_frame[SV600_STATUS_OFFSET] != 0)
    return LIBUSB_ERROR_IO;
  *width = ((uint32_t)reply[0] << 24) | ((uint32_t)reply[1] << 16)
    | ((uint32_t)reply[2] << 8) | reply[3];
  *height = ((uint32_t)reply[4] << 24) | ((uint32_t)reply[5] << 16)
    | ((uint32_t)reply[6] << 8) | reply[7];
  return LIBUSB_SUCCESS;
}

/* The Windows trace issues this read-only transaction after terminal 0x02. */
static int
read_terminal_sense(libusb_device_handle *handle)
{
  uint8_t reply[18];
  int status;

  status = read_request_sense(handle, reply);
  if (status == LIBUSB_SUCCESS)
    print_sense(reply);
  return status;
}

/* Partial scan data is kept for diagnosis; an untouched output is not. */
static void
remove_if_empty(const char *path)
{
  struct stat info;

  if (stat(path, &info) == 0 && S_ISREG(info.st_mode) && info.st_size == 0)
    (void)unlink(path);
}

static int
acquire(libusb_device_handle *handle, int output_fd, const char *output_path,
        int wait_start)
{
  struct sv600_scan_plan plan;
  size_t total_bytes = 0;
  unsigned int read_index;
  int terminal_seen = 0;
  int status = LIBUSB_SUCCESS;
  uint32_t width = 0;
  uint32_t height = 0;

  if (wait_start) {
    status = wait_for_start(handle);
    if (status != LIBUSB_SUCCESS)
      return status;
  }
  puts("Scanning...");
  fflush(stdout);
  if (!sv600_build_a3_300_scan_plan(&plan))
    status = LIBUSB_ERROR_OTHER;
  for (read_index = 0; status == LIBUSB_SUCCESS && read_index < plan.step_count;
       read_index++) {
    uint8_t transport_status = 0xff;

    printf("Running step %u/%zu: %s\n", read_index + 1, plan.step_count,
           plan.steps[read_index].name);
    fflush(stdout);
    status = send_step(handle, &plan.steps[read_index], &transport_status);
    if (status != LIBUSB_SUCCESS)
      fprintf(stderr, "Step %u (%s) failed: %s; transport status=0x%02x\n",
              read_index + 1, plan.steps[read_index].name,
              libusb_error_name(status), transport_status);
    if (status != LIBUSB_SUCCESS)
      break;

    /* Captured sequence: first mode select, then 150 ms + GHS + 600 ms. */
    if (read_index == 0)
      status = status_checkpoint(handle, 150, 600);
    /* Captured sequence: SET SCAN MODE, then 20 ms + GHS. */
    else if (read_index == 2)
      status = status_checkpoint(handle, 20, 0);
    /* Captured sequence: SET SCAN (1), a 60 ms settle, mode select, GHS. */
    else if (read_index == 3)
      (void)poll(NULL, 0, 60);
    else if (read_index == 4)
      status = status_checkpoint(handle, 8, 0);
    if (status != LIBUSB_SUCCESS)
      fprintf(stderr, "Hardware-status checkpoint failed: %s\n",
              libusb_error_name(status));
  }
  if (status == LIBUSB_SUCCESS)
    status = wait_for_image_ready(handle);
  if (status == LIBUSB_ERROR_IO) {
    uint8_t sense[18];

    /* This is safe metadata and mirrors the Windows terminal-condition flow. */
    if (read_request_sense(handle, sense) == LIBUSB_SUCCESS)
      print_sense(sense);
  }
  if (status == LIBUSB_SUCCESS) {
    puts("Reading image data...");
    fflush(stdout);
  }
  for (read_index = 0; status == LIBUSB_SUCCESS && read_index < SV600_MAX_IMAGE_READS;
       read_index++) {
    size_t block_bytes = 0;
    uint8_t transport_status = 0xff;
    int read_status = read_image_block(handle, output_fd, &total_bytes,
                                       &block_bytes, &transport_status);

    if (read_status != LIBUSB_SUCCESS) {
      fprintf(stderr, "READ(10) block %u failed: %s\n", read_index + 1,
              libusb_error_name(read_status));
      status = read_status;
      break;
    }
    if (read_index == 0 || block_bytes != SV600_IMAGE_READ_SIZE
        || transport_status != 0)
      printf("READ(10) block %u: %zu bytes, transport-status=0x%02x\n",
             read_index + 1, block_bytes, transport_status);
    if (transport_status == 0x02) {
      terminal_seen = 1;
      break;
    }
    if (transport_status != 0) {
      status = LIBUSB_ERROR_IO;
      break;
    }
  }
  if (status == LIBUSB_SUCCESS && !terminal_seen)
    status = LIBUSB_ERROR_TIMEOUT;
  if (status == LIBUSB_SUCCESS)
    status = read_terminal_sense(handle);
  if (status == LIBUSB_SUCCESS)
    status = read_pixel_size(handle, &width, &height);
  if (status == LIBUSB_SUCCESS)
    printf("Read %zu raw bytes for %s; scanner metadata: %ux%u pixels.\n",
           total_bytes, output_path, width, height);
  else
    fprintf(stderr, "Acquisition stopped after %zu raw bytes%s%s.\n", total_bytes,
            total_bytes ? "; output retained at " : "; empty output removed",
            total_bytes ? output_path : "");
  return status;
}

int
main(int argc, char **argv)
{
  const char *output_path = NULL;
  int output_fd = -1;
  libusb_context *context = NULL;
  libusb_device *scanner = NULL;
  libusb_device_handle *handle = NULL;
  int claimed = 0;
  int wait_start = 0;
  int status;

  if (argc == 2 && strcmp(argv[1], "--dry-run") == 0) {
    puts("Dry run: no USB device is opened. Review the plan with sv600-scan-plan.");
    return 0;
  }
  if (argc == 5 && strcmp(argv[2], "--wait-start") == 0) {
    wait_start = 1;
    argv[2] = argv[3];
    argv[3] = argv[4];
    argc = 4;
  }
  if (argc != 4 || strcmp(argv[1], "--execute") != 0
      || strcmp(argv[2], "--output") != 0 || argv[3][0] == '\0') {
    usage(argv[0]);
    return 2;
  }
  output_path = argv[3];
  /* Create the output before touching USB, so an unusable path is reported
   * before the user presses START. */
  output_fd = open(output_path, O_WRONLY | O_CREAT | O_EXCL, 0600);
  if (output_fd < 0) {
    fprintf(stderr, "Cannot create new output %s: %s\n", output_path,
            strerror(errno));
    return 1;
  }
  status = libusb_init(&context);
  if (status != LIBUSB_SUCCESS) {
    context = NULL;
    goto out;
  }
  scanner = find_scanner(context);
  if (!scanner) {
    fputs("ScanSnap SV600 scan engine (04c5:128e) not found\n", stderr);
    status = LIBUSB_ERROR_NO_DEVICE;
    goto out;
  }
  status = libusb_open(scanner, &handle);
  if (status == LIBUSB_SUCCESS) {
    status = libusb_claim_interface(handle, 0);
    claimed = status == LIBUSB_SUCCESS;
  }
  if (status == LIBUSB_SUCCESS)
    status = acquire(handle, output_fd, output_path, wait_start);

out:
  if (claimed)
    (void)libusb_release_interface(handle, 0);
  if (handle)
    libusb_close(handle);
  if (scanner)
    libusb_unref_device(scanner);
  if (context)
    libusb_exit(context);
  /* main owns the output descriptor; a failed close may mean lost data. */
  if (close(output_fd) != 0 && status == LIBUSB_SUCCESS) {
    fprintf(stderr, "Cannot write %s: %s\n", output_path, strerror(errno));
    status = LIBUSB_ERROR_IO;
  }
  if (status != LIBUSB_SUCCESS) {
    remove_if_empty(output_path);
    fprintf(stderr, "sv600-acquire failed: %s\n", libusb_error_name(status));
    return 1;
  }
  return 0;
}
