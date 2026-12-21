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

#ifndef SV600_TRANSPORT_H
#define SV600_TRANSPORT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <libusb-1.0/libusb.h>

/*
 * Bulk transport constants reproduced from the pinned SANE fujitsu backend.
 * A frame is an opaque transport wrapper around a 6-, 10-, or 12-byte SCSI CDB.
 */
#define SV600_COMMAND_FRAME_SIZE 31u
#define SV600_COMMAND_FRAME_CODE 0x43u
#define SV600_COMMAND_CDB_OFFSET 19u
#define SV600_STATUS_FRAME_SIZE 13u
#define SV600_STATUS_FRAME_CODE 0x53u
#define SV600_STATUS_OFFSET 9u

#define SV600_BULK_OUT_ENDPOINT 0x02u
#define SV600_BULK_IN_ENDPOINT 0x81u
#define SV600_TIMEOUT_MS 30000u

/* One READ(10) image block as Windows requests it (0x07659c bytes); the
 * same length appears in the image-readiness poll. */
#define SV600_IMAGE_BLOCK_SIZE 484764u

#define SV600_STANDARD_INQUIRY_CDB_SIZE 6u
#define SV600_STANDARD_INQUIRY_REPLY_SIZE 96u

struct sv600_inquiry_identity {
  uint8_t peripheral_device_type;
  char vendor[9];
  char product[17];
  char revision[5];
};

struct sv600_hardware_status {
  bool scan_switch_pressed;
  bool sleeping;
  bool flatbed_lamp_on;
  uint8_t function;
  uint8_t error_code;
};

/* Build a transport frame only; this function performs no USB I/O. */
bool sv600_build_command_frame(uint8_t frame[SV600_COMMAND_FRAME_SIZE],
                               const uint8_t *cdb, size_t cdb_size);

/* Create the read-only SCSI standard-INQUIRY CDB (allocation length 96). */
void sv600_build_standard_inquiry_cdb(
  uint8_t cdb[SV600_STANDARD_INQUIRY_CDB_SIZE]);

/*
 * Build the ten-byte vendor readiness-poll CDB observed after START SCAN.
 * Its three-byte allocation field starts at byte 6, not byte 5.
 */
void sv600_build_image_ready_poll_cdb(uint8_t cdb[10]);
void sv600_build_image_read_cdb(uint8_t cdb[10]);

/* Decode the fixed-width text fields returned by standard INQUIRY. */
/* One bulk transfer of exactly size bytes (LIBUSB_ERROR_IO if short). */
int sv600_transfer_exact(libusb_device_handle *handle, unsigned char endpoint,
                         uint8_t *bytes, size_t size);

/* The two command exchanges.  Each sends a command frame for cdb, then
 * either sends payload (may be empty) or reads up to reply_capacity bytes
 * into reply, then reads the status frame.  They return LIBUSB_SUCCESS once
 * the whole exchange completed, whatever the transport status; the caller
 * judges status_frame[SV600_STATUS_OFFSET] (0 is good). */
int sv600_send_command(libusb_device_handle *handle,
                       const uint8_t *cdb, size_t cdb_size,
                       const uint8_t *payload, size_t payload_size,
                       uint8_t status_frame[SV600_STATUS_FRAME_SIZE]);
int sv600_read_command(libusb_device_handle *handle,
                       const uint8_t *cdb, size_t cdb_size,
                       uint8_t *reply, size_t reply_capacity, size_t *reply_size,
                       uint8_t status_frame[SV600_STATUS_FRAME_SIZE]);

/* The functions below return LIBUSB_ERROR_IO for a non-zero transport
 * status. */

bool sv600_decode_standard_inquiry(const uint8_t *reply, size_t reply_size,
                                   struct sv600_inquiry_identity *identity);

/*
 * Send one SCSI INQUIRY transaction. `reply_capacity` is the allocation length
 * encoded in the CDB and must be between 1 and 255. A short data phase is
 * retained in `reply_size`; the transport status is still read afterward.
 */
int sv600_read_inquiry(libusb_device_handle *handle, bool evpd, uint8_t page,
                       uint8_t *reply, size_t reply_capacity,
                       size_t *reply_size,
                       uint8_t status_frame[SV600_STATUS_FRAME_SIZE]);

/*
 * Send exactly one standard, read-only SCSI INQUIRY transaction.
 *
 * The caller must supply an already-opened scanner handle with interface 0
 * claimed. This function does not detach a kernel driver, set configuration,
 * retry, reset, scan, or issue REQUEST SENSE after an error. `status_frame`
 * receives the device's 13-byte transport status on successful completion.
 */
int sv600_read_standard_inquiry(libusb_device_handle *handle,
                                struct sv600_inquiry_identity *identity,
                                uint8_t status_frame[SV600_STATUS_FRAME_SIZE]);

/* Read the 32-byte GET_HW_STATUS response observed from ScanSnap Home. */
int sv600_read_hardware_status(libusb_device_handle *handle,
                               struct sv600_hardware_status *hardware_status,
                               uint8_t status_frame[SV600_STATUS_FRAME_SIZE]);

#endif
