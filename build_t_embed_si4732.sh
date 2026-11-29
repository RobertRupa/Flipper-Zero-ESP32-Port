#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
BOARD="lilygo_t_embed_si4732"
BUILD_DIR="build_t_embed_si4732"
IDF_TARGET="esp32s3"
EXPORT_SCRIPT="${ESP_IDF_EXPORT_SCRIPT:-${HOME}/esp/esp-idf/export.sh}"

if ! command -v idf.py >/dev/null 2>&1 && [[ -r "$EXPORT_SCRIPT" ]]; then
    source "$EXPORT_SCRIPT"
fi
if ! command -v idf.py >/dev/null 2>&1; then
    printf '%s\n' 'ESP-IDF is required. Set ESP_IDF_EXPORT_SCRIPT to your export.sh.' >&2
    exit 1
fi

cd "$SCRIPT_DIR"
idf.py -B "$BUILD_DIR" -D "FLIPPER_BOARD=$BOARD" -D "IDF_TARGET=$IDF_TARGET" build
image="$SCRIPT_DIR/$BUILD_DIR/t_embed_si4732_diagnostics.bin"
test -s "$image"
printf 'M5Launcher application image: %s\n' "$image"
