#!/usr/bin/env bash
# Link a freestanding real-mode assembly module with shared WCC routines.
# build-module.sh source.asm output.com [source-root] [8086|386|586] [common ...]
set -euo pipefail
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
input=$(realpath "$1")
source_dir=$(realpath "${3:-$root/src}")
source "$root/tools/cpu-target.sh" "${4:-8086}"
source "$root/tools/watcom-env.sh"
require_tools wcc wlink
find_assembler
source_includes "$source_dir"
common_sources=("${@:5}")
if ((${#common_sources[@]} == 0)); then
    case "$(basename "$input" | tr '[:lower:]' '[:upper:]')" in
        CKBD.ASM) common_sources=(text_edit pinyin);;
        CGA11.ASM|CGA16.ASM) common_sources=(cga_text);;
        KEYEDIT.ASM) common_sources=(text_edit);;
        *) common_sources=(frame);;
    esac
fi
begin_output "$2"
cd "$work"

assemble -0 -DHH_CPU="$cpu_flag" "${asm_includes[@]}" -Fomain.obj "$input"
objects=main.obj
for common in "${common_sources[@]}"; do
    c_flags=("${common_c_flags[@]}")
    case "$common" in
        frame|text_edit) c_source="$source_dir/common/$common.c";;
        pinyin) c_source="$source_dir/input/pinyin.c";;
        cga_text) c_source="$source_dir/video/cga_text.c"
            # Inlining and loop cloning cost 1.2 KB here and gain nothing. Jump
            # tables need the code in the group that CS and DS point to.
            c_flags=(-q -"$cpu_flag" -bt=dos -ms -zu -s -os -zl -zlf -g=DGROUP
                     -dCGA_ROWS="$(basename "$input" .ASM | tr -cd '0-9')");;
        *) echo "Unknown shared routine: $common" >&2; exit 2;;
    esac
    wcc "${c_flags[@]}" -nt=COMMON_TEXT -nc=COMMON -fo="$common.obj" "$c_source"
    objects+=",$common.obj"
done
wlink option quiet option nodefaultlibs format dos com option map=module.map \
    name module.com file "$objects" \
    order clname CODE clname COMMON clname DATA clname BSS clname TAIL
cp module.com "$output"
cp module.map "${output%.*}.map"
