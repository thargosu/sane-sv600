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
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define SV600_OBSERVED_WIDTH 5572u
#define SV600_OBSERVED_COMPONENTS 3u
#define SV600_OBSERVED_BLOCK_BYTES 484764u

static void
usage(const char *program)
{
  fprintf(stderr, "Usage: %s --input RAW --metadata-height ROWS\n", program);
  fputs("\nReads file metadata only; it never prints, exports, or modifies pixel data.\n"
        "The width (5572), component count (3), and block size (484764) are the\n"
        "currently observed SV600 A3/Auto 300-dpi transport values.\n", stderr);
}

int
main(int argc, char **argv)
{
  const char *input_path;
  char *end = NULL;
  unsigned long metadata_height;
  struct stat info;
  uint64_t stride = (uint64_t)SV600_OBSERVED_WIDTH * SV600_OBSERVED_COMPONENTS;
  uint64_t bytes;
  uint64_t rows;
  uint64_t rows_per_block;
  uint64_t blocks;

  if (argc != 5 || strcmp(argv[1], "--input") != 0
      || strcmp(argv[3], "--metadata-height") != 0) {
    usage(argv[0]);
    return 2;
  }
  input_path = argv[2];
  errno = 0;
  metadata_height = strtoul(argv[4], &end, 10);
  if (errno || !end || *end || metadata_height == 0) {
    fputs("metadata height must be a positive decimal integer\n", stderr);
    return 2;
  }
  if (stat(input_path, &info) != 0) {
    fprintf(stderr, "Cannot stat %s: %s\n", input_path, strerror(errno));
    return 1;
  }
  if (!S_ISREG(info.st_mode) || info.st_size < 0) {
    fprintf(stderr, "%s is not a regular, non-empty raw file\n", input_path);
    return 1;
  }
  bytes = (uint64_t)info.st_size;
  rows_per_block = SV600_OBSERVED_BLOCK_BYTES / stride;
  if (SV600_OBSERVED_BLOCK_BYTES % stride != 0) {
    fputs("internal block/stride invariant failed\n", stderr);
    return 1;
  }

  printf("Input: %s\n", input_path);
  printf("Bytes: %" PRIu64 "\n", bytes);
  printf("Assumed device row stride: %" PRIu64 " bytes (%u samples × %u components)\n",
         stride, SV600_OBSERVED_WIDTH, SV600_OBSERVED_COMPONENTS);
  printf("Observed transfer block: %u bytes = %" PRIu64 " complete row strides\n",
         SV600_OBSERVED_BLOCK_BYTES, rows_per_block);
  if (bytes % stride) {
    printf("Complete row strides: no (remainder %" PRIu64 " bytes)\n", bytes % stride);
    return 0;
  }
  rows = bytes / stride;
  blocks = bytes / SV600_OBSERVED_BLOCK_BYTES;
  printf("Complete row strides: %" PRIu64 "\n", rows);
  printf("Whole observed transfer blocks: %" PRIu64 "; remainder %" PRIu64 " bytes\n",
         blocks, bytes % SV600_OBSERVED_BLOCK_BYTES);
  printf("Device metadata height: %lu rows\n", metadata_height);
  if (rows >= metadata_height)
    printf("Rows beyond metadata height: %" PRIu64 "\n", rows - metadata_height);
  else
    printf("Rows missing relative to metadata height: %lu\n",
           metadata_height - (unsigned long)rows);
  if (rows == metadata_height + 8 && bytes % SV600_OBSERVED_BLOCK_BYTES == 0)
    puts("Inference: 8 trailing row strides are consistent with padding in a fixed 29-row final block; preserve the raw file and drop them only through an explicit export option.");
  return 0;
}
