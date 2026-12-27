# Walkie-talkie board V2.0: pin map
STATUS: **FINAL**, 2026-12-27 13:40 UTC. Schematic settled, electrical rule check clean. Written by the hardware thread. Changed from the draft: speaker PWM moved from PB8 to PA8 (TIM1), filters at 7.2 kHz, pull resistors on CSN and CE, battery divider 470 k.

## Chips and module options (one firmware pin map for all of them)
- Bare chip in LQFP-48: **CH32V203C8T6** (WCH RISC-V, first choice) or **STM32F103C8T6**. Same footprint, all 48 pins have the same function (checked pin by pin: WCH datasheet V2.7, KiCad's two symbols, and WeAct's own board that takes either chip).
- Or a module on top: any Blue Pill (STM32F103C8T6) or WeAct BluePill Plus (CH32V203C8T6 or STM32F103).
- Crystal 8 MHz on OSC_IN/OSC_OUT for every option. No 32 kHz crystal on our board. STM32: 72 MHz. CH32V203: up to 144 MHz.
- Supply 3.3 V from one LDO. When the battery is nearly empty the rail follows it down to about 3.1 V, so do not assume exactly 3.30 V as ADC reference (use VREFINT).

## Pins
| Pin | Net | Direction | Use |
|---|---|---|---|
| PA0 | VBUS_OK | in | High (about 2.5 V) while USB power is in. On a WeAct board its KEY button also pulls this high |
| PA1 | MIC_ADC | analog, ADC_IN1 | Microphone, MAX9814 output through 2.2 k + 10 nF (7.2 kHz). Centred on about 1.23 V (NOT half supply: remove the DC in code), up to 2 V peak to peak, about 1.6 V with the automatic gain |
| PA2 | VBAT_ADC | analog, ADC_IN2 | Battery voltage x 0.5 (470 k + 470 k, 100 nF at the pin). 2.10 V at a full cell |
| PA3 | BTN_CH | in, pull-up | Channel button, to ground when pressed |
| PA4 | NRF_CSN | out | Radio chip select, 10 k pull-up on board |
| PA5 | NRF_SCK | SPI1_SCK | |
| PA6 | NRF_MISO | SPI1_MISO | |
| PA7 | NRF_MOSI | SPI1_MOSI | |
| PB0 | NRF_CE | out | Radio CE, 100 k pull-down on board. On the bare-part radio it also switches the front end RFX2401C to receive |
| PB1 | NRF_IRQ | in, EXTI1 | Radio interrupt, active low |
| PB5 | MIC_EN | out | High = 2.8 V microphone supply on. About 60 ms until the amplifier is ready |
| PB6 | I2C_SCL | I2C1 | Header J7 for an optional OLED (4.7 k pull-ups on board) |
| PB7 | I2C_SDA | I2C1 | Header J7 |
| PB9 | AMP_EN | out | High = speaker amplifier on. 100 k pull-down on board (off in reset). A PAM8302 MODULE has its own 10 k pull-up to the battery rail, which wins, so drive this pin low early at start. Push-pull is fine, the pin takes 5 V |
| PB10 | BTN_VOL_DN | in, pull-up | Volume down, to ground when pressed |
| PB11 | BTN_VOL_UP | in, pull-up | Volume up, to ground when pressed |
| PB12 | BTN_PTT | in, pull-up | Talk button, to ground when pressed |
| PB14 | LED_TX | out | Red LED, high = on |
| PB15 | LED_RX | out | Green LED, high = on |
| PA8 | AUDIO_PWM | TIM1_CH1 | Speaker audio, 64 kHz PWM, idle at 50 %. Two RC poles at 7.2 kHz, then 100 nF into the amplifier |
| PA9 / PA10 | UART_TX / UART_RX | USART1 | Programming header J8, also the serial bootloader |
| PA11 / PA12 | USB_DM / USB_DP | USB | USB-C socket (bare-part charger only). 1.5 k pull-up on D+ fitted for the STM32 only; CH32V203 has its own |
| PA13 / PA14 | SWDIO / SWCLK | debug | Header J8. CH32V203 needs a WCH-LinkE |
| PB2, PC13 | not connected (PB2 has 100 k to ground beside the bare chip) | | PC13 LED on a Blue Pill, PB2 LED on a WeAct board: free for a heartbeat when a module is fitted |
| PA15, PB3, PB4, PB8, PB13, PC14, PC15 | not connected | | spare |

## Radio
nRF24L01+ with RFX2401C power amplifier, either as the ready-made "nRF24L01+PA+LNA" module or as the same chips on our board. Same SPI, same registers, no extra control pins. The amplifier adds about 20 to 25 dB: at the chip's 0 dBm setting the output is about +20 to +22 dBm, so start at a low power setting (-18 or -12 dBm) and keep the higher ones as a build option.

## Audio path
- Talk: electret capsule > MAX9814 (automatic gain, 40 dB set) > PA1.
- Listen: PA8 PWM > filter > PAM8302A class-D amplifier > 8 ohm speaker. Full-scale PWM (0 to 3.3 V) is about full output on a 3.7 V battery. Volume is digital, in firmware.
- The radio and the speaker amplifier run from different rails. The microphone has its own low-noise 2.8 V regulator so that the radio's packet bursts are not heard.

## Power
One lithium cell, USB-C charging, on/off slide switch in hardware (off means no power to the chip, so firmware needs no off state). Battery protection cuts off at about 2.4 V; the firmware should warn at about 3.5 V and stop transmitting at about 3.3 V.

## Answers to firmware-needs.md
- Buttons have no external pull-ups: switch on the internal ones. All four are active low.
- MIC_EN is worth using: about 3 mA saved while listening. Wait 60 ms or more after switching on; the automatic gain settles over about a second.
- Amplifier: PAM8302A, no mute pin, only AMP_EN. Mic preamp gain: 40 dB with automatic gain (R12), 50 dB if R13 is fitted instead.
- Button interrupts: the pins 1, 3, 10, 11, 12 are all different, so EXTI lines do not clash with NRF_IRQ (line 1).
- Module variants that fit: Blue Pill, WeAct BluePill Plus (CH32V203 or STM32F103); nRF24L01+PA+LNA (2x4 pins), also the small nRF24L01+ module; MAX9814 module (Adafruit 1713 pin order); PAM8302 module (Adafruit 2130 pin order); TP4056 USB-C module with protection.
