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

set -euo pipefail

readonly vendor_id='04c5'
readonly scanner_product='128e'
readonly camera_product='13ba'

output_dir=''

usage() {
  cat <<'EOF'
Usage: scripts/probe-sv600.sh [--output DIRECTORY]

Collects read-only USB, sysfs, udev, and kernel-binding information for Fujitsu
ScanSnap SV600 functions (04c5:128e and 04c5:13ba). The report can contain a
USB serial number; redact it before sharing publicly.
EOF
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

{
  echo 'ScanSnap SV600 read-only probe'
  echo "UTC: $(date -u +%FT%TZ)"
  echo "Kernel: $(uname -srmo)"
  echo
  echo 'Safety: this report is collected without opening USB data endpoints or sending device commands.'
  echo 'Privacy: USB serial numbers may appear below; redact before publishing.'
  echo
} >"$report"
printf 'sysfs_path\tbus\tdevice\tvendor\tproduct\tproduct_name\tserial\n' >"$devices"

found=0
shopt -s nullglob
for sysfs_device in /sys/bus/usb/devices/*; do
  [[ -f $sysfs_device/idVendor && -f $sysfs_device/idProduct ]] || continue
  [[ $(<"$sysfs_device/idVendor") == "$vendor_id" ]] || continue

  product=$(read_attribute "$sysfs_device/idProduct")
  [[ $product == "$scanner_product" || $product == "$camera_product" ]] || continue
  found=1

  name=$(basename "$sysfs_device")
  bus=$(read_attribute "$sysfs_device/busnum")
  device=$(read_attribute "$sysfs_device/devnum")
  product_name=$(read_attribute "$sysfs_device/product")
  serial=$(read_attribute "$sysfs_device/serial")
  printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\n' \
    "$sysfs_device" "$bus" "$device" "$vendor_id" "$product" \
    "$product_name" "$serial" >>"$devices"

  {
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
      udevadm info --query=property --path="$sysfs_device" 2>&1 || true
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
  } >>"$report"
done

if (( ! found )); then
  {
    echo 'No SV600 USB function found.'
    echo 'Expected IDs: 04c5:128e (scan engine), 04c5:13ba (UVC camera).'
    echo 'Check the USB cable/power and rerun after the device enumerates.'
  } >>"$report"
fi

sha256sum "$report" "$devices" >"$output_dir/SHA256SUMS"
printf 'Wrote %s\n' "$output_dir"
printf 'Review %s before sharing; it may contain the USB serial number.\n' "$report"
