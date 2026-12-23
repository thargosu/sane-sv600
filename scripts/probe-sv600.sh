#!/usr/bin/env bash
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
# Collect non-invasive identification evidence for a ScanSnap SV600.
# This script performs only descriptor/sysfs/udev reads. It does not send scan
# commands, claim an interface, detach a kernel driver, or write to USB.
# USB serial numbers are replaced with <redacted> before anything is written.

set -euo pipefail

readonly vendor_id='04c5'
readonly scanner_product='128e'
readonly camera_product='13ba'
readonly redacted='<redacted>'
readonly report_url='https://github.com/thargosu/sane-sv600/issues/new?template=device-report.yml'
# SV600_PROBE_SYSFS points the script at a fake sysfs tree (tests only).
readonly usb_devices=${SV600_PROBE_SYSFS:-/sys/bus/usb/devices}

output_dir=''
# Serial numbers to remove from the outputs (see redact).
secrets=()

usage() {
  cat <<'EOF'
Usage: scripts/probe-sv600.sh [--output DIRECTORY]

Collects read-only USB, sysfs, udev, and kernel-binding information for Fujitsu
ScanSnap SV600 functions (04c5:128e and 04c5:13ba). USB serial numbers are
replaced with <redacted>, so the report can be shared as it is.
EOF
}

remember_secret() {
  local value=$1
  # One to three characters cannot identify a unit, and replacing them
  # everywhere would garble the report.
  if ((${#value} >= 4)); then
    secrets+=("$value")
  fi
}

# Copy stdin to stdout with every secret replaced.  A quoted pattern in
# ${line//"$secret"/...} matches literally.
redact() {
  local line secret
  while IFS= read -r line || [[ -n $line ]]; do
    for secret in "${secrets[@]}"; do
      line=${line//"$secret"/"$redacted"}
    done
    printf '%s\n' "$line"
  done
}

udev_properties() {
  udevadm info --query=property --path="$1" 2>&1 || true
}

read_attribute() {
  local path=$1
  if [[ -r $path ]]; then
    cat -- "$path"
  fi
}

interface_driver() {
  local link=$1/driver
  if [[ -L $link ]]; then
    basename "$(readlink "$link")"
  else
    printf 'unbound'
  fi
}

while (($#)); do
  case "$1" in
    --output)
      (($# >= 2)) || { echo '--output needs a directory' >&2; exit 2; }
      output_dir=$2
      shift 2
      ;;
    --help|-h)
      usage
      exit 0
      ;;
    *)
      echo "unknown argument: $1" >&2
      usage >&2
      exit 2
      ;;
  esac
done

if [[ -z $output_dir ]]; then
  output_dir="captures/probe-$(date -u +%Y%m%dT%H%M%SZ)"
fi
if [[ -e $output_dir ]]; then
  echo "refusing to overwrite existing path: $output_dir" >&2
  exit 2
fi

mkdir -p "$output_dir"
report="$output_dir/report.txt"
devices="$output_dir/devices.tsv"

sv600_functions=()
shopt -s nullglob
for sysfs_device in "$usb_devices"/*; do
  [[ -f $sysfs_device/idVendor && -f $sysfs_device/idProduct ]] || continue
  [[ $(<"$sysfs_device/idVendor") == "$vendor_id" ]] || continue
  product=$(read_attribute "$sysfs_device/idProduct")
  [[ $product == "$scanner_product" || $product == "$camera_product" ]] || continue
  sv600_functions+=("$sysfs_device")
done

# Collect the serial numbers first, so that they never reach the disk.
for sysfs_device in "${sv600_functions[@]}"; do
  remember_secret "$(read_attribute "$sysfs_device/serial")"
  if command -v udevadm >/dev/null 2>&1; then
    # udev's escaped form, which ID_SERIAL and ID_USB_SERIAL also contain.
    while IFS= read -r line; do
      case $line in
        ID_SERIAL_SHORT=*|ID_USB_SERIAL_SHORT=*) remember_secret "${line#*=}" ;;
      esac
    done < <(udev_properties "$sysfs_device")
  fi
done

{
  printf 'sysfs_path\tbus\tdevice\tvendor\tproduct\tproduct_name\tserial\n'
  for sysfs_device in "${sv600_functions[@]}"; do
    printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\n' \
      "$sysfs_device" \
      "$(read_attribute "$sysfs_device/busnum")" \
      "$(read_attribute "$sysfs_device/devnum")" \
      "$vendor_id" \
      "$(read_attribute "$sysfs_device/idProduct")" \
      "$(read_attribute "$sysfs_device/product")" \
      "$(read_attribute "$sysfs_device/serial")"
  done
} | redact >"$devices"

{
  echo 'ScanSnap SV600 read-only probe'
  echo "UTC: $(date -u +%FT%TZ)"
  echo "Kernel: $(uname -srmo)"
  echo
  echo 'Safety: this report is collected without opening USB data endpoints or sending device commands.'
  echo "Privacy: USB serial numbers are replaced with $redacted."
  echo

  for sysfs_device in "${sv600_functions[@]}"; do
    name=$(basename "$sysfs_device")
    product=$(read_attribute "$sysfs_device/idProduct")
    bus=$(read_attribute "$sysfs_device/busnum")
    device=$(read_attribute "$sysfs_device/devnum")
    echo "## $name ($vendor_id:$product)"
    echo "sysfs: $sysfs_device"
    echo "bus/device: $bus/$device"
    echo "role: $([[ $product == "$scanner_product" ]] && echo 'scan engine' || echo 'UVC camera')"
    echo
    echo '### USB sysfs attributes'
    for attribute in manufacturer product serial bcdDevice speed version maxchild; do
      if [[ -r $sysfs_device/$attribute ]]; then
        printf '%s: %s\n' "$attribute" "$(read_attribute "$sysfs_device/$attribute")"
      fi
    done
    echo
    echo '### Interface bindings'
    for interface in "$sysfs_device":*; do
      [[ -d $interface ]] || continue
      printf '%s class=%s subclass=%s protocol=%s driver=%s\n' \
        "$(basename "$interface")" \
        "$(read_attribute "$interface/bInterfaceClass")" \
        "$(read_attribute "$interface/bInterfaceSubClass")" \
        "$(read_attribute "$interface/bInterfaceProtocol")" \
        "$(interface_driver "$interface")"
    done
    echo
    if command -v udevadm >/dev/null 2>&1; then
      echo '### udev properties'
      udev_properties "$sysfs_device"
      echo
    fi
    if command -v lsusb >/dev/null 2>&1; then
      echo '### lsusb descriptor dump (GET_DESCRIPTOR reads only)'
      lsusb -v -s "$bus:$device" 2>&1 || true
      echo
    else
      echo 'lsusb not installed; install usbutils for a descriptor dump.'
      echo
    fi
  done

  if ((${#sv600_functions[@]} == 0)); then
    echo 'No SV600 USB function found.'
    echo 'Expected IDs: 04c5:128e (scan engine), 04c5:13ba (UVC camera).'
    echo 'Check the USB cable/power and rerun after the device enumerates.'
  fi
} | redact >"$report"

# Belt and braces: the filter is literal, so this should never trigger.
for secret in "${secrets[@]}"; do
  if grep -qF -- "$secret" "$report" "$devices"; then
    echo "a serial number is still in $output_dir; do not share it" >&2
    exit 1
  fi
done

sha256sum "$report" "$devices" >"$output_dir/SHA256SUMS"
printf 'Wrote %s (USB serial numbers replaced with %s).\n' "$output_dir" "$redacted"
if ((${#sv600_functions[@]})); then
  printf 'To share it, open a device report and paste in %s:\n  %s\n' "$report" "$report_url"
else
  printf 'No SV600 found; see %s.\n' "$report"
fi
