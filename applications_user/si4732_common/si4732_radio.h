#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    Si4732ModeFm,
    Si4732ModeAm,
    Si4732ModeLsb,
    Si4732ModeUsb,
} Si4732Mode;

typedef struct {
    uint8_t address;
    uint16_t frequency;
    Si4732Mode mode;
    bool active;
    bool reset_reserved;
    bool mute_reserved;
    bool patch_loaded;
    bool muted;
} Si4732Radio;

bool si4732_radio_start(Si4732Radio* radio, Si4732Mode initial_mode);
bool si4732_radio_set_mode(Si4732Radio* radio, Si4732Mode mode);
bool si4732_radio_tune_relative(Si4732Radio* radio, int direction);
uint16_t si4732_radio_get_step(const Si4732Radio* radio);
bool si4732_radio_toggle_mute(Si4732Radio* radio);
void si4732_radio_stop(Si4732Radio* radio);