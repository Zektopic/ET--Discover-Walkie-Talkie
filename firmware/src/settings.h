/* Volume and channel, remembered while switched off. */
#pragma once
#include <stdint.h>

typedef struct { uint8_t volume, channel; } settings_t;

settings_t settings_load(void);
void settings_save(settings_t s);
