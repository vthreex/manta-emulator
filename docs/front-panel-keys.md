# Manta LCD4214 side-panel buttons (local keypad)

The buttons on the side of the TV are read by the original firmware through two SAR ADC channels (a resistor ladder per channel). Nothing
about them is invented on the emulator side except the voltage on the pin while a button is held; every other fact below is read from the
stock firmware image (`firmware/manta-lcd4214-original.bin`, runtime image base `0x803B0180`).

## What the firmware does

| Address | Routine | What it shows |
|---|---|---|
| `804F1978` | `msKeypad_Init` (string `[msKeypad_Init]: Allocat...` at `80625408`) | registers SAR channel 0 (regs `2814/2815`) and channel 1 (`2818/2819`) as keypad channels: table `806E8224 = {0, 1}`; programs the SAR block `2800/2801/2804` |
| `804F13D4` | channel reader | jump table `806253E8`: channel 0..7 -> bytes `BF002834 2835 2838 2839 283C 283D 2840 2841` |
| `804F1574` | `msKeypad_CH_GetKey(ch, *key, *repeat)` | 10 samples of the channel (10 ms sleep `805CBC90` per pressed sample); for every sample the first threshold of the channel's row that is above it counts one; a level with at least 9 of 10 samples is the key. The key is reported once it was seen on several polls in a row (state `806E8221..23`, repeat after a delay) |
| `804F18F0` | `msKeypad_GetKey` | polls channels 0..3, called from `803E6D0C` |

Tables (`80625450` key codes, `80625460` thresholds, `80625470` = 4 levels per channel):

| Channel | Thresholds | Key codes | Keys |
|---|---|---|---|
| 0 (`BF002834`) | `30 70 B0 E0` | `1F 1E 41 FF` | CH+, CH-, SOURCE, (none) |
| 1 (`BF002835`) | `30 70 B0 00` | `1C 15 40 FF` | VOL-, VOL+, MENU, (never) |

The key codes are the same bytes the IR receiver delivers (`configs/input/ir-keymap.tsv`: `1F` CH+, `1E` CH-, `41` SOURCE, `1C` VOL-, `15` VOL+,
`40` MENU, all PROVEN or BEHAVIOURAL there), so a side button reaches exactly the handler of the matching remote key.

There is **no POWER level** on either channel. The TV's standby button is not on this keypad (it is presumably a PM-domain input); it is not
modelled, and no side-panel POWER key is offered.

## What the emulator does

`PANEL_CH+`, `PANEL_CH-`, `PANEL_SOURCE`, `PANEL_VOL-`, `PANEL_VOL+`, `PANEL_MENU` are host functions (front-end `KEY` lines, `--ir-script`,
the web/Android `manta_key`). The machine (`src/input/front_panel.hpp`, `Msd309Machine::deliverIrFunction`) puts the button's channel at the
middle of its level (8-bit codes `18`, `50`, `90` of a 3300 mV reference), holds it for `--panel-key-hold` dispatches (default 20 M) and then
returns it to 3300 mV (code `FF`, above the firmware's `E0` no-key level). The firmware's own scan does the rest.

- **EXPLORATORY**: the real ladder's resistor values and voltages are not known; the chosen voltage is only "inside the level the firmware
  defines". Every press is logged as EXPLORATORY with the key code from the original table.
- Needs `--exploratory-sar-fullscale` (part of the stock desktop/web/Android profile): without it the keypad ADC is not converted and a press
  is refused with a log line.
- Only for the stock Manta image. With `--unverified-firmware` (other boards) `PANEL_*` names are refused unless `--sar-keymap` maps them
  (see `configs/input/sar-keymap.tsv` for the OKbin keypad).

## Front ends

- Windows Qt Control Centre: a "Side" strip between the picture and the remote (Manta board only).
- Android: a "TV side buttons" row above the remote.
- Web live build: a "TV side buttons" row under the live controls.
