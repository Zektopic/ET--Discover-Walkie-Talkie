/* Audio processing. Everything works in slots of 27 samples at 16 kHz (1.6875 ms). */
#pragma once
#include <stdint.h>

#define SLOT_SAMPLES 27
#define OVERSAMPLE   4
#define SLOT_RAW     (SLOT_SAMPLES * OVERSAMPLE)   /* 108 converter or PWM values per slot */

typedef struct {
    int16_t hist[63 + SLOT_RAW];
    int32_t dc_x, dc_y;                /* high-pass state */
    int32_t env;                       /* peak level of the microphone */
    int32_t gain;                      /* automatic gain, 256 = 1x */
} mic_t;

void mic_reset(mic_t *m);
/* 12-bit converter values at 64 kHz in, levelled 16 kHz speech out. */
void mic_process(mic_t *m, const volatile uint16_t raw[SLOT_RAW], int16_t out[SLOT_SAMPLES]);

typedef struct {
    int16_t hist[15 + SLOT_SAMPLES];
    uint32_t err;                      /* rounding error carried to the next PWM value */
} speaker_t;

void speaker_reset(speaker_t *s);
/* 16 kHz speech in, PWM compare values (0..top) at 64 kHz out. */
void speaker_process(speaker_t *s, const int16_t in[SLOT_SAMPLES],
                     volatile uint16_t out[SLOT_RAW], uint32_t top);

void apply_volume(int16_t *pcm, int n, int volume);    /* volume 0 (off) to 9 */

typedef struct { uint32_t phase, step; int32_t left; int16_t level; } tone_t;
void tone_start(tone_t *t, uint32_t hz, uint32_t ms, int16_t level);
int  tone_mix(tone_t *t, int16_t *pcm, int n);         /* returns 0 when the tone is over */
