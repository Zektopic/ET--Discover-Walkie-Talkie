#include "dsp.h"
#include "fir_table.h"

static int16_t clip16(int32_t v)
{
    return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
}

/* ---- microphone ---- */

#define AGC_TARGET 16000               /* wanted peak level, half of full scale */
#define AGC_MAX    (8 * 256)           /* most it will amplify; the MAX9814 levels as well */
#define AGC_MIN    64                  /* may also turn down to a quarter */
#define AGC_GATE   600                 /* below this the gain falls again, so silence stays quiet */

void mic_reset(mic_t *m)
{
    for (int i = 0; i < 63 + SLOT_RAW; i++) m->hist[i] = 0;
    m->dc_x = m->dc_y = m->env = 0;
    m->gain = 2 * 256;
}

void mic_process(mic_t *m, const volatile uint16_t raw[SLOT_RAW], int16_t out[SLOT_SAMPLES])
{
    int32_t peak = 0;

    for (int i = 0; i < 63; i++) m->hist[i] = m->hist[SLOT_RAW + i];
    for (int i = 0; i < SLOT_RAW; i++) m->hist[63 + i] = (int16_t)(raw[i] - 2048);

    for (int i = 0; i < SLOT_SAMPLES; i++) {
        const int16_t *x = &m->hist[OVERSAMPLE * i + OVERSAMPLE - 1];
        int32_t acc = 0;
        for (int k = 0; k < 32; k++) acc += fir_table[k] * (x[k] + x[63 - k]);
        int32_t v = acc >> 13;                             /* 12-bit input to 16-bit scale */

        /* High-pass near 150 Hz: removes the bias voltage and handling rumble. */
        m->dc_y = v * 256 - m->dc_x * 256 + m->dc_y - (m->dc_y >> 4);
        m->dc_x = v;
        v = m->dc_y >> 8;
        out[i] = clip16(v);
        if (v < 0) v = -v;
        if (v > peak) peak = v;
    }

    /* Level control: turns down at once when speech gets loud, turns up slowly. */
    if (peak > m->env) m->env = peak;
    else m->env -= (m->env - peak) >> 6;
    int32_t want = m->env ? AGC_TARGET * 256 / m->env : AGC_MAX;
    if (want > AGC_MAX) want = AGC_MAX;
    if (m->env < AGC_GATE) {
        want = want * m->env / AGC_GATE;
        if (want < 2 * 256) want = 2 * 256;
    }
    if (want < AGC_MIN) want = AGC_MIN;
    int32_t from = m->gain, to = from;
    if (want < from) to = want;
    else to += ((want - from) >> 6) + (want > from);
    m->gain = to;
    /* Glide over the slot so gain changes do not click. The clip catches what overshoots. */
    for (int i = 0; i < SLOT_SAMPLES; i++) {
        int32_t g = from + (to - from) * (i + 1) / SLOT_SAMPLES;
        out[i] = clip16((out[i] * g) >> 8);
    }
}

/* ---- speaker ---- */

void speaker_reset(speaker_t *s)
{
    for (int i = 0; i < 15 + SLOT_SAMPLES; i++) s->hist[i] = 0;
    s->err = 0;
}

void speaker_process(speaker_t *s, const int16_t in[SLOT_SAMPLES],
                     volatile uint16_t out[SLOT_RAW], uint32_t top)
{
    for (int i = 0; i < 15; i++) s->hist[i] = s->hist[SLOT_SAMPLES + i];
    for (int i = 0; i < SLOT_SAMPLES; i++) s->hist[15 + i] = in[i];

    for (int i = 0; i < SLOT_SAMPLES; i++) {
        const int16_t *x = &s->hist[i];                    /* 16 newest samples, oldest first */
        for (int p = 0; p < OVERSAMPLE; p++) {
            int32_t acc = 0;
            for (int k = 0; k < 16; k++) acc += fir_table[p + 4 * k] * x[15 - k];
            uint32_t v = (uint32_t)(clip16(acc >> 15) + 32768);
            /* The PWM has only about 10 bits. Carrying the rounding error over pushes the
             * noise above the speech band, where the output filter removes it. */
            uint32_t w = v * top + s->err;
            s->err = w & 0xFFFF;
            *out++ = (uint16_t)(w >> 16);
        }
    }
}

/* 3 dB per step, 4096 = 1x. */
static const uint16_t volume_table[10] = { 0, 256, 362, 512, 724, 1024, 1448, 2048, 2896, 4096 };

void apply_volume(int16_t *pcm, int n, int volume)
{
    int32_t g = volume_table[volume];
    for (int i = 0; i < n; i++) pcm[i] = (int16_t)((pcm[i] * g) >> 12);
}

/* ---- tones ---- */

void tone_start(tone_t *t, uint32_t hz, uint32_t ms, int16_t level)
{
    t->phase = 0;
    t->step = hz * (4294967295u / 16000);
    t->left = (int32_t)(ms * 16);
    t->level = level;
}

int tone_mix(tone_t *t, int16_t *pcm, int n)
{
    for (int i = 0; i < n && t->left > 0; i++, t->left--) {
        /* Parabola pair, close to a sine. x runs -32768..32767 over one period. */
        int32_t x = (int32_t)t->phase >> 16;
        int32_t y = (x * (32768 - (x < 0 ? -x : x))) >> 13;
        int32_t a = t->level;
        if (t->left < 64) a = a * t->left / 64;            /* soft end */
        pcm[i] = clip16(pcm[i] + ((y * a) >> 15));
        t->phase += t->step;
    }
    return t->left > 0;
}
