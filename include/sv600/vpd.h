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

#ifndef SV600_VPD_H
#define SV600_VPD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Decoded stable fields from Fujitsu vendor INQUIRY EVPD page 0xf0. */
struct sv600_vpd_summary {
  uint8_t page_code;
  uint8_t advertised_payload_length;
  uint16_t basic_x_resolution;
  uint16_t basic_y_resolution;
  uint16_t minimum_x_resolution;
  uint16_t minimum_y_resolution;
  uint16_t maximum_x_resolution;
  uint16_t maximum_y_resolution;
  uint32_t maximum_window_width;
  uint32_t maximum_window_length;
  uint32_t buffer_bytes;
  bool standard_300_dpi;
  bool color;
  bool flatbed;
  bool operator_panel;
  bool advertised_hardware_status;
  bool advertised_scan;
};

bool sv600_decode_vpd_f0(const uint8_t *reply, size_t reply_size,
                         struct sv600_vpd_summary *summary);

#endif
