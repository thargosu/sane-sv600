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

#include "sv600/usb.h"
#include "sv600/transport.h"
#include "sv600/vpd.h"
#include "sv600/scan_plan.h"

/* The checks below are the tests: keep them in release builds too. */
#undef NDEBUG
#include <assert.h>
#include <stddef.h>
#include <string.h>

static void
test_identification(void)
{
  assert(sv600_usb_function_for(0x04c5, 0x128e) == SV600_USB_SCAN_ENGINE);
  assert(sv600_usb_function_for(0x04c5, 0x13ba) == SV600_USB_CAMERA);
  assert(sv600_usb_function_for(0x04c5, 0x0001) == SV600_USB_UNKNOWN);
  assert(sv600_usb_function_for(0x0000, 0x128e) == SV600_USB_UNKNOWN);
}

static void
test_scanner_transport(void)
{
  static const struct libusb_endpoint_descriptor endpoints[] = {
    { .bEndpointAddress = 0x81, .bmAttributes = LIBUSB_TRANSFER_TYPE_BULK,
      .wMaxPacketSize = 512 },
    { .bEndpointAddress = 0x02, .bmAttributes = LIBUSB_TRANSFER_TYPE_BULK,
      .wMaxPacketSize = 512 },
  };
  static const struct libusb_interface_descriptor alternate = {
    .bInterfaceNumber = 0,
    .bNumEndpoints = 2,
    .bInterfaceClass = LIBUSB_CLASS_VENDOR_SPEC,
    .bInterfaceSubClass = 0xff,
    .bInterfaceProtocol = 0xff,
    .endpoint = endpoints,
  };
  static const struct libusb_interface interface = {
    .altsetting = &alternate,
    .num_altsetting = 1,
  };
  static const struct libusb_config_descriptor configuration = {
    .bNumInterfaces = 1,
    .interface = &interface,
  };
  struct sv600_scanner_transport transport;

  memset(&transport, 0, sizeof(transport));
  assert(sv600_find_scanner_transport(&configuration, &transport));
  assert(transport.interface_number == 0);
  assert(transport.bulk_in_endpoint == 0x81);
  assert(transport.bulk_out_endpoint == 0x02);
  assert(transport.bulk_in_packet_size == 512);
  assert(transport.bulk_out_packet_size == 512);
}

static void
test_command_framing(void)
{
  uint8_t cdb[SV600_STANDARD_INQUIRY_CDB_SIZE];
  uint8_t frame[SV600_COMMAND_FRAME_SIZE];

  sv600_build_standard_inquiry_cdb(cdb);
  assert(cdb[0] == 0x12);
  assert(cdb[4] == SV600_STANDARD_INQUIRY_REPLY_SIZE);
  assert(sv600_build_command_frame(frame, cdb, sizeof(cdb)));
  assert(frame[0] == SV600_COMMAND_FRAME_CODE);
  assert(frame[SV600_COMMAND_CDB_OFFSET] == 0x12);
  assert(frame[SV600_COMMAND_CDB_OFFSET + 4]
         == SV600_STANDARD_INQUIRY_REPLY_SIZE);
  assert(frame[SV600_COMMAND_CDB_OFFSET - 1] == 0);
  assert(!sv600_build_command_frame(frame, cdb, 0));
  assert(!sv600_build_command_frame(frame, cdb,
                                    SV600_COMMAND_FRAME_SIZE));
}

static void
test_image_ready_poll_cdb(void)
{
  static const uint8_t expected[10] = {
    0xf1, 0x10, 0, 0, 0, 0, 0x07, 0x65, 0x9c, 0
  };
  uint8_t cdb[10];

  sv600_build_image_ready_poll_cdb(cdb);
  assert(memcmp(cdb, expected, sizeof(expected)) == 0);
}

static void
test_image_read_cdb(void)
{
  /* Byte-for-byte the READ (10) that Windows sends for each image block. */
  static const uint8_t expected[10] = {
    0x28, 0, 0, 0, 0, 0, 0x07, 0x65, 0x9c, 0
  };
  uint8_t cdb[10];

  sv600_build_image_read_cdb(cdb);
  assert(memcmp(cdb, expected, sizeof(expected)) == 0);
}

static void
test_inquiry_decoding(void)
{
  uint8_t reply[SV600_STANDARD_INQUIRY_REPLY_SIZE] = {0};
  struct sv600_inquiry_identity identity;

  reply[0] = 6;
  memcpy(reply + 8, "FUJITSU ", 8);
  memcpy(reply + 16, "ScanSnap SV600   ", 16);
  memcpy(reply + 32, "0100", 4);
  assert(sv600_decode_standard_inquiry(reply, sizeof(reply), &identity));
  assert(identity.peripheral_device_type == 6);
  assert(strcmp(identity.vendor, "FUJITSU") == 0);
  assert(strcmp(identity.product, "ScanSnap SV600") == 0);
  assert(strcmp(identity.revision, "0100") == 0);
  assert(!sv600_decode_standard_inquiry(reply, 35, &identity));
}

static void
test_vpd_decoding(void)
{
  uint8_t reply[44] = {0};
  struct sv600_vpd_summary summary;

  reply[1] = 0xf0;
  reply[4] = 0x73;
  reply[5] = 0x01;
  reply[6] = 0x2c;
  reply[7] = 0x01;
  reply[8] = 0x2c;
  reply[10] = 0x01;
  reply[11] = 0x2c;
  reply[12] = 0x01;
  reply[13] = 0x2c;
  reply[14] = 0x01;
  reply[15] = 0x2c;
  reply[16] = 0x01;
  reply[17] = 0x2c;
  reply[19] = 0x40;
  reply[22] = 0x15;
  reply[23] = 0xe0;
  reply[26] = 0x10;
  reply[27] = 0x60;
  reply[28] = 0x80;
  reply[32] = 0x42;
  reply[34] = 0x08;
  assert(sv600_decode_vpd_f0(reply, sizeof(reply), &summary));
  assert(summary.advertised_payload_length == 0x73);
  assert(summary.basic_x_resolution == 300);
  assert(summary.basic_y_resolution == 300);
  assert(summary.standard_300_dpi);
  assert(summary.maximum_window_width == 5600);
  assert(summary.maximum_window_length == 4192);
  assert(summary.buffer_bytes == 0x08000000);
  assert(summary.color);
  assert(summary.flatbed);
  assert(summary.operator_panel);
  assert(!summary.advertised_hardware_status);
  assert(!summary.advertised_scan);
}

static void
test_scan_plan(void)
{
  struct sv600_scan_plan plan;

  assert(sv600_build_a3_300_scan_plan(&plan));
  assert(plan.step_count == SV600_SCAN_PLAN_MAX_STEPS);
  assert(plan.steps[0].cdb[0] == 0x15);
  assert(plan.steps[1].cdb[0] == 0x1d);
  assert(plan.steps[1].payload_size == 17);
  assert(memcmp(plan.steps[1].payload, "SET SCAN        ", 16) == 0);
  assert(plan.steps[1].payload[16] == 0);
  assert(plan.steps[2].payload_size == 19);
  assert(plan.steps[5].payload[16] == 1);
  assert(plan.steps[6].payload[16] == 0);
  assert(plan.steps[7].cdb[0] == 0x2a);
  assert(plan.steps[7].payload_size == 266);
  assert(plan.steps[7].payload[10] == 0);
  assert(plan.steps[7].payload[265] == 255);
  assert(plan.steps[9].cdb[0] == 0x24);
  assert(plan.steps[9].payload_size == 72);
  assert(plan.steps[9].payload[10] == 0x01);
  assert(plan.steps[9].payload[11] == 0x2c);
  assert(plan.steps[9].payload[24] == 0x57);
  assert(plan.steps[9].payload[25] == 0x10);
  assert(plan.steps[9].payload[48] == 0xc1);
  assert(plan.steps[9].payload[61] == 0xc0);
  assert(plan.steps[10].cdb[0] == 0x1b);
  assert(plan.steps[10].payload_size == 1);
  /* Host timing captured from Windows (see sv600_scan_plan.c). */
  assert(plan.steps[0].timing.settle_ms == 150);
  assert(plan.steps[0].timing.read_status);
  assert(plan.steps[0].timing.after_status_ms == 600);
  assert(plan.steps[2].timing.settle_ms == 20 && plan.steps[2].timing.read_status);
  assert(plan.steps[3].timing.settle_ms == 60 && !plan.steps[3].timing.read_status);
  assert(plan.steps[4].timing.settle_ms == 8 && plan.steps[4].timing.read_status);
  assert(!plan.steps[1].timing.read_status && plan.steps[1].timing.settle_ms == 0);
  assert(!plan.steps[10].timing.read_status && plan.steps[10].timing.settle_ms == 0);
  assert(plan.steps[10].payload[0] == 0);
  assert(!sv600_build_a3_300_scan_plan(NULL));
}

int
main(void)
{
  test_identification();
  test_scanner_transport();
  test_command_framing();
  test_image_ready_poll_cdb();
  test_image_read_cdb();
  test_inquiry_decoding();
  test_vpd_decoding();
  test_scan_plan();
  return 0;
}
