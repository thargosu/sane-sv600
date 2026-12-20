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

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void
usage(const char *program)
{
  fprintf(stderr,
          "Usage: %s --input RAW --output PPM --width PIXELS --height ROWS "
          "--drop-trailing-rows ROWS\n", program);
  fputs("\nExports exactly width × height × 3 bytes as binary PPM (P6). The source\n"
        "is assumed to be 8-bit, three-component, dot-interleaved data in device\n"
        "component order. This tool performs no colour reordering, optical correction,\n"
        "or enhancement. It refuses unexpected source lengths and never overwrites an\n"
        "existing output.\n", stderr);
}

/* Plain decimal digits only: strtoull alone would accept "-1" and " 5". */
static int
parse_nonnegative(const char *text, uint64_t *value)
{
  char *end = NULL;
  unsigned long long parsed;

  if (text[0] < '0' || text[0] > '9')
    return 0;
  errno = 0;
  parsed = strtoull(text, &end, 10);
  if (errno || !end || *end)
    return 0;
  *value = parsed;
  return 1;
}

static int
parse_positive(const char *text, uint64_t *value)
{
  return parse_nonnegative(text, value) && *value != 0;
}

static int
write_all(int fd, const uint8_t *bytes, size_t size)
{
  while (size) {
    ssize_t written = write(fd, bytes, size);

    if (written < 0) {
      if (errno == EINTR)
        continue;
      return 0;
    }
    bytes += (size_t)written;
    size -= (size_t)written;
  }
  return 1;
}

int
main(int argc, char **argv)
{
  const char *input_path = NULL;
  const char *output_path = NULL;
  uint64_t width = 0;
  uint64_t height = 0;
  uint64_t dropped_rows = 0;
  int have_dropped_rows = 0;
  uint64_t stride;
  uint64_t image_bytes;
  uint64_t source_bytes;
  struct stat info;
  int input_fd = -1;
  int output_fd = -1;
  uint8_t buffer[65536];
  uint64_t remaining;
  char header[80];
  int header_size;
  int index;

  if (argc != 11) {
    usage(argv[0]);
    return 2;
  }
  for (index = 1; index < argc; index += 2) {
    if (index + 1 >= argc) {
      usage(argv[0]);
      return 2;
    }
    if (strcmp(argv[index], "--input") == 0)
      input_path = argv[index + 1];
    else if (strcmp(argv[index], "--output") == 0)
      output_path = argv[index + 1];
    else if (strcmp(argv[index], "--width") == 0) {
      if (!parse_positive(argv[index + 1], &width)) {
        fputs("width must be a positive decimal integer\n", stderr);
        return 2;
      }
    }
    else if (strcmp(argv[index], "--height") == 0) {
      if (!parse_positive(argv[index + 1], &height)) {
        fputs("height must be a positive decimal integer\n", stderr);
        return 2;
      }
    }
    else if (strcmp(argv[index], "--drop-trailing-rows") == 0) {
      if (!parse_nonnegative(argv[index + 1], &dropped_rows)) {
        fputs("drop-trailing-rows must be a non-negative decimal integer\n", stderr);
        return 2;
      }
      have_dropped_rows = 1;
    }
    else {
      usage(argv[0]);
      return 2;
    }
  }
  if (!input_path || !output_path || !width || !height || !have_dropped_rows) {
    usage(argv[0]);
    return 2;
  }
  if (width > UINT64_MAX / 3 || dropped_rows > UINT64_MAX - height
      || height + dropped_rows > UINT64_MAX / (width * 3)
      || (height + dropped_rows) * width * 3 > (uint64_t)INT64_MAX) {
    fputs("requested dimensions overflow\n", stderr);
    return 2;
  }
  stride = width * 3;
  image_bytes = stride * height;
  source_bytes = stride * (height + dropped_rows);
  if (stat(input_path, &info) != 0) {
    fprintf(stderr, "Cannot stat %s: %s\n", input_path, strerror(errno));
    return 1;
  }
  if (!S_ISREG(info.st_mode) || info.st_size < 0
      || (uint64_t)info.st_size != source_bytes) {
    fprintf(stderr, "Input must be exactly %" PRIu64 " bytes for the requested geometry\n",
            source_bytes);
    return 1;
  }
  input_fd = open(input_path, O_RDONLY);
  if (input_fd < 0) {
    fprintf(stderr, "Cannot open %s: %s\n", input_path, strerror(errno));
    return 1;
  }
  output_fd = open(output_path, O_WRONLY | O_CREAT | O_EXCL, 0600);
  if (output_fd < 0) {
    fprintf(stderr, "Cannot create %s: %s\n", output_path, strerror(errno));
    close(input_fd);
    return 1;
  }
  header_size = snprintf(header, sizeof(header), "P6\n%" PRIu64 " %" PRIu64 "\n255\n",
                         width, height);
  if (header_size < 0 || (size_t)header_size >= sizeof(header)
      || !write_all(output_fd, (const uint8_t *)header, (size_t)header_size))
    goto io_error;
  remaining = image_bytes;
  while (remaining) {
    size_t requested = remaining < sizeof(buffer) ? (size_t)remaining : sizeof(buffer);
    ssize_t received = read(input_fd, buffer, requested);

    if (received < 0) {
      if (errno == EINTR)
        continue;
      goto io_error;
    }
    if (received == 0 || !write_all(output_fd, buffer, (size_t)received))
      goto io_error;
    remaining -= (size_t)received;
  }
  (void)close(input_fd);
  if (close(output_fd) != 0) {
    fprintf(stderr, "I/O error while closing %s: %s; output removed\n",
            output_path, strerror(errno));
    (void)unlink(output_path);
    return 1;
  }
  printf("Wrote %s: %" PRIu64 " device-order RGB bytes, %" PRIu64
         " trailing source rows omitted.\n", output_path, image_bytes, dropped_rows);
  return 0;

io_error:
  fprintf(stderr, "I/O error writing %s: %s; partial output removed\n",
          output_path, strerror(errno));
  close(input_fd);
  close(output_fd);
  (void)unlink(output_path);
  return 1;
}
