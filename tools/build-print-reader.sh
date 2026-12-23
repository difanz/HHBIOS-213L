#!/usr/bin/env bash
# Freestanding 8086 printer font reader; all three sizes use the same C backend.
# build-print-reader.sh 24|32|40 output.com [source-root]
set -euo pipefail
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
size=$1
source_dir=$(realpath "${3:-$root/src}")
case "$size" in 24|32|40) ;; *) echo 'Printing size must be 24, 32 or 40' >&2; exit 2;; esac
source "$root/tools/watcom-env.sh"
require_tools wcc wlink
find_assembler
begin_output "$2"
cd "$work"

for source in font/bitmap font/print_font common/font_file; do
    wcc -q -0 -bt=dos -ms -s -os -oi -zl -zlf -dPRINT_SIZE="$size" \
        -fo="${source##*/}.obj" "$source_dir/$source.c"
done
assemble -0 -DPRINT_SIZE="$size" -Fobridge.obj "$source_dir/font/print_font.asm"
wlink option quiet option nodefaultlibs format dos com option map=reader.map \
    name reader.com file bridge.obj,bitmap.obj,print_font.obj,font_file.obj \
    order clname CODE clname DATA clname BSS clname ZZEND clname TAIL clname INIT
cp reader.com "$output"
cp reader.map "${output%.*}.map"
