#include "settings.h"
#include "config.h"
#include "hal.h"

/* Each save adds a record of two 16-bit words behind the last one: 0x5A, volume, channel, and the
 * same word inverted. The memory is only erased when all 1024 records are used, so it does not
 * wear out. Erased flash reads 0xFFFF on the STM32 and 0xE339 on the CH32V203. */

static int blank(uint16_t w) { return w == 0xFFFF || w == 0xE339; }

static uint32_t first_free(void)
{
    const volatile uint16_t *nv = hal_nv();
    uint32_t i = NV_WORDS;
    while (i > 0 && blank(nv[i - 1]) && blank(nv[i - 2])) i -= 2;
    return i;
}

settings_t settings_load(void)
{
    const volatile uint16_t *nv = hal_nv();
    settings_t s = { DEFAULT_VOLUME, 0 };
    for (uint32_t i = first_free(); i > 0; i -= 2) {
        uint16_t w = nv[i - 2];
        if ((w >> 8) != 0x5A || nv[i - 1] != (uint16_t)~w) continue;   /* half-written, look further back */
        if ((w >> 4 & 15) >= NUM_VOLUMES || (w & 15) >= NUM_CHANNELS) continue;
        s.volume = w >> 4 & 15;
        s.channel = w & 15;
        break;
    }
    return s;
}

void settings_save(settings_t s)
{
    settings_t old = settings_load();
    uint32_t i = first_free();
    uint16_t w = (uint16_t)(0x5A00 | s.volume << 4 | s.channel);
    if (i > 0 && old.volume == s.volume && old.channel == s.channel) return;
    if (i >= NV_WORDS) { hal_nv_erase(); i = 0; }
    hal_nv_write(i, w);
    hal_nv_write(i + 1, (uint16_t)~w);
}
