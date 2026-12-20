#!/bin/sh
# Runs a vibe spell for pre-commit. When the spell returns false, prints only warnings, with paths
# relative to the repository. An execution error prints the whole log, so the cause stays visible.
set -eu

root=$(pwd -P)
if [ "${VIBE_USE_LOCAL:-}" = 1 ]; then
    set -- ./build/vibe cast "$@"
    prefix="$root/"
else
    set -- docker run --rm -v "$root:/src:ro" \
        godexsoft/vibe@sha256:d20716dcfbcbb2ba0f0cb3760a88f15bac3c287d0937e6f84d3bf2ab8eb1524f \
        cast "$@"
    prefix="/src/"
fi

log=$(mktemp)
trap 'rm -f "$log"' EXIT

if "$@" >"$log" 2>&1; then
    exit 0
else
    status=$?
fi

if [ "$status" -eq 1 ]; then
    awk -v prefix="$prefix" '
        !/^warn: / { next }
        $0 == "warn: Spell reported failure." { next }
        { sub(/^warn: /, "") }
        index($0, prefix) == 1 { $0 = substr($0, length(prefix) + 1) }
        { print }
    ' "$log"
else
    cat "$log"
fi
exit 1
