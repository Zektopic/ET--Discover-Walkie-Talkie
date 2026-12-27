/* ET-Discover walkie-talkie. Hold the talk button to speak, let go to listen. */
#include "config.h"
#include "hal.h"
#include "link.h"
#include "nrf24.h"
#include "settings.h"

typedef enum { ST_STANDBY, ST_RECEIVE, ST_TALK, ST_TEST, ST_NO_RADIO } state_t;

static state_t state;
static settings_t set;
static link_tx_t tx;
static link_rx_t rx;
static mic_t mic;
static speaker_t speaker;
static uint32_t now;                   /* ms */

/* ---- sound output and beeps ---- */

typedef struct { uint16_t hz, ms; } note_t;
static note_t notes[2 * NUM_CHANNELS + 2];
static uint8_t notes_left, note_next;
static tone_t tone;

static bool audio_on;
static uint16_t audio_age;             /* slots since the sound hardware started */
static uint8_t hang;                   /* slots until it may stop again */

static void amp(bool on)
{
    pin_write(PIN_AMP_EN, on ? AMP_EN_ON : !AMP_EN_ON);
}

static void audio_begin(void)
{
    hang = 60;
    if (audio_on) return;
    hal_clock(true);
    speaker_reset(&speaker);
    hal_audio_start();
    audio_on = true;
    audio_age = 0;
}

static void beep_clear(void) { notes_left = 0; note_next = 0; tone.left = 0; }

static void beep(uint16_t hz, uint16_t ms)
{
    if (notes_left == 0) note_next = 0;
    if (note_next + notes_left < (int)(sizeof notes / sizeof notes[0]))
        notes[note_next + notes_left++] = (note_t){ hz, ms };
    audio_begin();
}

static bool beep_mix(int16_t *pcm)
{
    if (tone.left <= 0) {
        if (notes_left == 0) return false;
        note_t n = notes[note_next++];
        notes_left--;
        tone_start(&tone, n.hz, n.ms, n.hz ? 9000 : 0);
    }
    tone_mix(&tone, pcm, SLOT_SAMPLES);
    return true;
}

/* ---- microphone supply ---- */

static bool mic_on;
static uint32_t mic_time;

static void mic_power(bool on)
{
    if (on == mic_on) return;
    mic_on = on;
    mic_time = now;
    pin_write(PIN_MIC_EN, on ? MIC_EN_ON : !MIC_EN_ON);
}

static bool mic_ready(void) { return mic_on && now - mic_time >= MIC_READY_MS; }

/* ---- battery ---- */

static uint32_t battery_mv, battery_time;
static bool battery_low, battery_empty;

static void battery_check(void)
{
    static uint8_t low, empty;
    uint32_t mv = hal_battery_mv();
    battery_time = now;
    battery_mv = mv;
    if (mv < 1000) { low = empty = 0; }          /* no battery sensing fitted, or a bench supply */
    else {
        /* Two readings in a row, so a short dip does not count. */
        low = mv < BAT_LOW_MV ? (uint8_t)(low + (low < 2)) : 0;
        empty = mv < BAT_EMPTY_MV ? (uint8_t)(empty + (empty < 2)) : 0;
    }
    battery_low = low >= 2;
    battery_empty = empty >= 2;
}

/* ---- buttons ---- */

typedef struct { uint8_t pin, count; bool down, edge; uint16_t held; } button_t;
static button_t b_ptt = { .pin = PIN_PTT }, b_up = { .pin = PIN_UP },
                b_down = { .pin = PIN_DOWN }, b_ch = { .pin = PIN_CH };

static void button_poll(button_t *b)
{
    bool raw = !pin_read(b->pin);
    b->edge = false;
    if (raw == b->down) b->count = 0;
    else if (++b->count >= 15) {                 /* 15 ms steady */
        b->down = raw;
        b->count = 0;
        b->edge = raw;
        b->held = 0;
    }
    if (b->down && b->held < 60000) b->held++;
    /* Holding the button repeats it. */
    if (b->down && b->held >= 600 && b->held % 250 == 0) b->edge = true;
}

/* ---- changing what the radio does ---- */

static uint32_t active_time;           /* last time something happened */
static bool napping;                   /* the receiver is resting between two short listens */
static uint32_t talk_time;
static bool talk_blocked;              /* until the button is let go */
static uint32_t talk_slot;
static uint8_t ending;                 /* closing steps after the button is let go */
static int16_t frame[FRAME_SAMPLES];

static void go_standby(void)
{
    state = ST_STANDBY;
    active_time = now;
    link_rx_reset(&rx);
    nrf_listen();
    napping = false;
    mic_power(true);                             /* an answer is likely: have it warm */
}

static void go_talk(void)
{
    beep_clear();
    amp(false);
    audio_begin();
    mic_power(true);
    mic_reset(&mic);
    link_tx_start(&tx, (uint8_t)hal_unique());
    nrf_talk();
    talk_slot = 0;
    ending = 0;
    talk_time = now;
    state = ST_TALK;
    log_str("talk\r\n");
}

static void check_radio_packets(void)
{
    uint8_t p[PACKET_LEN];
    for (int i = 0; i < 4 && nrf_receive(p); i++) {
        if (!link_rx_packet(&rx, p) || state != ST_STANDBY || rx.state == RX_IDLE) continue;
        if (napping) nrf_listen();
        napping = false;
        state = ST_RECEIVE;
        beep_clear();
        audio_begin();
    }
}

/* ---- every 1.6875 ms while sound is on ---- */

static void talk_step(void)
{
    uint32_t n = talk_slot++;
    uint8_t end[PACKET_LEN];

    if (ending == 0 || (n & 1)) {                /* always finish the frame that was begun */
        int16_t *half = &frame[(n & 1) * SLOT_SAMPLES];
        mic_process(&mic, hal_mic_half(), half);
        if (n < 6 || !mic_ready()) {             /* let the microphone settle: no click */
            for (int i = 0; i < SLOT_SAMPLES; i++) half[i] = 0;
            mic_reset(&mic);
        }
    }
    if (ending <= 1) {
        if (n & 1) link_tx_frame(&tx, frame);
        const uint8_t *p = link_tx_packet(&tx, !(n & 1));
        if (p) nrf_send(p);
        if (ending == 1 && (n & 1)) ending = 2;
        return;
    }
    if (ending <= 3) {                           /* repeats of the last two frames */
        const uint8_t *p = link_tx_packet(&tx, ending == 2);
        if (p) nrf_send(p);
    } else if (ending <= 7) {                    /* "end of message", four times */
        link_tx_end(&tx, end);
        nrf_send(end);
    } else if (ending >= 10) {                   /* the last packet has left the antenna */
        go_standby();
        hang = 10;                               /* the amplifier stays off */
        return;
    }
    ending++;
}

static void slot(void)
{
    int16_t pcm[SLOT_SAMPLES] = { 0 };
    bool sound = false;

    if (audio_age < 60000) audio_age++;

    if (state == ST_TALK) {
        hang = 60;
        talk_step();
    } else if (state == ST_TEST) {
        uint32_t n = talk_slot++;
        mic_process(&mic, hal_mic_half(), &frame[(n & 1) * SLOT_SAMPLES]);
        if (n & 1) {
            link_tx_frame(&tx, frame);
            link_rx_packet(&rx, link_tx_packet(&tx, false));
        }
        link_rx_slot(&rx, pcm);
        apply_volume(pcm, SLOT_SAMPLES, set.volume);
        sound = true;
    } else {
        check_radio_packets();
        if (state == ST_RECEIVE) {
            sound = true;
            active_time = now;
            if (link_rx_slot(&rx, pcm)) {
                log_str("heard ");   log_num((int32_t)rx.n_frames);
                log_str(" frames, "); log_num((int32_t)rx.n_lost);
                log_str(" lost\r\n");
                bool proper = rx.ended;
                go_standby();
                if (proper && ROGER_BEEP) { beep(0, 40); beep(1200, 60); beep(900, 60); }
            }
            apply_volume(pcm, SLOT_SAMPLES, set.volume);
        }
    }
    if (state != ST_TALK) {
        int16_t b[SLOT_SAMPLES] = { 0 };
        if (beep_mix(b)) {
            apply_volume(b, SLOT_SAMPLES, set.volume > 3 ? set.volume : 3);
            for (int i = 0; i < SLOT_SAMPLES; i++) {
                int32_t v = pcm[i] + b[i];
                pcm[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
            }
            sound = true;
        }
    }
    speaker_process(&speaker, pcm, hal_pwm_half(), hal_pwm_top);

    if (sound) hang = 60;
    else if (hang) hang--;
    if (state != ST_TALK) amp(audio_age > 5 && hang > 10);     /* off first, stop the PWM after */
    if (hang == 0) {
        hal_audio_stop();
        audio_on = false;
    }
}

/* ---- every millisecond ---- */

static uint32_t changed_time;
static bool changed;

static void handle_buttons(void)
{
    button_poll(&b_ptt);
    button_poll(&b_up);
    button_poll(&b_down);
    button_poll(&b_ch);

    if (state == ST_TALK) {
        bool too_long = now - talk_time > TX_LIMIT_MS;
        if (ending == 0 && (!b_ptt.down || too_long)) {
            ending = 1;
            talk_blocked = b_ptt.down;
        }
        return;
    }
    if (!b_ptt.down) talk_blocked = false;

    if (b_up.edge || b_down.edge) {
        if (b_up.edge && set.volume < NUM_VOLUMES - 1) set.volume++;
        if (b_down.edge && set.volume > 0) set.volume--;
        changed = true;
        changed_time = active_time = now;
        if (state == ST_STANDBY) { beep_clear(); beep(880, 50); }
    }
    if (state == ST_TEST || state == ST_NO_RADIO) return;

    if (b_ch.edge && b_ch.held < 600) {
        set.channel = (uint8_t)((set.channel + 1) % NUM_CHANNELS);
        changed = true;
        changed_time = now;
        nrf_channel(set.channel);
        go_standby();
        beep_clear();
        /* As many beeps as the channel number, so it works without looking. */
        for (int i = 0; i <= set.channel; i++) { beep(1500, 50); beep(0, 90); }
        log_str("channel "); log_num(set.channel + 1); log_str("\r\n");
    }
    if (b_ptt.down && !talk_blocked) {
        if (battery_empty) {
            talk_blocked = true;
            beep_clear();
            beep(400, 150); beep(0, 60); beep(300, 250);
        } else if (state == ST_STANDBY || !BUSY_LOCKOUT) {
            go_talk();
        } else if (b_ptt.edge && b_ptt.held < 600) {
            beep(500, 60);                       /* busy: starts by itself when they finish */
        }
    }
}

static void radio_start(void)
{
    if (nrf_init(set.channel)) {
        if (state != ST_TEST) go_standby();
        else nrf_rest();
        log_str("radio ok\r\n");
    } else if (state != ST_TEST) {
        if (state != ST_NO_RADIO) log_str("radio not found\r\n");
        state = ST_NO_RADIO;
    }
}

static void standby_step(void)
{
    static uint32_t health_time;
    uint32_t idle = now - active_time;

    if (!audio_on) {
        if (now - battery_time > BAT_CHECK_MS) battery_check();
        if (changed && now - changed_time > SAVE_DELAY_MS) {
            settings_save(set);
            changed = false;
        }
        hal_clock(false);
    }
    /* Nap: a talker sends a packet every 1.7 ms, so 5 ms of listening is enough to notice. */
    bool nap = idle > SNIFF_AFTER_MS && idle % SNIFF_PERIOD_MS >= SNIFF_LISTEN_MS;
    if (nap && !napping) nrf_rest();
    if (nap) mic_power(false);
    if (!nap && napping) nrf_listen();
    napping = nap;
    if (now - health_time > 2000) {
        health_time = now;
        if (!nrf_healthy(set.channel)) {
            log_str("radio lost its settings\r\n");
            radio_start();
            return;
        }
    }
    if (!audio_on) check_radio_packets();
}

static void lights(void)
{
    bool tx_led = false, rx_led = false;
    uint32_t t = now % 4000;

    switch (state) {
    case ST_TALK:     tx_led = mic_ready() && (!battery_low || (now & 256)); break;
    case ST_RECEIVE:  rx_led = true; break;
    case ST_TEST:     tx_led = rx_led = true; break;
    case ST_NO_RADIO: tx_led = (now & 128) != 0; rx_led = !tx_led; break;
    case ST_STANDBY:                             /* a short flash shows that it is switched on */
        if (battery_low) tx_led = t < 20 || (t >= 200 && t < 220);
        else rx_led = t < 10;
        break;
    }
    pin_write(PIN_LED_TX, tx_led ? LED_ON : !LED_ON);
    pin_write(PIN_LED_RX, rx_led ? LED_ON : !LED_ON);
}

static void millisecond(void)
{
    handle_buttons();
    if (state == ST_STANDBY) standby_step();
    if (state == ST_NO_RADIO && now % 1000 == 0) radio_start();
    lights();
}

int main(void)
{
    uint32_t seen_slots = 0, seen_ms = 0;

    hal_init();
    set = settings_load();
    log_str("\r\nwalkie-talkie, volume "); log_num(set.volume);
    log_str(", channel "); log_num(set.channel + 1);
    log_str(hal_crystal_ok() ? "\r\n" : ", no crystal\r\n");
    link_rx_reset(&rx);

    while (hal_ms < 120) {                       /* the radio needs 100 ms after power-up */
        now = hal_ms;
        hal_watchdog();
        hal_log_poll();
        hal_sleep();
    }
    battery_check();
    log_str("battery "); log_num((int32_t)battery_mv); log_str(" mV\r\n");

    if (!pin_read(PIN_CH)) {
        /* Channel button held at switch-on: hear your own microphone. Tests the sound parts of a
         * new board without a second unit. */
        log_str("microphone test\r\n");
        state = ST_TEST;
        mic_reset(&mic);
        link_tx_start(&tx, 0);
        mic_power(true);
        audio_begin();
    }
    radio_start();
    if (state == ST_STANDBY) { beep(900, 60); beep(1200, 60); }

    for (;;) {
        hal_watchdog();
        hal_log_poll();
        if (audio_on && hal_slots != seen_slots) {
            seen_slots = hal_slots;
            slot();
        }
        if (hal_ms != seen_ms) {
            now = seen_ms = hal_ms;
            millisecond();
        }
        if ((!audio_on || hal_slots == seen_slots) && hal_ms == seen_ms) hal_sleep();
    }
}
