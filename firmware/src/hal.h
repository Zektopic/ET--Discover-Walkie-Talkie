/* The only code that touches the chip. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "board.h"
#include "dsp.h"

extern uint32_t hal_pwm_top;           /* highest PWM value */

void hal_init(void);
extern volatile uint32_t hal_ms;       /* milliseconds since start */
void hal_sleep(void);                  /* until the next interrupt, at most 1 ms */
void hal_delay_us(uint32_t us);        /* at least this long */
void hal_watchdog(void);
void hal_clock(bool fast);             /* 72 MHz for audio, 8 MHz while waiting */
bool hal_crystal_ok(void);

void pin_write(uint8_t pin, bool level);
bool pin_read(uint8_t pin);

uint8_t hal_spi(uint8_t out);

/* Audio runs in slots of 1.6875 ms. While on, hal_slots counts them and the two buffers below are
 * the halves the hardware is not using right now. */
void hal_audio_start(void);
void hal_audio_stop(void);
extern volatile uint32_t hal_slots;
const volatile uint16_t *hal_mic_half(void);
volatile uint16_t *hal_pwm_half(void);

uint32_t hal_battery_mv(void);         /* only while audio is stopped */
uint32_t hal_unique(void);

/* Last 4 KB of flash, kept for settings. */
#define NV_WORDS 2048                  /* 16-bit words */
const volatile uint16_t *hal_nv(void);
void hal_nv_erase(void);
void hal_nv_write(uint32_t index, uint16_t value);

void log_str(const char *s);
void log_num(int32_t v);
void hal_log_poll(void);
