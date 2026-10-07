#include "sv600/transport.h"

#include <stdio.h>

int
main(void)
{
  uint8_t cdb[SV600_STANDARD_INQUIRY_CDB_SIZE];
  uint8_t frame[SV600_COMMAND_FRAME_SIZE];
  size_t index;

  sv600_build_standard_inquiry_cdb(cdb);
  if (!sv600_build_command_frame(frame, cdb, sizeof(cdb)))
    return 1;

  puts("Read-only standard INQUIRY framing (not sent):");
  for (index = 0; index < sizeof(frame); index++)
    printf("%02x%s", frame[index], index + 1 == sizeof(frame) ? "\n" : " ");
  return 0;
}
