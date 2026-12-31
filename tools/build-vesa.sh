#!/usr/bin/env bash
# Freestanding 386 real-mode COM: no CRT, heap, extender or absolute paths.
# build-vesa.sh [output.com] [source-root] [386|586]
set -euo pipefail
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
source_dir=$(realpath "${2:-$root/src}")
source "$root/tools/cpu-target.sh" "${3:-386}"
if ((cpu_flag < 3)); then
    echo 'VESA requires a 386 or newer CPU target' >&2
    exit 2
fi
source "$root/tools/watcom-env.sh"
require_tools wcc wlink
find_assembler
source_includes "$source_dir"
begin_output "${1:-$root/build/VESA.COM}"
vesa="$source_dir/video/vesa"
common="$source_dir/common"
cd "$work"

flags=(-q -"$cpu_flag" -bt=dos -ms -s -os -zl -zlf)
# Installation code: the resident image ends before INIT.
discarded=(-nt=INIT_TEXT -nc=INIT)
objects=()
compile() { # source.c [flag ...]
    local object
    object=$(basename "$1" .c)_c.obj
    wcc "${flags[@]}" "${@:2}" -fo="$object" "$1"
    objects+=("$object")
}
module() { # source.asm [flag ...]
    local object
    object=$(basename "$1" .asm)_a.obj
    assemble "${@:2}" "${asm_includes[@]}" -Fo"$object" "$1"
    objects+=("$object")
}

# The entry point must come first in the image.
module "$vesa/vesa.asm" -0 -DHH_CPU=3
for name in mode console pan state status int10 font raster; do
    compile "$vesa/vesa_$name.c"
done
compile "$vesa/vesa_init.c" "${discarded[@]}"
# Resident for a direct-color mode only.
compile "$vesa/vesa_direct.c" -nt=DIRECT_TEXT -nc=DIRECT
compile "$vesa/vesa_mouse.c" -zu
compile "$common/font_file.c" "${discarded[@]}"
compile "$common/font_layout.c"
wcc "${common_c_flags[@]}" -fo=frame_c.obj "$common/frame.c"
objects+=(frame_c.obj)
for name in font raster mouse; do
    module "$vesa/vesa_$name.asm" -0
done
module "$vesa/vesa_lfb.asm" -3

wlink option quiet option nodefaultlibs format dos com \
    option map=vesa.map name vesa.com file "$(IFS=,; echo "${objects[*]}")" \
    order clname CODE clname DATA clname BSS clname ZZEND clname DIRECT clname DIRECTEND clname TAIL \
    clname INIT clname ZZINIT
cp vesa.com "$output"
cp vesa.map "${output%.*}.map"
