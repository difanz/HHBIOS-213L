#!/usr/bin/env bash
# Shared start of the Open Watcom build scripts. Source it after setting root.
#   require_tools TOOL...   put $WATCOM on PATH and check the tools exist
#   find_assembler          set assembler to the absolute JWasm path
#   assemble ARG...         run it without the JWASM variable, which it parses
#   begin_output FILE       set output (absolute) and work, a directory that is
#                           removed on exit; a failed build leaves FILE alone
source "$root/tools/source-tree.sh"

require_tools() {
    local tool
    [[ -z ${WATCOM:-} ]] || export PATH="$WATCOM/binl64:$WATCOM/binl:$PATH"
    for tool in "$@"; do
        command -v "$tool" >/dev/null ||
            { echo "Open Watcom tool not found: $tool. Set WATCOM or PATH." >&2; exit 1; }
    done
}

find_assembler() {
    local name=${JWASM:-jwasm}
    assembler=$(command -v "$name") || { echo "JWasm not found: $name" >&2; exit 1; }
    assembler=$(realpath "$assembler")
}

assemble() {
    env -u JWASM "$assembler" -q -Zm -omf "$@"
}

begin_output() {
    mkdir -p "$(dirname -- "$1")"
    output=$(realpath "$1")
    work=$(mktemp -d "$(dirname -- "$output")/.build-XXXXXX")
    trap 'rm -rf "$work"' EXIT
}
