#!/usr/bin/env bash

set -euo pipefail

name=$1
source=$2
repository=${GITHUB_REPOSITORY:?}
branch=badge-data

if ! gh api "repos/$repository/git/ref/heads/$branch" >/dev/null 2>&1; then
  tree_sha=$(
    jq -n --arg path "$name.json" --rawfile content "$source" \
      '{tree: [{path: $path, mode: "100644", type: "blob", content: $content}]}' |
      gh api -X POST "repos/$repository/git/trees" --input - --jq '.sha'
  )
  commit_sha=$(
    jq -n --arg tree "$tree_sha" --arg name "$name" \
      '{message: ("chore: initialize " + $name + " badge"), tree: $tree, parents: []}' |
      gh api -X POST "repos/$repository/git/commits" --input - --jq '.sha'
  )
  if gh api -X POST "repos/$repository/git/refs" \
    -f ref="refs/heads/$branch" -f sha="$commit_sha" >/dev/null; then
    exit 0
  fi

  gh api "repos/$repository/git/ref/heads/$branch" >/dev/null
fi

content=$(base64 < "$source" | tr -d '\n')
for attempt in 1 2 3 4 5; do
  sha=$(gh api "repos/$repository/contents/$name.json?ref=$branch" --jq '.sha' 2>/dev/null || true)
  arguments=(
    -X PUT "repos/$repository/contents/$name.json"
    -f message="chore: update $name badge"
    -f branch="$branch"
    -f content="$content"
  )
  if [[ -n "$sha" ]]; then
    arguments+=(-f sha="$sha")
  fi

  if gh api "${arguments[@]}" >/dev/null; then
    exit 0
  fi

  sleep "$attempt"
done

echo "Could not publish $name badge after five attempts" >&2
exit 1
