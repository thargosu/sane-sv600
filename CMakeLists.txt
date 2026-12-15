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
  endif()
endif()
