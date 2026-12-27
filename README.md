# Walkie-talkie

A push-to-talk radio for 2.4 GHz with one lithium cell, USB-C charging and a printed case. Version 2.0 is a new design. The original Arduino version is kept unchanged in [`archive/`](archive).

> **Nothing here has been built yet.** The circuit, board and case were checked by software only. Read [Check before ordering](#check-before-ordering) first.

| Board with bare parts | Same board with modules | Case |
|---|---|---|
| ![Board from the front](hardware/renders/board-front.png) | ![Modules on top](hardware/renders/modules-on-top.png) | ![Closed case](hardware/renders/case-closed.png) |

## What is where

| Folder | What it holds |
|---|---|
| [`hardware/`](hardware) | KiCad 10 project: schematic, board, parts library, [pin map](hardware/pinmap.md) |
| [`hardware/production/`](hardware/production) | Gerbers (folder and zip), part list, placement list, [schematic as PDF](hardware/production/schematic.pdf), check reports |
| [`hardware/enclosure/`](hardware/enclosure) | Case as an editable [FreeCAD project](hardware/enclosure/walkie-talkie-case.FCStd), with STL and STEP files exported from it |
| [`hardware/3d/`](hardware/3d) | 3D model of the board (STEP) |
| `firmware/` | New code for both chips, added in its own pull request |
| [`archive/`](archive) | The older circuit, case and code, unchanged |

## Module or bare parts

The board has five blocks. In each one, fit **either** the module **or** the bare parts below it. Both use the same spot, and you can mix: for example a bare chip with a radio module. Never fit both in one block.

| Block | Module on top | Bare parts in the same spot |
|---|---|---|
| Processor | Blue Pill (STM32F103C8T6) or WeAct BluePill Plus (CH32V203C8T6) | CH32V203C8T6 (WCH, RISC-V) or STM32F103C8T6 (ST): same pads, same pins |
| Radio | nRF24L01+PA+LNA, 2x4 pins | nRF24L01+ and RFX2401C with an SMA socket |
| Microphone | MAX9814 module (pin order of Adafruit 1713) | MAX9814 and a 9.7 mm capsule |
| Speaker amplifier | PAM8302 module (pin order of Adafruit 2130) | PAM8302A |
| Charger | TP4056 USB-C module with protection (six pads) | USB-C socket, TP4056, DW01A and FS8205A |

The column **Fit for** in [`bom.csv`](hardware/production/bom.csv) says which parts belong to which choice. `Always` parts are needed in every version. The easiest build is all five modules: then only the `Always` parts are small.

## What is better than the original

| Original (from its schematic and sketch) | Version 2.0 |
|---|---|
| ATmega328P run at 16 MHz from less than the 4.5 V it needs | CH32V203 or STM32F103, made for 3.3 V |
| One of the two speaker outputs of the audio library is tied to ground | One speaker signal, two filter stages, coupling capacitor |
| LM358 microphone amplifier with a fixed gain of about 300 | MAX9814 with automatic gain, and a filter before the converter |
| Microphone, radio and amplifier share one supply | The microphone has its own low-noise 2.8 V regulator |
| AMS1117-2.5 with 680 ohm in its ground leg, which does not hold a steady voltage | AP2112K 3.3 V regulator |
| 1N4007 in the supply, which wastes about 0.7 V | MOSFET switch |
| Speaker amplifier always on | Amplifier and microphone switched off when not needed |
| No charger, cell protection, fuse or power switch | USB-C charging, protection, 1.5 A resettable fuse, reverse battery clamp, slide switch |
| No battery reading | The processor measures the battery |
| Volume pins not connected | Volume up, volume down and channel buttons, talk and receive lights |
| Two-layer board, no KiCad files | Four layers with a full ground layer, KiCad project, six test points |

Not included: a display. Header J7 takes a small I2C one, but the case has no window for it.

## Board

- 58 x 88 mm, corner radius 3 mm, 4 layers, 1.6 mm, all parts on the front
- Smallest track and gap 0.15 mm, smallest hole 0.3 mm
- The antenna track is 0.33 mm wide, meant for a stack-up with about 0.2 mm between the two top layers
- J3 battery: plus on the square pin. J4 speaker: 8 ohm
- J8 programming header: SWD, serial port and BOOT0. The CH32V203 needs a WCH-LinkE

## Case

64 x 94 x 36 mm outside.

| Print | Pieces | How |
|---|---|---|
| `case-base`, `case-lid`, `battery-divider` | 1 each | As the STL lies |
| `button-talk`, `button-vol-up`, `button-vol-down`, `button-channel` | 1 each | As the STL lies |
| `plate-antenna`, `plate-usb` | 1 each | Flat |

You also need four M3 x 20 screws, a 40 mm speaker up to 5.5 mm deep, and a cell up to 34 x 50 x 10 mm.

1. Lay the cell in the base, then the divider over it. Bring the battery wire up through the notch on the left.
2. Put the four buttons in their slots.
3. Push the two plates over the antenna socket and the USB socket. **With a module, the hole goes nearer the lid. With bare parts, turn the plate over so that it goes nearer the floor.**
4. Lower the board into the base with the plates in their grooves.
5. Glue the speaker into the ring in the lid, close the lid and fit the screws.

Solder the modules straight onto their pin headers. Sockets would make them too tall. Cut the solder pins under the board to 3 mm.

![The case, taken apart](hardware/renders/case-parts.png)

### Changing the case

Open `walkie-talkie-case.FCStd` in FreeCAD 1.0 or newer. It holds all nine parts, each with its own sketches and steps.

- **Sizes:** double-click the `Dimensions` table, type a new value in column B and recompute. Wall thickness, battery room, button positions, speaker size and the rest all follow. The last block of the table is calculated, so leave that one alone.
- **Lettering:** this is a plain sketch in the lid, `LetteringSketch`. It doesn't move with the table.
- **Print files:** select a part, then **File > Export** as STL or STEP. The parts sit as assembled, so turn the lid over in your slicer. The STL files here are already turned for printing.

The plates are drawn in the position for modules.

![The case in FreeCAD](hardware/renders/case-freecad.png)

## Check before ordering

1. **Print the board at 1:1 on paper** and lay your modules on it. Module makers change hole positions.
2. **Check the module pin orders.** Copies of the microphone, amplifier and charger modules can differ from the labels on the board.
3. **SMA socket:** its height was taken from a similar part. Print `plate-antenna` first and try it.
4. **Slide switch:** confirm which side is ON with the real part. The board says ON at the end nearer the volume buttons.
5. **Electret capsule and FS8205A:** compare the pins with the datasheet of the exact part you buy.
6. **1 A charger module:** use a cell of 1000 mAh or more. The bare-part charger is set to about 0.5 A.
7. **Transmit power:** the radio amplifier can put out about 100 mW or more. Check your local limit for 2.4 GHz and set the power in the firmware to match.
8. **Antenna first:** never transmit without an antenna, it can damage the radio amplifier.

The bare-part radio uses the matching values of the chip makers and has not been tuned. For a first board, the radio module is the safer choice.

## What was checked, and what was not

| Checked by software | Result |
|---|---|
| Electrical rules in the schematic | 0 errors, 0 warnings |
| Board rules, and board against schematic | 0 errors, nothing unconnected. 15 warnings, all because lettering was trimmed from footprints on this board |
| Pins of the CH32V203C8T6 against the STM32F103C8T6 | All 48 match |
| Gerbers read back | Size, layers and holes as designed |
| Case, as exported from FreeCAD, against the 3D board | No collision with bare parts or with modules. The module shapes are simplified |
| Editing the FreeCAD project | Seven sizes changed, and every part rebuilt without errors |

**Not checked:** a real board, sound quality, range, battery life, heat, or a printed case.
