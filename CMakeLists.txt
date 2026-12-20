# sane-sv600: open Linux support for the ScanSnap SV600 overhead scanner
# Copyright (C) 2026 ThArGos
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program.  If not, see <https://www.gnu.org/licenses/>.
#
# Additional permission under GNU GPL version 3 section 7
#
# As a special exception, the copyright holders of sane-sv600 give
# permission for additional uses of this program, modelled on the SANE
# exception.  If you link this program's library code with other files
# to produce an executable, such as a SANE front end that loads it as a
# backend, this does not by itself cause the resulting executable to be
# covered by the GNU General Public License.  Your use of that
# executable is in no way restricted on account of linking this library
# code into it.
#
# This exception does not, however, invalidate any other reasons why
# the executable file might be covered by the GNU General Public
# License.
#
# If you modify this program, you may extend this exception to your
# version of it, but you are not obliged to do so.  If you do not wish
# to do so, delete this exception statement from your version.

cmake_minimum_required(VERSION 3.20)

project(scansnap_sv600 VERSION 0.1.0 LANGUAGES C)

include(CTest)

find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBUSB REQUIRED IMPORTED_TARGET libusb-1.0)

add_library(sv600_usb STATIC
  src/sv600_usb.c
  src/sv600_transport.c
  src/sv600_vpd.c
  src/sv600_scan_plan.c
)
target_include_directories(sv600_usb
  PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_link_libraries(sv600_usb PUBLIC PkgConfig::LIBUSB)
target_compile_features(sv600_usb PUBLIC c_std_11)
target_compile_options(sv600_usb PRIVATE -Wall -Wextra -Wpedantic -Werror)

add_executable(sv600-inspect tools/sv600-inspect.c)
target_link_libraries(sv600-inspect PRIVATE sv600_usb)
target_compile_options(sv600-inspect PRIVATE -Wall -Wextra -Wpedantic -Werror)

add_executable(sv600-inquiry-frame tools/sv600-inquiry-frame.c)
target_link_libraries(sv600-inquiry-frame PRIVATE sv600_usb)
target_compile_options(sv600-inquiry-frame PRIVATE -Wall -Wextra -Wpedantic -Werror)

add_executable(sv600-inquiry tools/sv600-inquiry.c)
target_link_libraries(sv600-inquiry PRIVATE sv600_usb)
target_compile_options(sv600-inquiry PRIVATE -Wall -Wextra -Wpedantic -Werror)

add_executable(sv600-vpd tools/sv600-vpd.c)
target_link_libraries(sv600-vpd PRIVATE sv600_usb)
target_compile_options(sv600-vpd PRIVATE -Wall -Wextra -Wpedantic -Werror)

add_executable(sv600-status tools/sv600-status.c)
target_link_libraries(sv600-status PRIVATE sv600_usb)
target_compile_options(sv600-status PRIVATE -Wall -Wextra -Wpedantic -Werror)

add_executable(sv600-scan-plan tools/sv600-scan-plan.c)
target_link_libraries(sv600-scan-plan PRIVATE sv600_usb)
target_compile_options(sv600-scan-plan PRIVATE -Wall -Wextra -Wpedantic -Werror)

add_executable(sv600-acquire tools/sv600-acquire.c)
target_link_libraries(sv600-acquire PRIVATE sv600_usb)
target_compile_options(sv600-acquire PRIVATE -Wall -Wextra -Wpedantic -Werror)

add_executable(sv600-raw-inspect tools/sv600-raw-inspect.c)
target_compile_options(sv600-raw-inspect PRIVATE -Wall -Wextra -Wpedantic -Werror)

add_executable(sv600-raw-to-ppm tools/sv600-raw-to-ppm.c)
target_compile_options(sv600-raw-to-ppm PRIVATE -Wall -Wextra -Wpedantic -Werror)

if(BUILD_TESTING)
  add_executable(test_sv600_usb tests/test_sv600_usb.c)
  target_link_libraries(test_sv600_usb PRIVATE sv600_usb)
  target_compile_options(test_sv600_usb PRIVATE -Wall -Wextra -Wpedantic -Werror)
  add_test(NAME sv600_usb COMMAND test_sv600_usb)

  find_package(Python3 COMPONENTS Interpreter)
  if(Python3_Interpreter_FOUND)
    add_test(NAME sv600_geometry
      COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_sv600_geometry.py)
    add_test(NAME sv600_crop
      COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_sv600_crop.py)
    add_test(NAME sv600_scan
      COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_sv600_scan.py
              $<TARGET_FILE_DIR:sv600-raw-to-ppm>)
  endif()
endif()
