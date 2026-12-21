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

#include "sv600/transport.h"

#include <limits.h>
#include <string.h>

bool
sv600_build_command_frame(uint8_t frame[SV600_COMMAND_FRAME_SIZE],
                          const uint8_t *cdb, size_t cdb_size)
{
  if (!frame || !cdb || cdb_size == 0
      || cdb_size > SV600_COMMAND_FRAME_SIZE - SV600_COMMAND_CDB_OFFSET)
    return false;

  memset(frame, 0, SV600_COMMAND_FRAME_SIZE);
  frame[0] = SV600_COMMAND_FRAME_CODE;
  memcpy(frame + SV600_COMMAND_CDB_OFFSET, cdb, cdb_size);
  return true;
}

void
sv600_build_standard_inquiry_cdb(
  uint8_t cdb[SV600_STANDARD_INQUIRY_CDB_SIZE])
{
  memset(cdb, 0, SV600_STANDARD_INQUIRY_CDB_SIZE);
  cdb[0] = 0x12; /* SCSI INQUIRY */
  cdb[4] = SV600_STANDARD_INQUIRY_REPLY_SIZE;
}

static void
put_block_length(uint8_t cdb[10])
{
  cdb[6] = (uint8_t)(SV600_IMAGE_BLOCK_SIZE >> 16);
  cdb[7] = (uint8_t)(SV600_IMAGE_BLOCK_SIZE >> 8);
  cdb[8] = (uint8_t)SV600_IMAGE_BLOCK_SIZE;
}

void
sv600_build_image_ready_poll_cdb(uint8_t cdb[10])
{
  memset(cdb, 0, 10);
  cdb[0] = 0xf1; /* vendor command, observed with 0x10 */
  cdb[1] = 0x10;
  put_block_length(cdb);
}

void
sv600_build_image_read_cdb(uint8_t cdb[10])
{
  memset(cdb, 0, 10);
  cdb[0] = 0x28; /* READ (10), image data type 0 */
  put_block_length(cdb);
}

static void
copy_trimmed_ascii(char *destination, size_t destination_size,
                  const uint8_t *source, size_t source_size)
{
  size_t used = source_size;

  while (used > 0 && source[used - 1] == ' ')
    used--;
  if (used >= destination_size)
    used = destination_size - 1;
  memcpy(destination, source, used);
  destination[used] = '\0';
}

bool
sv600_decode_standard_inquiry(const uint8_t *reply, size_t reply_size,
                              struct sv600_inquiry_identity *identity)
{
  if (!reply || !identity || reply_size < 36)
    return false;

  identity->peripheral_device_type = reply[0] & 0x1f;
  copy_trimmed_ascii(identity->vendor, sizeof(identity->vendor), reply + 8, 8);
  copy_trimmed_ascii(identity->product, sizeof(identity->product), reply + 16,
                    16);
  copy_trimmed_ascii(identity->revision, sizeof(identity->revision), reply + 32,
                    4);
  return true;
}

int
sv600_transfer_exact(libusb_device_handle *handle, unsigned char endpoint,
                     uint8_t *bytes, size_t size)
{
  int transferred = 0;
  int status;

  if (!handle || !bytes || size > INT_MAX)
    return LIBUSB_ERROR_INVALID_PARAM;
  status = libusb_bulk_transfer(handle, endpoint, bytes, (int)size,
                                &transferred, SV600_TIMEOUT_MS);
  if (status != LIBUSB_SUCCESS)
    return status;
  return transferred == (int)size ? LIBUSB_SUCCESS : LIBUSB_ERROR_IO;
}

static int
send_command_frame(libusb_device_handle *handle, const uint8_t *cdb,
                   size_t cdb_size)
{
  uint8_t frame[SV600_COMMAND_FRAME_SIZE];

  if (!sv600_build_command_frame(frame, cdb, cdb_size))
    return LIBUSB_ERROR_INVALID_PARAM;
  return sv600_transfer_exact(handle, SV600_BULK_OUT_ENDPOINT, frame,
                              sizeof(frame));
}

static int
read_status_frame(libusb_device_handle *handle,
                  uint8_t status_frame[SV600_STATUS_FRAME_SIZE])
{
  return sv600_transfer_exact(handle, SV600_BULK_IN_ENDPOINT, status_frame,
                              SV600_STATUS_FRAME_SIZE);
}

int
sv600_send_command(libusb_device_handle *handle,
                   const uint8_t *cdb, size_t cdb_size,
                   const uint8_t *payload, size_t payload_size,
                   uint8_t status_frame[SV600_STATUS_FRAME_SIZE])
{
  int status;

  if (!handle || !status_frame || (payload_size && !payload))
    return LIBUSB_ERROR_INVALID_PARAM;
  status = send_command_frame(handle, cdb, cdb_size);
  /* libusb takes a non-const buffer even for OUT transfers. */
  if (status == LIBUSB_SUCCESS && payload_size)
    status = sv600_transfer_exact(handle, SV600_BULK_OUT_ENDPOINT,
                                  (uint8_t *)payload, payload_size);
  if (status == LIBUSB_SUCCESS)
    status = read_status_frame(handle, status_frame);
  return status;
}

int
sv600_read_command(libusb_device_handle *handle,
                   const uint8_t *cdb, size_t cdb_size,
                   uint8_t *reply, size_t reply_capacity, size_t *reply_size,
                   uint8_t status_frame[SV600_STATUS_FRAME_SIZE])
{
  int transferred = 0;
  int status;

  if (!handle || !reply || !reply_size || !status_frame || reply_capacity == 0
      || reply_capacity > INT_MAX)
    return LIBUSB_ERROR_INVALID_PARAM;
  *reply_size = 0;
  status = send_command_frame(handle, cdb, cdb_size);
  if (status == LIBUSB_SUCCESS)
    status = libusb_bulk_transfer(handle, SV600_BULK_IN_ENDPOINT, reply,
                                  (int)reply_capacity, &transferred,
                                  SV600_TIMEOUT_MS);
  if (status == LIBUSB_SUCCESS) {
    *reply_size = (size_t)transferred;
    status = read_status_frame(handle, status_frame);
  }
  return status;
}

/* sv600_read_command, requiring a zero transport status. */
static int
read_command_ok(libusb_device_handle *handle, const uint8_t *cdb,
                size_t cdb_size, uint8_t *reply, size_t reply_capacity,
                size_t *reply_size,
                uint8_t status_frame[SV600_STATUS_FRAME_SIZE])
{
  int status = sv600_read_command(handle, cdb, cdb_size, reply, reply_capacity,
                                  reply_size, status_frame);

  if (status == LIBUSB_SUCCESS && status_frame[SV600_STATUS_OFFSET] != 0)
    status = LIBUSB_ERROR_IO;
  return status;
}

int
sv600_read_inquiry(libusb_device_handle *handle, bool evpd, uint8_t page,
                   uint8_t *reply, size_t reply_capacity,
                   size_t *reply_size,
                   uint8_t status_frame[SV600_STATUS_FRAME_SIZE])
{
  uint8_t cdb[SV600_STANDARD_INQUIRY_CDB_SIZE] = {0};

  if (reply_capacity > UINT8_MAX)
    return LIBUSB_ERROR_INVALID_PARAM;
  cdb[0] = 0x12; /* SCSI INQUIRY */
  cdb[1] = evpd ? 1 : 0;
  cdb[2] = page;
  cdb[4] = (uint8_t)reply_capacity;
  return read_command_ok(handle, cdb, sizeof(cdb), reply, reply_capacity,
                         reply_size, status_frame);
}

int
sv600_read_standard_inquiry(libusb_device_handle *handle,
                            struct sv600_inquiry_identity *identity,
                            uint8_t status_frame[SV600_STATUS_FRAME_SIZE])
{
  uint8_t reply[SV600_STANDARD_INQUIRY_REPLY_SIZE];
  size_t reply_size = 0;
  int status;

  if (!identity)
    return LIBUSB_ERROR_INVALID_PARAM;
  status = sv600_read_inquiry(handle, false, 0, reply, sizeof(reply),
                               &reply_size, status_frame);
  if (status != LIBUSB_SUCCESS)
    return status;
  return sv600_decode_standard_inquiry(reply, reply_size, identity)
    ? LIBUSB_SUCCESS : LIBUSB_ERROR_IO;
}

int
sv600_read_hardware_status(libusb_device_handle *handle,
                           struct sv600_hardware_status *hardware_status,
                           uint8_t status_frame[SV600_STATUS_FRAME_SIZE])
{
  uint8_t cdb[10] = {0};
  uint8_t reply[32];
  size_t reply_size = 0;
  int status;

  if (!hardware_status)
    return LIBUSB_ERROR_INVALID_PARAM;
  cdb[0] = 0xc2; /* GET_HW_STATUS */
  cdb[8] = sizeof(reply);
  status = read_command_ok(handle, cdb, sizeof(cdb), reply, sizeof(reply),
                           &reply_size, status_frame);
  if (status != LIBUSB_SUCCESS)
    return status;
  if (reply_size < 8)
    return LIBUSB_ERROR_IO;

  hardware_status->scan_switch_pressed = (reply[4] & 0x01u) != 0;
  hardware_status->sleeping = (reply[4] & 0x80u) != 0;
  hardware_status->flatbed_lamp_on = (reply[3] & 0x02u) != 0;
  hardware_status->function = reply[5] & 0x0fu;
  hardware_status->error_code = reply[7];
  return LIBUSB_SUCCESS;
}
