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
    putchar('\n');
  }
  return 0;
}
