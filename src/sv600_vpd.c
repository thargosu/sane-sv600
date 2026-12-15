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

#include "sv600/vpd.h"

static uint16_t
read_be16(const uint8_t *bytes)
{
  return (uint16_t)((uint16_t)bytes[0] << 8 | bytes[1]);
}

static uint32_t
read_be32(const uint8_t *bytes)
{
  return (uint32_t)((uint32_t)bytes[0] << 24 | (uint32_t)bytes[1] << 16
                    | (uint32_t)bytes[2] << 8 | bytes[3]);
}

bool
sv600_decode_vpd_f0(const uint8_t *reply, size_t reply_size,
                    struct sv600_vpd_summary *summary)
{
  if (!reply || !summary || reply_size < 44 || reply[1] != 0xf0)
    return false;

  summary->page_code = reply[1];
  summary->advertised_payload_length = reply[4];
  summary->basic_x_resolution = read_be16(reply + 5);
  summary->basic_y_resolution = read_be16(reply + 7);
  summary->maximum_x_resolution = read_be16(reply + 10);
  summary->maximum_y_resolution = read_be16(reply + 12);
  summary->minimum_x_resolution = read_be16(reply + 14);
  summary->minimum_y_resolution = read_be16(reply + 16);
  summary->standard_300_dpi = (reply[19] & 0x40u) != 0;
  summary->maximum_window_width = read_be32(reply + 20);
  summary->maximum_window_length = read_be32(reply + 24);
  summary->color = (reply[28] & 0x80u) != 0;
  summary->flatbed = (reply[32] & 0x40u) != 0;
  summary->operator_panel = (reply[32] & 0x02u) != 0;
  summary->buffer_bytes = read_be32(reply + 34);
  summary->advertised_hardware_status = (reply[43] & 0x04u) != 0;
  summary->advertised_scan = (reply[40] & 0x01u) != 0;
  return true;
}
