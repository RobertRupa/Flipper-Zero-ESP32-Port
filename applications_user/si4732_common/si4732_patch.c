#include <stdint.h>

#define PROGMEM
#include "ssb_patch_data.inc"

const uint8_t* si4732_ssb_patch_data(void) {
    return ssb_patch_content;
}

uint16_t si4732_ssb_patch_size(void) {
    return (uint16_t)sizeof(ssb_patch_content);
}