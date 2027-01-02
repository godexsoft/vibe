#!/bin/sh
# Checks that `lint` finds the same with remembered clean files as without them, for the changes since a commit.
# Usage: tools/check-clean-files.sh <commit>
# Lints the commit and then HEAD in a scratch worktree, both with ./build/vibe and the spells of HEAD, because other
# spells would make every check look at all files again.
set -eu

base=$(git rev-parse --verify "$1^{commit}")
head=$(git rev-parse HEAD)
root=$(git rev-parse --show-toplevel)
vibe=$root/build/vibe
scratch=$(mktemp -d)
trap 'cd "$root"; git worktree remove --force "$scratch/project"; rm -rf "$scratch"' EXIT
export VIBE_RELIC_DIR="$scratch/relics"

checkout() {
    git checkout --quiet --force --detach "$1"
    git checkout --quiet "$head" -- spells .spells
}

# Findings make the spell fail, so the summary tells whether it checked the files.
lint() {
    name=$1
    shift
    "$vibe" --verbose cast lint "$@" >"$scratch/$name.txt" 2>"$scratch/$name.log" || true
    if ! grep '^info: Ran ' "$scratch/$name.log"; then
        cat "$scratch/$name.log"
        exit 1
    fi
}

git worktree add --quiet --detach "$scratch/project" "$base"
cd "$scratch/project"
checkout "$base"
lint base
checkout "$head"
lint remembered
grep -E '^debug: .*: (checking [0-9]+ of|every file is known)' "$scratch/remembered.log"
lint full clean=check

if ! diff "$scratch/full.txt" "$scratch/remembered.txt"; then
    echo "Remembered clean files change the findings: '<' is only found by a full lint, '>' only with them."
    exit 1
fi
echo "Remembered clean files do not change the findings."
