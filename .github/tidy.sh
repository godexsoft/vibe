#!/bin/bash
# Run clang-tidy over every translation unit in build/compile_commands.json, in one pass.
# Headers under src/ and tests/ are checked through HeaderFilterRegex in .clang-tidy.
# With --fix, the same pass also applies the fixes and formats them; review the diff before keeping it,
# since a fix is computed per translation unit and may not suit every user of a shared header.
# Configure first in the clang shell, with Debug so that asserts take part in the analysis:
#   nix develop path:.#clang --command cmake -B build -DCMAKE_BUILD_TYPE=Debug
# Usage: .github/tidy.sh [--fix] [path-regex...]
set -o pipefail

BUILD_DIR="${BUILD_DIR:-build}"
FIX_OPTIONS=()
if [[ "$1" == "--fix" ]]; then
  FIX_OPTIONS=(-fix -format)
  shift
fi

if [[ ! -f "${BUILD_DIR}/compile_commands.json" ]]; then
  echo "Missing ${BUILD_DIR}/compile_commands.json; configure with: cmake -B ${BUILD_DIR} -DCMAKE_BUILD_TYPE=Debug"
  exit 2
fi

# Anchor the filter to this checkout; generated grammar sources in the Nix store also live under src/.
FILES=("$@")
if [[ ${#FILES[@]} -eq 0 ]]; then
  FILES=("^$(pwd -P)/(src|tests)/")
fi

JOBS="$(nproc 2>/dev/null || sysctl -n hw.ncpu)"
run-clang-tidy -j "${JOBS}" -p "${BUILD_DIR}" -quiet -allow-no-checks "${FIX_OPTIONS[@]}" "${FILES[@]}"
