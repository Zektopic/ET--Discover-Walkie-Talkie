/* Everything that depends on the circuit board lives in this one file.
 *
 * Follows the pin map of board V2.0. The same pins serve the bare chip and a Blue Pill style module. */
#pragma once

#define PIN(port, n) ((((port) - 'A') << 4) | (n))

/* ---- radio (nRF24L01+ module or bare chip) ---- */
#define PIN_NRF_SCK   PIN('A', 5)      /* SPI1 */
#define PIN_NRF_MISO  PIN('A', 6)
#define PIN_NRF_MOSI  PIN('A', 7)
#define PIN_NRF_CSN   PIN('A', 4)
#define PIN_NRF_CE    PIN('B', 0)
#define PIN_NRF_IRQ   PIN('B', 1)

/* ---- microphone (MAX9814) ---- */
#define PIN_MIC       PIN('A', 1)
#define ADC_CH_MIC    1
#define PIN_MIC_EN    PIN('B', 5)      /* microphone supply */
#define MIC_EN_ON     1
#define MIC_READY_MS  60               /* from supply on until the amplifier has settled */

/* ---- speaker (PWM, filter, PAM8302A) ---- */
#define PIN_PWM       PIN('A', 8)      /* TIM1 channel 1 */
#define PWM_CHANNEL   1                /* TIM1: 1 PA8, 2 PA9, 3 PA10, 4 PA11 */
#define PIN_AMP_EN    PIN('B', 9)
#define AMP_EN_ON     1                /* level that switches the amplifier on */

/* ---- battery ---- */
#define PIN_BAT       PIN('A', 2)
#define ADC_CH_BAT    2
#define BAT_DIV_NUM   2                /* battery volts = pin volts * NUM / DEN */
#define BAT_DIV_DEN   1

/* ---- buttons (to ground, pull-ups inside the chip) ---- */
#define PIN_PTT       PIN('B', 12)
#define PIN_UP        PIN('B', 11)
#define PIN_DOWN      PIN('B', 10)
#define PIN_CH        PIN('A', 3)

/* ---- lights ---- */
#define PIN_LED_TX    PIN('B', 14)
#define PIN_LED_RX    PIN('B', 15)
#define LED_ON        1

/* ---- debug serial port, 115200 baud ---- */
#define PIN_UART_TX   PIN('A', 9)
