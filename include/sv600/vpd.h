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
