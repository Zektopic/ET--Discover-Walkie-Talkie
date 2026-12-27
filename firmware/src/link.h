/* Voice over 32-byte radio packets.
 *
 * One frame is 54 samples (3.375 ms) and fills one packet:
 *   byte 0     frame number
 *   byte 1     talker id, picked from the chip's serial number
 *   byte 2-3   decoder start value, low byte first
 *   byte 4     decoder step index 0-88, or 127 for "end of message" (byte 0 = last frame + 1)
 *   byte 5-31  54 samples, 4 bits each, low half first
 *
 * Every packet decodes on its own, so a lost one never disturbs the next. Every frame is sent
 * twice, 5 ms apart, so a short burst of interference is repaired without anyone noticing. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "codec.h"
#include "dsp.h"

#define PACKET_LEN     32
#define FRAME_SAMPLES  (2 * SLOT_SAMPLES)
#define INDEX_END      127

typedef struct {
    adpcm_t enc;
    uint8_t seq, id;
    uint8_t packet[2][PACKET_LEN];     /* [seq & 1]: the newest frame and the one before */
    uint8_t made;                      /* frames made, stops counting at 2 */
} link_tx_t;

void link_tx_start(link_tx_t *t, uint8_t id);
void link_tx_frame(link_tx_t *t, const int16_t pcm[FRAME_SAMPLES]);
/* Packet for this slot: the newest frame, or the repeat of the one before. NULL if none yet. */
const uint8_t *link_tx_packet(const link_tx_t *t, bool repeat);
void link_tx_end(const link_tx_t *t, uint8_t out[PACKET_LEN]);

#define RX_RING 8                      /* frames, a power of two */

typedef enum { RX_IDLE, RX_WAIT, RX_PLAY } rx_state_t;

typedef struct {
    rx_state_t state;
    uint8_t ring[RX_RING][PACKET_LEN];
    uint8_t have;                      /* one bit per ring place */
    uint8_t id, next, newest, end;     /* next: frame to play, newest: highest frame seen */
    bool ended;                        /* end of message received */
    uint8_t age;                       /* slots since `newest` came in */
    uint8_t quiet;                     /* slots since any packet of this talker */
    uint8_t late;                      /* packets in a row that were too old */
    int32_t lead;                      /* averaged distance to the talker, samples * 16 */
    int16_t pcm[2 * FRAME_SAMPLES + 2];
    int fill;                          /* samples waiting in pcm */
    int16_t last[FRAME_SAMPLES];       /* last good frame, for filling gaps */
    int16_t fade;                      /* 256 = full, falls while frames are missing */
    /* counters for the debug port and the tests */
    uint32_t n_frames, n_lost, n_stretch, n_squeeze;
} link_rx_t;

void link_rx_reset(link_rx_t *r);
/* A packet from the radio. Returns false if it was ignored. */
bool link_rx_packet(link_rx_t *r, const uint8_t p[PACKET_LEN]);
/* Call once per slot, after the packets. Fills out[] (silence if there is nothing to play).
 * Returns true in the slot where a message has just finished. */
bool link_rx_slot(link_rx_t *r, int16_t out[SLOT_SAMPLES]);
