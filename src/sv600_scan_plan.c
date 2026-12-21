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

#include <string.h>

static bool
add_step(struct sv600_scan_plan *plan, const char *name,
         const uint8_t *cdb, size_t cdb_size,
         const uint8_t *payload, size_t payload_size,
         struct sv600_step_timing timing)
{
  struct sv600_scan_plan_step *step;

  if (plan->step_count >= SV600_SCAN_PLAN_MAX_STEPS
      || cdb_size > SV600_SCAN_PLAN_MAX_CDB_SIZE
      || payload_size > SV600_SCAN_PLAN_MAX_PAYLOAD_SIZE)
    return false;
  step = &plan->steps[plan->step_count++];
  step->name = name;
  step->timing = timing;
  memcpy(step->cdb, cdb, cdb_size);
  step->cdb_size = cdb_size;
  if (payload_size)
    memcpy(step->payload, payload, payload_size);
  step->payload_size = payload_size;
  return true;
}

static void
build_lut(uint8_t lut[266])
{
  size_t index;

  memset(lut, 0, 266);
  lut[2] = 0x10;
  lut[4] = 0x01;
  lut[6] = 0x01;
  for (index = 0; index < 256; index++)
    lut[10 + index] = (uint8_t)index;
}

bool
sv600_build_a3_300_scan_plan(struct sv600_scan_plan *plan)
{
  static const uint8_t mode_select_cdb[] = {0x15, 0x10, 0, 0, 0x0c, 0};
  static const uint8_t send_diagnostic_cdb_17[] = {0x1d, 0, 0, 0, 0x11, 0};
  static const uint8_t send_diagnostic_cdb_19[] = {0x1d, 0, 0, 0, 0x13, 0};
  static const uint8_t write_lut_cdb[] = {0x2a, 0, 0x83, 0, 0, 0, 0, 0x01, 0x0a, 0};
  static const uint8_t set_window_cdb[] = {0x24, 0, 0, 0, 0, 0, 0, 0, 0x48, 0};
  static const uint8_t start_scan_cdb[] = {0x1b, 0, 0, 0, 0x01, 0};
  static const uint8_t mode_2c06[] = {0, 0, 0, 0, 0x2c, 0x06, 0, 0, 0, 0, 0, 0};
  static const uint8_t mode_3406[] = {0, 0, 0, 0, 0x34, 0x06, 0, 0, 0, 0, 0, 0};
  static const uint8_t mode_3c06[] = {0, 0, 0, 0, 0x3c, 0x06, 0, 0, 0, 0xc0, 0, 0};
  static const uint8_t set_scan_0[17] = {
    'S', 'E', 'T', ' ', 'S', 'C', 'A', 'N', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', 0
  };
  static const uint8_t set_scan_mode[19] = {
    'S', 'E', 'T', ' ', 'S', 'C', 'A', 'N', ' ', 'M', 'O', 'D', 'E', ' ', ' ', ' ',
    0x20, 0, 0
  };
  static const uint8_t set_scan_1[17] = {
    'S', 'E', 'T', ' ', 'S', 'C', 'A', 'N', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', 1
  };
  static const uint8_t ir_on[17] = {
    'C', 'H', 'A', 'N', 'G', 'E', ' ', 'I', 'R', 'L', 'E', 'D', ' ', ' ', ' ', ' ', 1
  };
  static const uint8_t ir_off[17] = {
    'C', 'H', 'A', 'N', 'G', 'E', ' ', 'I', 'R', 'L', 'E', 'D', ' ', ' ', ' ', ' ', 0
  };
  static const uint8_t start_scan_payload[] = {0};
  static const uint8_t window[72] = {
    /* 8-byte SET WINDOW parameter header. */
    0, 0, 0, 0, 0, 0, 0, 0x40,
    /* 64-byte window descriptor, copied byte-for-byte from USBPcap. */
    0, 0, 0x01, 0x2c, 0x01, 0x2c, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0x57, 0x10, 0, 0, 0x45, 0x34, 0, 0, 0, 0x05, 0x08, 0, 0, 0x80,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xc1, 0x80, 0x01, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0xc0, 0, 0, 0x57, 0x10, 0, 0, 0x45, 0x34,
    0, 0
  };
  /* Captured sequence: first mode select, then 150 ms + GHS + 600 ms; SET
   * SCAN MODE, then 20 ms + GHS; SET SCAN (1), then a 60 ms settle; the
   * following mode select, then 8 ms + GHS. */
  static const struct sv600_step_timing none = {0, false, 0};
  static const struct sv600_step_timing after_first_mode = {150, true, 600};
  static const struct sv600_step_timing after_scan_mode = {20, true, 0};
  static const struct sv600_step_timing after_set_scan_1 = {60, false, 0};
  static const struct sv600_step_timing after_mode_3406 = {8, true, 0};
  uint8_t lut[266];

  if (!plan)
    return false;
  memset(plan, 0, sizeof(*plan));
  build_lut(lut);
  return add_step(plan, "MODE SELECT (2c06)", mode_select_cdb,
                  sizeof(mode_select_cdb), mode_2c06, sizeof(mode_2c06),
                  after_first_mode)
    && add_step(plan, "SEND DIAGNOSTIC: SET SCAN (0)",
                send_diagnostic_cdb_17, sizeof(send_diagnostic_cdb_17),
                set_scan_0, sizeof(set_scan_0), none)
    && add_step(plan, "SEND DIAGNOSTIC: SET SCAN MODE",
                send_diagnostic_cdb_19, sizeof(send_diagnostic_cdb_19),
                set_scan_mode, sizeof(set_scan_mode), after_scan_mode)
    && add_step(plan, "SEND DIAGNOSTIC: SET SCAN (1)",
                send_diagnostic_cdb_17, sizeof(send_diagnostic_cdb_17),
                set_scan_1, sizeof(set_scan_1), after_set_scan_1)
    && add_step(plan, "MODE SELECT (3406)", mode_select_cdb,
                sizeof(mode_select_cdb), mode_3406, sizeof(mode_3406),
                after_mode_3406)
    && add_step(plan, "SEND DIAGNOSTIC: CHANGE IRLED (on)",
                send_diagnostic_cdb_17, sizeof(send_diagnostic_cdb_17),
                ir_on, sizeof(ir_on), none)
    && add_step(plan, "SEND DIAGNOSTIC: CHANGE IRLED (off)",
                send_diagnostic_cdb_17, sizeof(send_diagnostic_cdb_17),
                ir_off, sizeof(ir_off), none)
    && add_step(plan, "WRITE (10): neutral LUT", write_lut_cdb,
                sizeof(write_lut_cdb), lut, sizeof(lut), none)
    && add_step(plan, "MODE SELECT (3c06)", mode_select_cdb,
                sizeof(mode_select_cdb), mode_3c06, sizeof(mode_3c06), none)
    && add_step(plan, "SET WINDOW: A3/Auto 300 dpi", set_window_cdb,
                sizeof(set_window_cdb), window, sizeof(window), none)
    && add_step(plan, "START SCAN", start_scan_cdb, sizeof(start_scan_cdb),
                start_scan_payload, sizeof(start_scan_payload), none);
}
