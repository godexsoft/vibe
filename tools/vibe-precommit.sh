#!/bin/sh
# Runs a spell of this checkout with the Vibe built from it, for pre-commit. When the spell returns false, prints
# only warnings, with paths relative to the repository. An execution error prints the whole log, so the cause stays
# visible.
set -eu

root=$(pwd -P)
vibe=./build/vibe
build="cmake --build build --target vibe"

if [ ! -x "$vibe" ]; then
    echo "$vibe is missing. Build it first, in 'nix develop': cmake -B build -GNinja && $build"
    exit 1
fi

log=$(mktemp)
trap 'rm -f "$log"' EXIT

if "$vibe" cast "$@" >"$log" 2>&1; then
    exit 0
else
    status=$?
fi

if [ "$status" -eq 1 ]; then
    awk -v prefix="$root/" '
        !/^warn: / { next }
        $0 == "warn: Spell reported failure." { next }
        { sub(/^warn: /, "") }
        index($0, prefix) == 1 { $0 = substr($0, length(prefix) + 1) }
        { print }
    ' "$log"
else
    cat "$log"
    echo "If $vibe is older than the spells, build it again: $build"
fi
exit 1
