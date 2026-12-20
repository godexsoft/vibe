#!/bin/sh
# Search C++ symbols with fzf and open the selected location in an editor.
set -eu

command -v fzf >/dev/null 2>&1 || { echo 'fzf is required' >&2; exit 1; }
if [ ! -x ./build/vibe ]; then
    echo 'Run this script from the Vibe repository root after building ./build/vibe' >&2
    exit 1
fi

if [ "$#" -gt 0 ]; then
    set -- "paths=$(IFS=:; printf '%s' "$*")"
fi

index_file=$(mktemp)
trap 'rm -f "$index_file"' EXIT HUP INT TERM
./build/vibe cast symbol-jump "$@" > "$index_file"

selection=$(fzf --delimiter="$(printf '\t')" --with-nth=1,2 \
    --header='Symbol  Kind  (Enter to open source)' < "$index_file") || exit 0
[ -n "$selection" ] || exit 0

source_file=$(printf '%s\n' "$selection" | cut -f3)
source_line=$(printf '%s\n' "$selection" | cut -f4)
"${VISUAL:-${EDITOR:-vi}}" "+$source_line" "$source_file"
