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
#
# One-shot scan: acquire (straight away, or after START with -w), convert, correct geometry, find
# the document on the mat, straighten and crop it, and write a PNG/JPEG/TIFF.
# Intermediate files are removed on success and kept on failure.
#
#   scripts/sv600-scan.sh                 # ./scan-YYYYmmdd-HHMMSS.png
#   scripts/sv600-scan.sh letter.jpg      # ./letter.jpg
#   scripts/sv600-scan.sh -M cards.jpg    # every document: cards-01.jpg, ...
#   scripts/sv600-scan.sh -F bed.png      # whole bed, no cropping
#   scripts/sv600-scan.sh -k page.png     # also keep page.raw and page.ppm
#
#   scripts/sv600-scan.sh -s 1 page.png   # sharpen like ScanSnap (0 = off)
#   scripts/sv600-scan.sh -w page.png     # wait for the START button first
#
# Environment: SV600_MODEL (geometry model JSON, default: the reference model
# in data/), SV600_BUILD (build dir).
# If no document is found on the mat, the whole bed is written instead.

set -euo pipefail

here=$(cd "$(dirname "$(readlink -f "${BASH_SOURCE[0]}")")/.." && pwd)
build=${SV600_BUILD:-$here/build}
model=${SV600_MODEL:-$here/data/geometry-model-v1.json}
keep=0
crop=single
sharpen=()
wait_start=()

usage() {
    echo "usage: ${0##*/} [-k] [-w] [-F|-M] [-s sharpen] [-m model.json] [output.png|.jpg|.tif]" >&2
    exit 2
}

while getopts kwFMs:m:h opt; do
    case $opt in
        k) keep=1 ;;
        w) wait_start=(--wait-start) ;;
        F) crop=none ;;
        M) crop=multi ;;
        s) sharpen=(--sharpen "$OPTARG") ;;
        m) model=$OPTARG ;;
        *) usage ;;
    esac
done
shift $((OPTIND - 1))
[ $# -le 1 ] || usage

output=${1:-scan-$(date +%Y%m%d-%H%M%S).png}
case ${output,,} in
    *.png|*.jpg|*.jpeg|*.tif|*.tiff) ;;
    *) output=$output.png ;;
esac
base=${output%.*}
ext=${output##*.}

for tool in sv600-acquire sv600-raw-to-ppm; do
    [ -x "$build/$tool" ] || { echo "missing $build/$tool; run: cmake --build build" >&2; exit 1; }
done
[ -r "$model" ] || { echo "geometry model not found: $model (set SV600_MODEL or -m)" >&2; exit 1; }

# Check every name this run may write before scanning; the tools also refuse
# to overwrite at write time, should a file appear meanwhile.
targets=("$output")
[ "$crop" != multi ] || targets+=("$base"-[0-9][0-9]."$ext")
[ "$keep" = 0 ] || targets+=("$base.raw" "$base.ppm")
for target in "${targets[@]}"; do
    [ ! -e "$target" ] || { echo "refusing to overwrite $target" >&2; exit 1; }
done

umask 077
work=$(mktemp -d "${TMPDIR:-/tmp}/sv600-scan.XXXXXX")
# On failure the work files are kept, so a scan is never lost to a later step.
cleanup() {
    if [ "$1" = 0 ]; then
        rm -rf "$work"
    else
        echo "intermediate files kept in $work" >&2
    fi
}
trap 'cleanup $?' EXIT

[ ${#wait_start[@]} -eq 0 ] || echo "Press START on the scanner..."
"$build/sv600-acquire" --execute "${wait_start[@]}" --output "$work/scan.raw"
echo "Converting..."
"$build/sv600-raw-to-ppm" --input "$work/scan.raw" --output "$work/scan.ppm" \
    --width 5572 --height 4429 --drop-trailing-rows 8 >/dev/null
full_bed() {
    "$here/tools/sv600-geometry.py" apply --input "$work/scan.ppm" \
        --model "$model" --output "$output" "${sharpen[@]}" >/dev/null
}

echo "Correcting geometry..."
if [ "$crop" = none ]; then
    full_bed
else
    # Find documents on raw device values, where the mat is darkest; each
    # crop is converted to sRGB afterwards.
    "$here/tools/sv600-geometry.py" apply --no-colour --input "$work/scan.ppm" \
        --model "$model" --output "$work/corrected.ppm" >/dev/null
    echo "Cropping..."
    multi=()
    [ "$crop" = multi ] && multi=(--multi)
    status=0
    "$here/tools/sv600-crop.py" --to-srgb "${sharpen[@]}" --input "$work/corrected.ppm" \
        --output "$output" "${multi[@]}" || status=$?
    case $status in
        0) ;;
        3) echo "No document found; writing the whole bed instead" >&2
           full_bed ;;
        *) echo "Cropping failed (exit $status)" >&2
           exit "$status" ;;
    esac
fi

if [ "$keep" = 1 ]; then
    # mv -n would skip silently; fail instead, which keeps the work files.
    for kept in raw ppm; do
        if [ -e "$base.$kept" ] || ! mv "$work/scan.$kept" "$base.$kept"; then
            echo "cannot keep $base.$kept" >&2
            exit 1
        fi
    done
fi
[ "$crop" != none ] || echo "Wrote $output"
