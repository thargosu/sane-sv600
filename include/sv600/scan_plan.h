#ifndef SV600_SCAN_PLAN_H
#define SV600_SCAN_PLAN_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SV600_SCAN_PLAN_MAX_STEPS 11u
#define SV600_SCAN_PLAN_MAX_CDB_SIZE 10u
#define SV600_SCAN_PLAN_MAX_PAYLOAD_SIZE 266u

/* A data-only scan recipe. This API deliberately has no libusb dependency. */
struct sv600_scan_plan_step {
  const char *name;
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
