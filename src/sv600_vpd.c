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
