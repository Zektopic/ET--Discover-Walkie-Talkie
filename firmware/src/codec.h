/* IMA ADPCM: 16-bit speech in 4 bits per sample. */
#pragma once
#include <stdint.h>

typedef struct { int16_t pred; uint8_t index; } adpcm_t;

uint8_t adpcm_encode(adpcm_t *s, int16_t sample);
int16_t adpcm_decode(adpcm_t *s, uint8_t code);
