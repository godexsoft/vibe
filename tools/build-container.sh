#!/bin/sh
set -eu

repo_dir=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
mkdir -p "$repo_dir/output"

docker run --rm --entrypoint /bin/sh \
    -v "$repo_dir:/src" -w /src nixos/nix:latest -c \
    'nix --extra-experimental-features "nix-command flakes" build path:.#image --out-link /tmp/vibe-image && cp -L /tmp/vibe-image /src/output/vibe-image.tar.gz'
docker load -i "$repo_dir/output/vibe-image.tar.gz"
