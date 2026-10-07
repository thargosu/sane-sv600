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

/* Decode the fixed-width text fields returned by standard INQUIRY. */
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
