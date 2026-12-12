# EXPLORATORY source sound: host runs (2026-12-12)

Host tool: `android/tools/host_run.cpp` (live save state, SCART / NO SIGNAL), profile from `android/tools/prepare_assets.py`,
extra args `--exploratory-source-sound [--audio-wav FILE] --summary FILE`. Times in the scripts are millions of guest instructions after start.

## ATV: plays while the firmware unmutes, stops on MUTE ([atv-mp3-mute-script.txt](atv-mp3-mute-script.txt))
Station at 864.25 MHz (the live state's stored ATV channel tunes divider 14450 = 864.2 MHz), a 3 s 440 Hz MP3 plugged into `atv`,
source list to ATV, MUTE at +650 M, MUTE again at +750 M:
```
EXPLORATORY source sound at dispatch 1566879076: playing atv (firmware audio mux ae, speaker 26; firmware volume not applied)
EXPLORATORY source sound at dispatch 1951984997: silent, was atv (firmware audio mux ae, speaker a6; firmware volume not applied)
EXPLORATORY source sound at dispatch 2052435301: playing atv (firmware audio mux ae, speaker 26; firmware volume not applied)
ran 900 M in 5.6 s, audio frames 1311122, rc 0
```
`--audio-wav`: 27.3 s of 48 kHz stereo, spectral peak 440 Hz. With `source-sound=atv=tone` the same run gives the 1 kHz tone.

## Which source the firmware selects ([summaries.json](summaries.json))
`selected_source` is read from the firmware's own registers after its source switch; `audible_source` stays empty on every line input
because without a line-signal model the firmware shows NO SIGNAL and keeps its speaker muted (1F225B18 = 0xFF).
| run | 1F2258D0 | SC1 reg 02 & 7 | 1F204A00 | 1F204A04 | 1F204A08 | selected |
|---|---|---|---|---|---|---|
| ATV | ae | 4 | 08 | 0400 | 0904 | atv |
| AV1 | aa | 4 | 08 | 0400 | 0904 | av1 |
| AV2 | aa | 4 | 08 | 0400 | 0902 | av2 |
| S-Video | aa | 4 | 18 | 0410 | 0b31 | svideo |
| SCART | aa | 4 | 28 | 5400 | 0900 | scart |
| YPbPr | aa | 0 | 01 | 6000 | 0000 | ypbpr |
| VGA | aa | 0 | 01 | 4000 | 0000 | vga |

## Firmware mute / volume registers (write-log diffs, `--diagnostic-riu-write-log`)
| action (ATV, station locked) | 1F225B18 | 1F225B44 | 1F225B4C | 1F225B50 |
|---|---|---|---|---|
| none | 26 | 0b | 0c | 40 |
| MUTE | a6 | 8b | 8c | 40 |
| VOL+ x4 | 22 | 0a | 0c | 10 |
| VOL- x4 | 32 | 0b | 0c | 60 |
Every switch to a source without signal writes 1F225B18 = 0xFF (and B44/B48/B4C = 0x8C). VOL+/VOL- in NO SIGNAL write nothing here.
Only bit 7 (mute) is applied by the model; the volume encoding is not decoded (firmware volume not applied).
