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
#include "sv600/scan_plan.h"
#include "sv600/transport.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define SV600_MAX_IMAGE_READS 512u
#define SV600_READY_POLLS 120u
#define SV600_READY_POLL_MS 50
#define SV600_START_POLL_MS 200
#define SV600_TRANSPORT_BUSY 0x08u     /* image not ready yet */
#define SV600_TRANSPORT_TERMINAL 0x02u /* last block; sense data follows */
#define SV600_SENSE_SIZE 18u

static void
usage(const char *program)
{
  fprintf(stderr, "Usage: %s --execute [--wait-start] --output PATH\n",
          program);
  fputs("\n--execute runs one observed A3/Auto 300-dpi acquisition straight "
        "away; with --wait-start it first waits for the physical START "
        "button. It never sends STOP, power, reset, or firmware commands. The "
        "physical STOP button ends the image-read loop. PATH must not already "
        "exist; raw, unprocessed bytes are written with mode 0600. Review the "
        "command sequence with sv600-scan-plan.\n", stderr);
}

static void
sleep_ms(unsigned int milliseconds)
{
  if (milliseconds)
    (void)poll(NULL, 0, (int)milliseconds);
}

static uint8_t
transport_status(const uint8_t status_frame[SV600_STATUS_FRAME_SIZE])
{
  return status_frame[SV600_STATUS_OFFSET];
}

static int
wait_for_start(libusb_device_handle *handle)
{
  fputs("Waiting for the physical START button (Ctrl-C cancels before scan setup)...\n",
        stdout);
  fflush(stdout);
  for (;;) {
    struct sv600_hardware_status hardware_status;
    uint8_t status_frame[SV600_STATUS_FRAME_SIZE];
    int status = sv600_read_hardware_status(handle, &hardware_status,
                                            status_frame);

    if (status != LIBUSB_SUCCESS)
      return status;
    if (hardware_status.scan_switch_pressed)
      return LIBUSB_SUCCESS;
    sleep_ms(SV600_START_POLL_MS);
  }
}

static int
run_step(libusb_device_handle *handle, const struct sv600_scan_plan_step *step,
         unsigned int number, size_t count)
{
  uint8_t status_frame[SV600_STATUS_FRAME_SIZE];
  int status;

  printf("Running step %u/%zu: %s\n", number, count, step->name);
  fflush(stdout);
  status = sv600_send_command(handle, step->cdb, step->cdb_size, step->payload,
                              step->payload_size, status_frame);
  if (status == LIBUSB_SUCCESS && transport_status(status_frame) != 0) {
    fprintf(stderr, "Step %u (%s): transport status 0x%02x\n", number,
            step->name, transport_status(status_frame));
    return LIBUSB_ERROR_IO;
  }
  if (status != LIBUSB_SUCCESS) {
    fprintf(stderr, "Step %u (%s) failed: %s\n", number, step->name,
            libusb_error_name(status));
    return status;
  }

  /* These timing/status checkpoints are present in every Windows capture. */
  sleep_ms(step->timing.settle_ms);
  if (step->timing.read_status) {
    struct sv600_hardware_status hardware_status;

    status = sv600_read_hardware_status(handle, &hardware_status, status_frame);
    if (status != LIBUSB_SUCCESS) {
      fprintf(stderr, "Hardware-status checkpoint failed: %s\n",
              libusb_error_name(status));
      return status;
    }
    printf("Hardware-status checkpoint: scan-switch=%s\n",
           hardware_status.scan_switch_pressed ? "pressed" : "released");
    fflush(stdout);
  }
  sleep_ms(step->timing.after_status_ms);
  return LIBUSB_SUCCESS;
}

static int
wait_for_image_ready(libusb_device_handle *handle)
{
  uint8_t cdb[10];
  uint8_t status_frame[SV600_STATUS_FRAME_SIZE];
  unsigned int attempt;
  int previous = -1;

  sv600_build_image_ready_poll_cdb(cdb);
  puts("Waiting for scanner image readiness...");
  fflush(stdout);
  for (attempt = 1; attempt <= SV600_READY_POLLS; attempt++) {
    int status = sv600_send_command(handle, cdb, sizeof(cdb), NULL, 0,
                                    status_frame);

    if (status != LIBUSB_SUCCESS) {
      fprintf(stderr, "Readiness poll %u failed: %s\n", attempt,
              libusb_error_name(status));
      return status;
    }
    if (transport_status(status_frame) != previous) {
      previous = transport_status(status_frame);
      printf("Readiness poll %u: transport-status=0x%02x\n", attempt,
             (unsigned int)previous);
      fflush(stdout);
    }
    if (previous == 0)
      return LIBUSB_SUCCESS;
    if (previous != SV600_TRANSPORT_BUSY) {
      fprintf(stderr, "Readiness poll %u returned unexpected transport status 0x%02x\n",
              attempt, (unsigned int)previous);
      return LIBUSB_ERROR_IO;
    }
    sleep_ms(SV600_READY_POLL_MS);
  }
  return LIBUSB_ERROR_TIMEOUT;
}

/* Standard read-only REQUEST SENSE, as Windows sends it after status 0x02. */
static int
print_request_sense(libusb_device_handle *handle)
{
  static const uint8_t cdb[] = {0x03, 0, 0, 0, SV600_SENSE_SIZE, 0};
  uint8_t reply[SV600_SENSE_SIZE];
  uint8_t status_frame[SV600_STATUS_FRAME_SIZE];
  size_t reply_size = 0;
  int status = sv600_read_command(handle, cdb, sizeof(cdb), reply,
                                  sizeof(reply), &reply_size, status_frame);

  if (status == LIBUSB_SUCCESS
      && (reply_size != sizeof(reply) || transport_status(status_frame) != 0))
    status = LIBUSB_ERROR_IO;
  if (status == LIBUSB_SUCCESS)
    printf("REQUEST SENSE: response=0x%02x, sense-key=0x%02x, ASC/ASCQ=0x%02x/0x%02x\n",
           reply[0] & 0x7f, reply[2] & 0x0f, reply[12], reply[13]);
  return status;
}

static int
read_pixel_size(libusb_device_handle *handle, uint32_t *width, uint32_t *height)
{
  /* READ (10), data type 0x80: pixel size of the scanned image. */
  static const uint8_t cdb[] = {0x28, 0, 0x80, 0, 0, 0, 0, 0, 0x18, 0};
  uint8_t reply[24];
  uint8_t status_frame[SV600_STATUS_FRAME_SIZE];
  size_t reply_size = 0;
  int status = sv600_read_command(handle, cdb, sizeof(cdb), reply,
                                  sizeof(reply), &reply_size, status_frame);

  if (status != LIBUSB_SUCCESS)
    return status;
  if (reply_size != sizeof(reply) || transport_status(status_frame) != 0)
    return LIBUSB_ERROR_IO;
  *width = ((uint32_t)reply[0] << 24) | ((uint32_t)reply[1] << 16)
    | ((uint32_t)reply[2] << 8) | reply[3];
  *height = ((uint32_t)reply[4] << 24) | ((uint32_t)reply[5] << 16)
    | ((uint32_t)reply[6] << 8) | reply[7];
  return LIBUSB_SUCCESS;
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

/* Reads image blocks into output_fd until the terminal status. */
static int
read_image(libusb_device_handle *handle, int output_fd, size_t *total_bytes)
{
  uint8_t cdb[10];
  uint8_t status_frame[SV600_STATUS_FRAME_SIZE];
  uint8_t *buffer = malloc(SV600_IMAGE_BLOCK_SIZE);
  unsigned int block;
  int status = LIBUSB_ERROR_TIMEOUT;

  if (!buffer)
    return LIBUSB_ERROR_NO_MEM;
  sv600_build_image_read_cdb(cdb);
  puts("Reading image data...");
  fflush(stdout);
  for (block = 1; block <= SV600_MAX_IMAGE_READS; block++) {
    size_t block_bytes = 0;
    uint8_t transport;

    /* The status frame is always collected before the disk write, so a
     * write error leaves no reply queued on the bulk-in endpoint. */
    status = sv600_read_command(handle, cdb, sizeof(cdb), buffer,
                                SV600_IMAGE_BLOCK_SIZE, &block_bytes,
                                status_frame);
    if (status != LIBUSB_SUCCESS) {
      fprintf(stderr, "READ(10) block %u failed: %s\n", block,
              libusb_error_name(status));
      break;
    }
    if (block_bytes && write_all(output_fd, buffer, block_bytes) != 0) {
      fprintf(stderr, "Cannot write image data: %s\n", strerror(errno));
      status = LIBUSB_ERROR_IO;
      break;
    }
    *total_bytes += block_bytes;
    transport = transport_status(status_frame);
    if (block == 1 || block_bytes != SV600_IMAGE_BLOCK_SIZE || transport != 0)
      printf("READ(10) block %u: %zu bytes, transport-status=0x%02x\n", block,
             block_bytes, transport);
    if (transport == SV600_TRANSPORT_TERMINAL)
      break;
    if (transport != 0) {
      status = LIBUSB_ERROR_IO;
      break;
    }
    status = LIBUSB_ERROR_TIMEOUT; /* no terminal status yet */
  }
  free(buffer);
  return status;
}

static int
acquire(libusb_device_handle *handle, int output_fd, const char *output_path,
        int wait_start)
{
  struct sv600_scan_plan plan = {0};
  size_t total_bytes = 0;
  size_t index;
  int status = LIBUSB_SUCCESS;
  uint32_t width = 0;
  uint32_t height = 0;

  if (wait_start)
    status = wait_for_start(handle);
  if (status == LIBUSB_SUCCESS) {
    puts("Scanning...");
    fflush(stdout);
    if (!sv600_build_a3_300_scan_plan(&plan))
      status = LIBUSB_ERROR_OTHER;
  }
  for (index = 0; status == LIBUSB_SUCCESS && index < plan.step_count; index++)
    status = run_step(handle, &plan.steps[index], (unsigned int)index + 1,
                      plan.step_count);
  if (status == LIBUSB_SUCCESS) {
    status = wait_for_image_ready(handle);
    /* Safe metadata, mirroring the Windows terminal-condition flow. */
    if (status == LIBUSB_ERROR_IO)
      (void)print_request_sense(handle);
  }
  if (status == LIBUSB_SUCCESS)
    status = read_image(handle, output_fd, &total_bytes);
  if (status == LIBUSB_SUCCESS)
    status = print_request_sense(handle);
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

/* Partial scan data is kept for diagnosis; an untouched output is not. */
static void
remove_if_empty(const char *path)
{
  struct stat info;

  if (stat(path, &info) == 0 && S_ISREG(info.st_mode) && info.st_size == 0)
    (void)unlink(path);
}

int
main(int argc, char **argv)
{
  struct sv600_device device;
  const char *output_path;
  int wait_start = 0;
  int output_fd;
  int status;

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
   * before anything happens on the scanner. */
  output_fd = open(output_path, O_WRONLY | O_CREAT | O_EXCL, 0600);
  if (output_fd < 0) {
    fprintf(stderr, "Cannot create new output %s: %s\n", output_path,
            strerror(errno));
    return 1;
  }
  status = sv600_device_open(&device);
  if (status != LIBUSB_SUCCESS)
    fprintf(stderr, "%s\n", sv600_device_open_error(status));
  else {
    status = acquire(device.handle, output_fd, output_path, wait_start);
    sv600_device_close(&device);
  }
  /* A failed close may mean lost data. */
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
