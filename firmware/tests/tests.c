/* Checks for the parts of the firmware that do not touch the chip. Runs on a normal computer. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "codec.h"
#include "config.h"
#include "dsp.h"
#include "hal.h"
#include "link.h"
#include "settings.h"

static int checks, failures;
#define CHECK(c, ...) do { checks++; if (!(c)) { failures++; \
    printf("FAIL %s:%d: %s  ", __FILE__, __LINE__, #c); printf(__VA_ARGS__); puts(""); } } while (0)

/* ---- pretend flash ---- */
static uint16_t nv[NV_WORDS], nv_blank = 0xFFFF;
static int erases;
const volatile uint16_t *hal_nv(void) { return nv; }
void hal_nv_erase(void) { for (int i = 0; i < NV_WORDS; i++) nv[i] = nv_blank; erases++; }
void hal_nv_write(uint32_t i, uint16_t v)
{
    CHECK(i < NV_WORDS && nv[i] == nv_blank, "write to used flash at %u", i);
    nv[i] = v;
}

/* Signal-to-noise ratio in dB of x against a sine of known frequency (fits level and phase). */
static double sine_snr(const double *x, int n, double hz, double fs, double *level)
{
    double s = 0, c = 0, dc = 0, noise = 0;
    for (int i = 0; i < n; i++) dc += x[i] / n;
    for (int i = 0; i < n; i++) {
        s += (x[i] - dc) * sin(2 * M_PI * hz * i / fs) * 2 / n;
        c += (x[i] - dc) * cos(2 * M_PI * hz * i / fs) * 2 / n;
    }
    for (int i = 0; i < n; i++) {
        double e = x[i] - dc - s * sin(2 * M_PI * hz * i / fs) - c * cos(2 * M_PI * hz * i / fs);
        noise += e * e / n;
    }
    if (level) *level = sqrt(s * s + c * c);
    return 10 * log10((s * s + c * c) / 2 / noise);
}

static void test_codec(void)
{
    double x[8000];
    for (int hz = 200; hz <= 6000; hz += 290) {
        adpcm_t e = { 0, 0 }, d = { 0, 0 };
        for (int i = 0; i < 9000; i++) {
            int16_t v = (int16_t)(12000 * sin(2 * M_PI * hz * i / 16000));
            int16_t o = adpcm_decode(&d, adpcm_encode(&e, v));
            if (i >= 1000) x[i - 1000] = o;
        }
        double snr = sine_snr(x, 8000, hz, 16000, 0);
        CHECK(snr > (hz < 3500 ? 18 : 12), "%d Hz: %.1f dB", hz, snr);
        CHECK(e.pred == d.pred && e.index == d.index, "encoder and decoder drifted apart");
    }
    adpcm_t s = { 0, 0 };                        /* full-scale square and noise must not overflow */
    for (int i = 0; i < 20000; i++) adpcm_encode(&s, (i / 9) & 1 ? 32767 : -32768);
    for (int i = 0; i < 20000; i++) adpcm_encode(&s, (int16_t)rand());
    CHECK(s.index <= 88, "index %d", s.index);
}

static void test_mic(void)
{
    static mic_t m;
    static double x[16200];
    uint16_t raw[SLOT_RAW];
    int16_t out[SLOT_SAMPLES];

    /* Weak, normal and shouting speech must come out at a similar level. Volts at the pin, peak. */
    double peaks[] = { 0.09, 0.3, 0.64, 1.0 };
    for (int p = 0; p < 4; p++) {
        mic_reset(&m);
        int t = 0, n = 0;
        for (int s = 0; s < 1800; s++) {
            for (int i = 0; i < SLOT_RAW; i++, t++)
                raw[i] = (uint16_t)lrint((1.23 + peaks[p] * sin(2 * M_PI * 1000 * t / 64000.0)) / 3.3 * 4095);
            mic_process(&m, raw, out);
            for (int i = 0; i < SLOT_SAMPLES && s >= 1200; i++) x[n++] = out[i];
        }
        double level, snr = sine_snr(x, n, 1000, 16000, &level);
        CHECK(level > 9000 && level < 20000, "%.2f V gives level %.0f", peaks[p], level);
        CHECK(snr > 28, "%.2f V: %.1f dB", peaks[p], snr);
    }
    /* Silence must stay quiet instead of being pumped up to a roar. */
    mic_reset(&m);
    int loud = 0;
    for (int s = 0; s < 3000; s++) {
        for (int i = 0; i < SLOT_RAW; i++) raw[i] = (uint16_t)(2100 + rand() % 7 - 3);
        mic_process(&m, raw, out);
        for (int i = 0; i < SLOT_SAMPLES && s > 300; i++) if (abs(out[i]) > loud) loud = abs(out[i]);
    }
    CHECK(loud < 400, "silence comes out at %d", loud);
    /* A tone above the speech band would fold back if the filter were missing. */
    mic_reset(&m);
    double sum = 0;
    for (int s = 0, t = 0; s < 600; s++) {
        for (int i = 0; i < SLOT_RAW; i++, t++) raw[i] = (uint16_t)(2048 + 600 * sin(2 * M_PI * 14000 * t / 64000.0));
        mic_process(&m, raw, out);
        for (int i = 0; i < SLOT_SAMPLES && s > 50; i++) sum += out[i] * (double)out[i] / (549.0 * SLOT_SAMPLES);
    }
    CHECK(sqrt(sum) < 60, "14 kHz leaks through at %.0f", sqrt(sum));
}

static void test_speaker(void)
{
    static speaker_t sp;
    static double x[64000];
    int16_t in[SLOT_SAMPLES];
    uint16_t out[SLOT_RAW];
    for (int top = 999; top <= 1124; top += 125) {
        speaker_reset(&sp);
        int t = 0, n = 0;
        for (int s = 0; s < 600; s++) {
            for (int i = 0; i < SLOT_SAMPLES; i++, t++) in[i] = (int16_t)(8000 * sin(2 * M_PI * 1000 * t / 16000.0));
            speaker_process(&sp, in, out, (uint32_t)top);
            for (int i = 0; i < SLOT_RAW; i++) {
                CHECK(out[i] <= top, "PWM value %d", out[i]);
                if (s >= 8) x[n++] = out[i];
            }
        }
        /* Rough output filter: two poles near 7 kHz, as on the board. */
        double a = 1 - exp(-2 * M_PI * 7000 / 64000), y1 = top / 2., y2 = top / 2.;
        for (int i = 0; i < n; i++) { y1 += a * (x[i] - y1); y2 += a * (y1 - y2); x[i] = y2; }
        double snr = sine_snr(x + 640, n - 640, 1000, 64000, 0);
        CHECK(snr > 50, "speaker %.1f dB", snr);
    }
    /* Loudest input must not wrap around. */
    for (int s = 0; s < 40; s++) {
        for (int i = 0; i < SLOT_SAMPLES; i++) in[i] = (s * SLOT_SAMPLES + i) / 20 & 1 ? 32767 : -32768;
        speaker_process(&sp, in, out, 1124);
        for (int i = 0; i < SLOT_RAW; i++) CHECK(out[i] <= 1124, "PWM value %d", out[i]);
    }
}

/* Sends a tone through the whole packet path with loss and clock difference. */
typedef struct { double snr, delay_ms; unsigned lost, frames; int ends; bool ended_ok; } link_result_t;

static link_result_t run_link(double loss, int burst, double drift_ppm, double seconds, unsigned seed)
{
    static link_tx_t tx;
    static link_rx_t rx;
    link_result_t r = { 0 };
    int total = (int)(seconds * 16000 / SLOT_SAMPLES);
    int16_t *in = calloc((size_t)(total + 64) * SLOT_SAMPLES, 2);
    int16_t *out = calloc((size_t)(total * 2 + 200) * SLOT_SAMPLES, 2);
    int16_t frame[FRAME_SAMPLES];
    int n_out = 0, start = -1, burst_left = 0;
    double rx_time = 0.37;                       /* receiver's slot clock, in talker slots */

    srand(seed);
    for (int i = 0; i < total * SLOT_SAMPLES; i++) in[i] = (int16_t)(9000 * sin(2 * M_PI * 700 * i / 16000.0));
    link_tx_start(&tx, 7);
    link_rx_reset(&rx);
    for (int n = 0; n < total + 80; n++) {
        uint8_t p[PACKET_LEN];
        const uint8_t *q = 0;
        if (n < total) {
            memcpy(&frame[(n & 1) * SLOT_SAMPLES], &in[n * SLOT_SAMPLES], SLOT_SAMPLES * 2);
            if (n & 1) link_tx_frame(&tx, frame);
            q = link_tx_packet(&tx, !(n & 1));
        } else if (n < total + 2) q = link_tx_packet(&tx, n == total);
        else if (n < total + 6) { link_tx_end(&tx, p); q = p; }
        if (burst_left > 0) burst_left--;
        else if (rand() < loss * RAND_MAX) burst_left = burst;
        if (q && burst_left == 0) link_rx_packet(&rx, q);
        while (rx_time < n + 1) {
            int16_t o[SLOT_SAMPLES];
            rx_time += 1 / (1 + drift_ppm * 1e-6);
            bool was_playing = rx.state == RX_PLAY;
            unsigned f = rx.n_frames, l = rx.n_lost;
            if (link_rx_slot(&rx, o)) { r.ends++; r.ended_ok = rx.ended; r.frames = f; r.lost = l; }
            if (rx.state == RX_PLAY && !was_playing && start < 0) {
                start = n_out;
                r.delay_ms = n * 1.6875 + 1.6875;
            }
            memcpy(&out[n_out], o, sizeof o);
            n_out += SLOT_SAMPLES;
        }
    }
    /* Quality in 20 ms pieces, so that slow clock corrections do not count as noise. */
    double sum = 0;
    int pieces = 0;
    for (int i = start + 400; i + 320 < start + (int)(total * SLOT_SAMPLES * (1 + drift_ppm * 1e-6)) - 400; i += 320) {
        double x[320];
        for (int k = 0; k < 320; k++) x[k] = out[i + k];
        double snr = sine_snr(x, 320, 700, 16000, 0);
        sum += snr < 0 ? 0 : snr;
        pieces++;
    }
    r.snr = pieces ? sum / pieces : 0;
    free(in);
    free(out);
    return r;
}

static void test_link(void)
{
    link_result_t r = run_link(0, 0, 0, 5, 1);
    printf("  clean link:            %.1f dB, starts after %.1f ms\n", r.snr, r.delay_ms);
    CHECK(r.snr > 22 && r.lost == 0 && r.ends == 1 && r.ended_ok, "%.1f dB lost %u ends %d", r.snr, r.lost, r.ends);
    CHECK(r.delay_ms < 15, "%.1f ms", r.delay_ms);

    double loss[] = { 0.05, 0.10, 0.20 };
    for (int i = 0; i < 3; i++) {
        unsigned lost = 0, frames = 0;
        double snr = 0;
        for (unsigned s = 0; s < 10; s++) {
            r = run_link(loss[i], 1, 0, 5, s + 10);
            CHECK(r.ends == 1, "%d endings", r.ends);
            lost += r.lost; frames += r.frames; snr += r.snr / 10;
        }
        printf("  %2.0f%% of packets lost:   %.1f%% of speech missing, %.1f dB\n", loss[i] * 100, 100. * lost / frames, snr);
        CHECK(lost < frames * loss[i] * loss[i] * 1.6, "%u of %u", lost, frames);
    }
    r = run_link(0.02, 3, 0, 20, 3);
    printf("  bursts of 3 packets:   %.1f%% of speech missing\n", 100. * r.lost / r.frames);
    CHECK(r.lost < r.frames * 0.03, "%u of %u", r.lost, r.frames);

    /* 100 ppm is worse than two crystals can do. 10000 ppm is one unit without its crystal. */
    double drift[] = { -100, 100, -10000, 10000, -20000, 20000 };
    for (int i = 0; i < 6; i++) {
        r = run_link(0, 0, drift[i], 60, 5);
        printf("  clock %+6.0f ppm, 60 s: %u of %u frames missing, %.1f dB\n", drift[i], r.lost, r.frames, r.snr);
        CHECK(r.lost == 0 && r.ends == 1 && r.ended_ok, "drift %.0f: lost %u ends %d", drift[i], r.lost, r.ends);
    }
    for (unsigned s = 0; s < 200; s++) {
        r = run_link(0.1 + s % 9 * 0.1, 1 + (int)(s % 40), (int)(s % 21) * 1000 - 10000, 1.5, s);
        CHECK(r.ends <= 8, "seed %u: %d endings", s, r.ends);
    }
}

static void test_link_rules(void)
{
    static link_tx_t a, b;
    static link_rx_t rx;
    int16_t pcm[FRAME_SAMPLES] = { 0 }, out[SLOT_SAMPLES];
    link_tx_start(&a, 1);
    link_tx_start(&b, 2);
    link_rx_reset(&rx);
    link_tx_frame(&a, pcm);
    link_tx_frame(&b, pcm);
    CHECK(link_rx_packet(&rx, link_tx_packet(&a, false)), "first talker accepted");
    CHECK(!link_rx_packet(&rx, link_tx_packet(&b, false)), "second talker ignored");
    int n = 0;
    while (rx.state != RX_IDLE && n < 1000) { link_rx_slot(&rx, out); n++; }
    CHECK(n < 80, "gone talker noticed after %d slots", n);
    CHECK(link_rx_packet(&rx, link_tx_packet(&b, false)), "then the second is heard");

    link_rx_reset(&rx);                          /* rubbish must never crash or play loudly */
    srand(4);
    for (int i = 0; i < 300000; i++) {
        uint8_t p[PACKET_LEN];
        for (int k = 0; k < PACKET_LEN; k++) p[k] = (uint8_t)rand();
        if (i % 3) p[1] = 9;
        if (i % 5) p[4] %= 89;
        link_rx_packet(&rx, p);
        if (i % 2) link_rx_slot(&rx, out);
        CHECK(rx.fill >= 0 && rx.fill <= 2 * FRAME_SAMPLES, "fill %d", rx.fill);
    }
}

static void test_volume_and_tone(void)
{
    int16_t x[SLOT_SAMPLES];
    int last = -1;
    for (int v = 0; v < NUM_VOLUMES; v++) {
        for (int i = 0; i < SLOT_SAMPLES; i++) x[i] = i & 1 ? 32767 : -32768;
        apply_volume(x, SLOT_SAMPLES, v);
        CHECK(x[1] > last, "volume %d is not louder", v);
        last = x[1];
    }
    CHECK(last == 32767, "full volume is %d", last);
    tone_t t;
    static double y[4320];
    tone_start(&t, 1000, 1000, 9000);
    for (int i = 0; i < 160; i++) {
        memset(x, 0, sizeof x);
        CHECK(tone_mix(&t, x, SLOT_SAMPLES), "tone stopped early");
        for (int k = 0; k < SLOT_SAMPLES; k++) y[i * SLOT_SAMPLES + k] = x[k];
    }
    double level, snr = sine_snr(y, 4320, 1000, 16000, &level);
    CHECK(snr > 20 && level > 8000 && level < 10500, "tone %.1f dB level %.0f", snr, level);
}

static void test_settings(void)
{
    for (int chip = 0; chip < 2; chip++) {
        nv_blank = chip ? 0xE339 : 0xFFFF;       /* what erased flash reads as on each chip */
        hal_nv_erase();
        erases = 0;
        settings_t s = settings_load();
        CHECK(s.volume == DEFAULT_VOLUME && s.channel == 0, "defaults");
        for (int i = 0; i < 2100; i++) {
            settings_t w = { (uint8_t)(i % NUM_VOLUMES), (uint8_t)(i % NUM_CHANNELS) };
            settings_save(w);
            settings_save(w);                    /* no change: must not use a record */
            s = settings_load();
            CHECK(s.volume == w.volume && s.channel == w.channel, "record %d", i);
        }
        CHECK(erases == 2, "%d erases", erases);
        hal_nv_erase();
        settings_save((settings_t){ 3, 4 });
        hal_nv_write(2, 0x5A71);                 /* power lost between the two words */
        s = settings_load();
        CHECK(s.volume == 3 && s.channel == 4, "half-written record used");
        settings_save((settings_t){ 5, 6 });
        s = settings_load();
        CHECK(s.volume == 5 && s.channel == 6, "save after half-written record");
    }
}

int main(void)
{
    test_codec();
    test_mic();
    test_speaker();
    test_link();
    test_link_rules();
    test_volume_and_tone();
    test_settings();
    printf("%d checks, %d failed\n", checks, failures);
    return failures != 0;
}
