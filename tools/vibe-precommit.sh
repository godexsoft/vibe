#!/bin/sh
# Runs a spell of this checkout with the Vibe built from it, for pre-commit. When the spell returns false, prints
# what it found and its warnings. An execution error prints the whole log, so the cause stays visible.
set -eu

vibe=./build/vibe
build="cmake --build build --target vibe"

if [ ! -x "$vibe" ]; then
    echo "$vibe is missing. Build it first, in 'nix develop': cmake -B build -GNinja && $build"
    exit 1
fi

log=$(mktemp)
trap 'rm -f "$log"' EXIT

if "$vibe" cast "$@" 2>"$log"; then
    exit 0
else
    status=$?
fi

if [ "$status" -eq 1 ]; then
    grep -E '^(warn|error): ' "$log" | grep -vxF 'warn: Spell reported failure.' || true
else
    cat "$log"
    echo "If $vibe is older than the spells, build it again: $build"
fi
exit 1
