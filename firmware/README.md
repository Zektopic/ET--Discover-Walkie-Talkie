# Walkie-talkie firmware

New firmware for board V2.0. One set of source files builds for both chips the board takes:

- **CH32V203C8T6** (WCH, RISC-V), bare or as a WeAct BluePill Plus
- **STM32F103C8T6** (ST, Arm), bare or as a Blue Pill

A radio with one chip talks to a radio with the other. It does **not** talk to the old Arduino version: the
sound is packed differently on air.

> **Not yet run on real hardware.** It builds without warnings, and two emulated radios hold a conversation with
> the finished files (see [Tests](#tests)). The first real board still has to prove the analog parts, the range
> and the battery life.

## Using it

| Do this | What happens |
|---|---|
| Hold **Talk** | Red light on: speak. If somebody else is talking you hear a low beep, and your turn starts when they stop |
| Let go | The other side hears a short double beep |
| **Volume up / down** | Ten steps, 3 dB each. The lowest is silent |
| **Channel** | Next of 8 channels. It beeps as many times as the channel number |
| Hold **Channel** while switching on | Microphone test: you hear yourself, nothing is sent |

Volume and channel are remembered. The green light is on while receiving and flashes every 4 seconds when idle.
A red double flash instead means the battery is low (under 3.5 V). Under 3.3 V it no longer transmits. Both
lights blinking in turn mean that the radio chip was not found; it keeps trying.

Anyone on the same channel can listen in. The sound is not encrypted.

## Build

```sh
sudo apt-get install --no-install-recommends make gcc-arm-none-eabi gcc-riscv64-unknown-elf
make
```

The results are `build/ch32v203/walkie-talkie.bin` and `build/stm32f103/walkie-talkie.bin` (also `.hex` and
`.elf`). No vendor library or C library is needed. GitHub builds both files for every change and keeps them under
the run's *Artifacts*.

## Flash

Use the header with SWDIO, SWCLK, 3V3 and GND.

- **CH32V203** needs a **WCH-LinkE** (an ST-Link cannot do it). In WCH-LinkUtility, load the `.bin` at address
  `0x08000000`.
- **STM32F103** takes an ST-Link. Load the `.bin` at `0x08000000` in STM32CubeProgrammer, or:

```sh
st-flash write build/stm32f103/walkie-talkie.bin 0x08000000
```

The serial port (PA9, 115200 baud) prints what it finds at start: settings, battery voltage and whether the radio
answers. After each message it prints how many pieces were received and lost.

## First board: suggested order

1. Serial port connected, no radio: it should report the battery voltage and `radio not found`.
2. Radio fitted: `radio ok`.
3. Switch on with **Channel** held: you should hear yourself. This checks microphone, chip and speaker without a
   second unit.
4. Two units a few metres apart, at the default low power.

## Settings in the code

- [`src/board.h`](src/board.h): every pin and level. A board change should only touch this file.
- [`src/config.h`](src/config.h): radio power, channels, beeps, time limits, battery levels.

**Radio power** starts at the second-lowest step (`RF_POWER 1`), because the PA+LNA module adds 20 to 25 dB and the
top step can be over the legal limit for this band. To raise it: `make clean && make EXTRA=-DRF_POWER=3`.

**Older radio chips:** the nRF24L01 without the "+" cannot do the slow, far-reaching data rate. Build both units with
`EXTRA=-DRF_RATE_1M=1` for those.

## How it works

Sound runs in slots of 1.6875 ms (27 samples at 16 kHz), driven by hardware.

- **Talking:** the microphone is sampled 64,000 times a second, filtered down to 16 kHz, levelled and packed to 4 bits
  per sample. 54 samples fill one 32-byte radio packet. Each packet is sent twice, 5 ms apart.
- **Listening:** packets are sorted into a short queue. If both copies of one are lost, the gap is faded over. The two
  radios' clocks always differ slightly, so playback adds or drops single samples to stay in step.
- **Idle:** after 20 seconds the receiver listens for 5 ms out of every 40 ms and the chip runs at 8 MHz. A packet
  arrives every 1.7 ms when somebody talks, so the call is still caught.

| Old sketch | New firmware |
|---|---|
| 1 Mbit/s, every packet sent once | 250 kbit/s, the radio's most sensitive rate, with every packet sent twice |
| A lost packet is a hole in the sound | Repaired from the copy, or faded over |
| 8-bit sound, no filters or level control in the code | 16 kHz sound with filters and automatic level |
| One fixed frequency at the edge of Wi-Fi channel 1 | 8 channels, most of them above Wi-Fi channel 11 or in the gaps |
| Receiver always on | Receiver on about 12 % of the time when idle |
| Every bounce of the talk button switches the radio over | Buttons are debounced; a stuck talk button stops after a minute |
| No sign of a dead radio or an empty battery | Lights, serial log, automatic restart of the radio, watchdog |

## Tests

```sh
make test       # sound, packets, lost packets, clock differences, settings memory: runs on your computer
pip install unicorn numpy
make emulate    # the finished .bin files on two emulated chips, linked by an emulated radio
```

`make emulate` covers both chips in both directions, 10 % packet loss, interference bursts, a missing crystal, both
people pressing Talk, idle napping, saved settings, a missing or reset radio, low battery and a stuck button.

What the tests cannot show: real range, sound quality through the real microphone, filter and speaker, current draw,
and behaviour of the chips that differs from their manuals. If a CH32V203 board stays silent, look first at its
interrupt set-up in `src/startup_ch32v203.S`: the emulator has to imitate WCH's own additions there.
The register addresses were compared with WCH's own header file.
