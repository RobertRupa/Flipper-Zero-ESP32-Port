/**
 * @file furi_hal_microphone.h
 * HAL for the on-board ES7210 microphone ADC.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Initialize the microphone codec. Called once during HAL startup. */
void furi_hal_microphone_init(void);

/** Stop microphone capture and power down the codec. */
void furi_hal_microphone_deinit(void);

/** Return whether the ES7210 codec was detected and configured. */
bool furi_hal_microphone_is_ready(void);

/** Start mono 16 kHz, signed 16-bit microphone capture. */
bool furi_hal_microphone_start(void);

/** Stop microphone capture. */
void furi_hal_microphone_stop(void);

/** Read exactly sample_count mono samples, waiting up to timeout_ms. */
bool furi_hal_microphone_read(int16_t* samples, size_t sample_count, uint32_t timeout_ms);

#ifdef __cplusplus
}
#endif