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

#ifndef SV600_DEVICE_H
#define SV600_DEVICE_H

#include <libusb-1.0/libusb.h>

/* An opened SV600 scan engine with interface 0 claimed. */
struct sv600_device {
  libusb_context *context;
  libusb_device_handle *handle;
};

/* Opens the first attached scan engine (04c5:128e) and claims interface 0.
 * Returns LIBUSB_SUCCESS, or a libusb error code with nothing left open:
 * LIBUSB_ERROR_NO_DEVICE when no scan engine is attached. */
int sv600_device_open(struct sv600_device *device);

/* Releases and closes everything sv600_device_open acquired.  Safe on a
 * zero-initialised or already closed device. */
void sv600_device_close(struct sv600_device *device);

/* A short human-readable reason for a failed sv600_device_open. */
const char *sv600_device_open_error(int status);

#endif
