/* Choices you may want to change. Both radios must agree on the ones marked (both). */
#pragma once

/* Air data rate (both). 250 kbit/s reaches furthest. The older nRF24L01 without the "+" cannot do it:
 * set this to 1 for those, on both radios. */
#ifndef RF_RATE_1M
#define RF_RATE_1M 0
#endif

/* Transmit power, 0 to 3: the radio chip gives -18, -12, -6 or 0 dBm, and the amplifier on the
 * PA+LNA module adds 20 to 25 dB. 3 is about 100 mW or more, which is over the limit for this band
 * in many countries. Raise it only where that is allowed. */
#ifndef RF_POWER
#define RF_POWER 1
#endif

/* Radio frequencies for channels 1-8, in MHz above 2400 (both). Most sit above Wi-Fi channel 11
 * or in the gaps between Wi-Fi channels 1, 6 and 11. */
#define CHANNEL_FREQS { 76, 80, 78, 74, 50, 25, 2, 81 }
#define NUM_CHANNELS 8

#define DEFAULT_VOLUME 6               /* 0 (off) to 9 */
#define NUM_VOLUMES 10

#define BUSY_LOCKOUT 1                 /* 1: talk button waits while somebody else is talking */
#define ROGER_BEEP 1                   /* 1: short beep when the other side lets go */
#define TX_LIMIT_MS 60000              /* stop a stuck talk button after a minute */

#define SAVE_DELAY_MS 3000             /* store volume and channel after this long without changes */
#define SNIFF_AFTER_MS 20000           /* idle time before the receiver starts napping */
#define SNIFF_PERIOD_MS 40             /* while napping: listen SNIFF_LISTEN_MS out of every period */
#define SNIFF_LISTEN_MS 5

/* One lithium cell, millivolts. */
#define BAT_LOW_MV 3500                /* warning blink */
#define BAT_EMPTY_MV 3300              /* no more transmitting */
#define BAT_CHECK_MS 10000
