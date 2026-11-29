#!/usr/bin/env bash
set -euo pipefail

root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
project="$root/boards/lilygo_t_embed_si4732"
target=lilygo_t_embed_si4732

if ! command -v pio >/dev/null 2>&1; then
    printf '%s\n' 'PlatformIO CLI (pio) is required.' >&2
    exit 1
fi

pio run --project-dir "$project" --environment "$target"
image="$project/.pio/build/$target/firmware.bin"
test -s "$image"
printf 'M5Launcher application image: %s\n' "$image"
