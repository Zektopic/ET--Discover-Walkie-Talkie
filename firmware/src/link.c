#include "link.h"

/* ---- sending ---- */

void link_tx_start(link_tx_t *t, uint8_t id)
{
    t->enc.pred = 0;
    t->enc.index = 0;
    t->seq = 0;
    t->id = id;
    t->made = 0;
}

void link_tx_frame(link_tx_t *t, const int16_t pcm[FRAME_SAMPLES])
{
    uint8_t *p = t->packet[t->seq & 1];
    p[0] = t->seq;
    p[1] = t->id;
    p[2] = (uint8_t)t->enc.pred;
    p[3] = (uint8_t)((uint16_t)t->enc.pred >> 8);
    p[4] = t->enc.index;
    for (int i = 0; i < FRAME_SAMPLES / 2; i++) {
        uint8_t lo = adpcm_encode(&t->enc, pcm[2 * i]);
        uint8_t hi = adpcm_encode(&t->enc, pcm[2 * i + 1]);
        p[5 + i] = (uint8_t)(lo | hi << 4);
    }
    t->seq++;
    if (t->made < 2) t->made++;
}

const uint8_t *link_tx_packet(const link_tx_t *t, bool repeat)
{
    if (t->made < (repeat ? 2 : 1)) return 0;
    return t->packet[(t->seq - (repeat ? 2 : 1)) & 1];
}

void link_tx_end(const link_tx_t *t, uint8_t out[PACKET_LEN])
{
    for (int i = 0; i < PACKET_LEN; i++) out[i] = 0;
    out[0] = t->seq;
    out[1] = t->id;
    out[4] = INDEX_END;
}

/* ---- receiving ---- */

/* Playing starts two frames behind the talker: time enough for the repeat of each frame to arrive. */
#define START_FRAMES 2
#define TARGET_LEAD  (START_FRAMES * FRAME_SAMPLES)
#define QUIET_SLOTS  60                /* 100 ms without packets: the talker is gone */

void link_rx_reset(link_rx_t *r)
{
    r->state = RX_IDLE;
    r->have = 0;
    r->ended = false;
    r->fill = 0;
}

static void begin(link_rx_t *r, uint8_t seq, uint8_t id)
{
    r->state = RX_WAIT;
    r->id = id;
    r->next = r->newest = seq;
    r->have = 0;
    r->ended = false;
    r->age = r->quiet = r->late = 0;
    r->lead = TARGET_LEAD * 16;
    r->fill = 0;
    r->fade = 0;
    r->n_frames = r->n_lost = r->n_stretch = r->n_squeeze = 0;
    for (int i = 0; i < FRAME_SAMPLES; i++) r->last[i] = 0;
}

bool link_rx_packet(link_rx_t *r, const uint8_t p[PACKET_LEN])
{
    uint8_t seq = p[0];

    if (p[4] == INDEX_END) {
        if (r->state == RX_IDLE || p[1] != r->id) return false;
        /* Only believe an end that fits what is playing. */
        if ((uint8_t)(seq - r->next) > RX_RING) return false;
        r->ended = true;
        r->end = seq;
        r->quiet = 0;
        return true;
    }
    if (p[4] > 88) return false;
    if (r->state == RX_IDLE) begin(r, seq, p[1]);
    else if (p[1] != r->id) return false;         /* somebody else talks over: stay with the first */
    r->quiet = 0;

    int ahead = (int8_t)(seq - r->next);
    if (ahead < 0) {
        /* A repeat that came after its turn is normal. A long row means the talker started again. */
        if (++r->late < 20) return false;
        begin(r, seq, p[1]);
        ahead = 0;
    } else if (ahead >= RX_RING) {
        begin(r, seq, p[1]);                      /* lost touch for too long, start over */
        ahead = 0;
    }
    r->late = 0;
    for (int i = 0; i < PACKET_LEN; i++) r->ring[seq % RX_RING][i] = p[i];
    r->have |= (uint8_t)(1u << (seq % RX_RING));
    if ((int8_t)(seq - r->newest) > 0) { r->newest = seq; r->age = 0; }
    return true;
}

/* Adds the next frame to the waiting samples. */
static void take_frame(link_rx_t *r)
{
    int16_t *out = &r->pcm[r->fill];
    uint8_t bit = (uint8_t)(1u << (r->next % RX_RING));

    r->n_frames++;
    if (r->have & bit) {
        const uint8_t *p = r->ring[r->next % RX_RING];
        adpcm_t d = { (int16_t)(p[2] | p[3] << 8), p[4] };
        for (int i = 0; i < FRAME_SAMPLES; i++) {
            uint8_t code = (i & 1) ? p[5 + i / 2] >> 4 : p[5 + i / 2] & 15;
            int32_t v = adpcm_decode(&d, code);
            r->last[i] = (int16_t)v;
            if (r->fade < 256) {                  /* come back softly after a gap */
                r->fade += 8;
                if (r->fade > 256) r->fade = 256;
                v = (v * r->fade) >> 8;
            }
            out[i] = (int16_t)v;
        }
        r->have &= (uint8_t)~bit;
    } else {
        /* Both copies lost: repeat the last frame, mirrored in time so the seam fits, fading out. */
        r->n_lost++;
        for (int i = 0; i < FRAME_SAMPLES; i++) {
            if (r->fade > 0) r->fade--;
            out[i] = (int16_t)((r->last[FRAME_SAMPLES - 1 - i] * r->fade) >> 8);
        }
        for (int i = 0; i < FRAME_SAMPLES / 2; i++) {
            int16_t x = r->last[i];
            r->last[i] = r->last[FRAME_SAMPLES - 1 - i];
            r->last[FRAME_SAMPLES - 1 - i] = x;
        }
    }
    r->next++;
    r->fill += FRAME_SAMPLES;
}

bool link_rx_slot(link_rx_t *r, int16_t out[SLOT_SAMPLES])
{
    int want = SLOT_SAMPLES;
    bool done = false;

    for (int i = 0; i < SLOT_SAMPLES; i++) out[i] = 0;
    if (r->state == RX_IDLE) return false;
    if (r->quiet < 255) r->quiet++;

    if (r->state == RX_WAIT) {
        /* Counting slots as well keeps a message going whose first frames were partly lost. */
        if ((uint8_t)(r->newest - r->next) * 2 + r->age < 2 * START_FRAMES && !r->ended) {
            r->age++;
            return false;
        }
        r->state = RX_PLAY;
    } else if (!r->ended && r->quiet < 4) {
        /* The two radios' clocks never run at exactly the same speed. Follow the talker by playing
         * a slot from one sample more or less, which nobody can hear. */
        int lead = (int8_t)(r->newest - r->next) * FRAME_SAMPLES;
        lead += r->age * SLOT_SAMPLES + r->fill;
        r->lead += lead - r->lead / 16;
        if (r->lead > (TARGET_LEAD + 14) * 16) { want++; r->n_squeeze++; }
        if (r->lead < (TARGET_LEAD - 14) * 16) { want--; r->n_stretch++; }
    }
    if (r->age < 200) r->age++;

    while (r->fill < want) {
        if (r->ended && r->next == r->end) { done = true; break; }
        take_frame(r);
    }
    if (r->quiet > QUIET_SLOTS) done = true;

    int have = r->fill < want ? r->fill : want;
    if (have == want && want != SLOT_SAMPLES) {
        for (int i = 0; i < SLOT_SAMPLES; i++) {      /* stretch or squeeze by interpolation */
            int32_t pos = i * (want - 1) * 256 / (SLOT_SAMPLES - 1);
            int k = pos >> 8, f = pos & 255;
            int32_t a = r->pcm[k], b = k + 1 < want ? r->pcm[k + 1] : a;
            out[i] = (int16_t)(a + (((b - a) * f) >> 8));
        }
    } else {
        for (int i = 0; i < have && i < SLOT_SAMPLES; i++) out[i] = r->pcm[i];
    }
    for (int i = have; i < r->fill; i++) r->pcm[i - have] = r->pcm[i];
    r->fill -= have;
    if (done) r->state = RX_IDLE;
    return done;
}
