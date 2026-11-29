#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
BOARD="lilygo_t_embed_si4732"
BUILD_DIR="build_t_embed_si4732_firmware"
IDF_TARGET="esp32s3"
EXPORT_SCRIPT="${ESP_IDF_EXPORT_SCRIPT:-${HOME}/esp/esp-idf/export.sh}"
EXPECTED_IDF_VERSION="5.4.1"

if [[ -n "${ESP_IDF_EXPORT_SCRIPT:-}" ]]; then
    if [[ ! -r "$EXPORT_SCRIPT" ]]; then
        printf 'ESP-IDF export script not found: %s\n' "$EXPORT_SCRIPT" >&2
        exit 1
    fi
    # shellcheck source=/dev/null
    source "$EXPORT_SCRIPT"
elif ! command -v idf.py >/dev/null 2>&1 && [[ -r "$EXPORT_SCRIPT" ]]; then
    # shellcheck source=/dev/null
    source "$EXPORT_SCRIPT"
fi
if ! command -v idf.py >/dev/null 2>&1; then
    printf '%s\n' 'ESP-IDF is required. Set ESP_IDF_EXPORT_SCRIPT to your export.sh.' >&2
    exit 1
fi
idf_version="$(idf.py --version)"
if [[ "$idf_version" != *"v$EXPECTED_IDF_VERSION"* ]]; then
    printf 'ESP-IDF %s is required; found %s.\n' "$EXPECTED_IDF_VERSION" "$idf_version" >&2
    printf 'Set ESP_IDF_EXPORT_SCRIPT to the matching ESP-IDF export.sh.\n' >&2
    exit 1
fi

cd "$SCRIPT_DIR"
SDKCONFIG_OPTS=(-D "SDKCONFIG=$BUILD_DIR/sdkconfig")
SDKCONFIG_DEFAULTS_OPTS=(-D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.$BOARD")

idf.py -B "$BUILD_DIR" -D "FLIPPER_BOARD=$BOARD" "${SDKCONFIG_OPTS[@]}" \
    "${SDKCONFIG_DEFAULTS_OPTS[@]}" set-target "$IDF_TARGET"
idf.py -B "$BUILD_DIR" -D "FLIPPER_BOARD=$BOARD" "${SDKCONFIG_OPTS[@]}" \
    "${SDKCONFIG_DEFAULTS_OPTS[@]}" reconfigure build

printf 'Build complete: %s/%s\n' "$SCRIPT_DIR" "$BUILD_DIR"