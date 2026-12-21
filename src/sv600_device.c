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

#include "sv600/device.h"

#include "sv600/usb.h"

#include <string.h>

static libusb_device *
find_scan_engine(libusb_context *context)
{
  libusb_device **devices = NULL;
  libusb_device *scanner = NULL;
  ssize_t count = libusb_get_device_list(context, &devices);
  ssize_t index;

  if (count < 0)
    return NULL;
  for (index = 0; index < count; index++) {
    struct libusb_device_descriptor descriptor;

    if (libusb_get_device_descriptor(devices[index], &descriptor)
        == LIBUSB_SUCCESS
        && sv600_usb_function_for(descriptor.idVendor, descriptor.idProduct)
             == SV600_USB_SCAN_ENGINE) {
      scanner = libusb_ref_device(devices[index]);
      break;
    }
  }
  libusb_free_device_list(devices, 1);
  return scanner;
}

int
sv600_device_open(struct sv600_device *device)
{
  libusb_device *scanner;
  int status;

  if (!device)
    return LIBUSB_ERROR_INVALID_PARAM;
  memset(device, 0, sizeof(*device));
  status = libusb_init(&device->context);
  if (status != LIBUSB_SUCCESS) {
    device->context = NULL;
    return status;
  }
  scanner = find_scan_engine(device->context);
  if (!scanner) {
    sv600_device_close(device);
    return LIBUSB_ERROR_NO_DEVICE;
  }
  status = libusb_open(scanner, &device->handle);
  libusb_unref_device(scanner);
  if (status != LIBUSB_SUCCESS) {
    device->handle = NULL;
    sv600_device_close(device);
    return status;
  }
  status = libusb_claim_interface(device->handle, 0);
  if (status != LIBUSB_SUCCESS) {
    sv600_device_close(device);
    return status;
  }
  return LIBUSB_SUCCESS;
}

void
sv600_device_close(struct sv600_device *device)
{
  if (!device)
    return;
  if (device->handle) {
    /* Fails harmlessly if the interface was never claimed. */
    (void)libusb_release_interface(device->handle, 0);
    libusb_close(device->handle);
  }
  if (device->context)
    libusb_exit(device->context);
  device->handle = NULL;
  device->context = NULL;
}

const char *
sv600_device_open_error(int status)
{
  if (status == LIBUSB_ERROR_NO_DEVICE)
    return "ScanSnap SV600 scan engine (04c5:128e) not found";
  if (status == LIBUSB_ERROR_ACCESS)
    return "permission denied opening the scan engine (see docs/device-access.md)";
  if (status == LIBUSB_ERROR_BUSY)
    return "scan engine busy (another program, or a virtual machine, has it)";
  return libusb_error_name(status);
}
