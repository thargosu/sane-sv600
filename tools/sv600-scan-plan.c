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

#include <stdio.h>

static void
print_bytes(const uint8_t *bytes, size_t size)
{
  size_t index;

  for (index = 0; index < size; index++)
    printf("%02x%s", bytes[index], index + 1 == size ? "" : " ");
}

int
main(void)
{
  struct sv600_scan_plan plan;
  size_t index;

  if (!sv600_build_a3_300_scan_plan(&plan))
    return 1;
  puts("Observed A3/Auto 300-dpi scan plan (NOT SENT):");
  for (index = 0; index < plan.step_count; index++) {
    const struct sv600_scan_plan_step *step = &plan.steps[index];

    printf("%2zu. %s\n    CDB: ", index + 1, step->name);
    print_bytes(step->cdb, step->cdb_size);
    printf("\n    payload: %zu bytes", step->payload_size);
    if (step->payload_size) {
      printf("\n    payload hex: ");
      print_bytes(step->payload, step->payload_size);
    }
    if (step->timing.settle_ms || step->timing.read_status
        || step->timing.after_status_ms)
      printf("\n    then: wait %u ms%s, wait %u ms", step->timing.settle_ms,
             step->timing.read_status ? ", read hardware status" : "",
             step->timing.after_status_ms);
    putchar('\n');
  }
  return 0;
}
