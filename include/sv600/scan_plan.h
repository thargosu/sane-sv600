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

#ifndef SV600_SCAN_PLAN_H
#define SV600_SCAN_PLAN_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SV600_SCAN_PLAN_MAX_STEPS 11u
#define SV600_SCAN_PLAN_MAX_CDB_SIZE 10u
#define SV600_SCAN_PLAN_MAX_PAYLOAD_SIZE 266u

/* A data-only scan recipe. This API deliberately has no libusb dependency. */
/* Host timing after a step succeeds, as captured from Windows: wait
 * settle_ms, then (if read_status) read the hardware status, then wait
 * after_status_ms. */
struct sv600_step_timing {
  unsigned int settle_ms;
  bool read_status;
  unsigned int after_status_ms;
};

struct sv600_scan_plan_step {
  const char *name;
  struct sv600_step_timing timing;
  uint8_t cdb[SV600_SCAN_PLAN_MAX_CDB_SIZE];
  size_t cdb_size;
  uint8_t payload[SV600_SCAN_PLAN_MAX_PAYLOAD_SIZE];
  size_t payload_size;
};

struct sv600_scan_plan {
  struct sv600_scan_plan_step steps[SV600_SCAN_PLAN_MAX_STEPS];
  size_t step_count;
};

/*
 * Build the 300-dpi, 5572 x 4429 A3/Auto sequence observed in Windows traces.
 * It only builds bytes in caller-owned memory; it never opens, claims, or
 * communicates with a USB device.
 */
bool sv600_build_a3_300_scan_plan(struct sv600_scan_plan *plan);

#endif
