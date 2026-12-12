# Line inputs: AV1, AV2, S-Video, SCART (EXPLORATORY)

Opt-in, runtime only, like plugging a cable. Nothing happens unless a remote function plugs a connector; the save state and snapshot are not changed.

```
line-signal=av1                 plug a PAL source into AV1 (built-in picture)
line-signal=scart=PICTURE.bmp   plug SCART with a user picture (24/32-bit BMP)
line-signal=svideo=off          unplug one connector
line-signal=off                 unplug all
```
Connectors: `av1`, `av2`, `svideo`, `scart`. Several can be plugged at once; only the one the firmware has selected answers.
The run summary lists `exploratory_line_signal` (plugged connectors, pictures, and the connector the firmware selects), and every call is in
`virtual_remote_log`.

## Which connector the firmware selected (`Riu::selectedLineInput()`)
Read only from what the original firmware wrote on its own source switch, not from any model state. Host write-log diffs (`android/tools/host_run.cpp`,
`--diagnostic-riu-write-log`, live save state, switch at +120 M, log the last written value):

| source | SC bank 1 reg 0x02 | `1F204A00` | `1F204A08` | `1F204A0C` | `1F206A40` (AFEC) | audio `1F2258D0` |
|---|---|---|---|---|---|---|
| AV1 | 0x584 | 0x08 | 0x904 | 2 | 0xb0 | 0xaa |
| AV2 | 0x584 | 0x08 | 0x902 | 2 | 0xb0 | 0xaa |
| S-Video | 0x584 | 0x18 | 0xb31 | 3 | 0xb0 | 0xaa |
| SCART (switched away and back) | 0x584 | 0x28 | 0x900 | 3 | 0xb0 | 0xaa |
| ATV | 0x584 | 0x08 | 0x904 | 2 | **0xbc** | 0xae |
| DTV | 0x504 | (not rewritten) | (not rewritten) | **0** | (not rewritten) | 0xa8 |

Rule: reg 0x02 bits 2:0 = 4 (decoder path), then the `1F204A00/08/0C` triple. ATV writes the same triple as AV1 and is told apart by the AFEC byte
`1F206A40` bits 3:2 (set on ATV). Reg 0x02 bit 7 is **not** a path bit: the firmware rewrites 0x584 -> 0x504 once it accepts a line signal.
The boot save state (which starts on SCART) has `1F204A08/0C` without provenance, so SCART also matches with those unknown (0x28 is written only
for SCART). The meanings of these registers are inferred from the diffs; nothing is taken from documentation.

## What the plugged connector answers
While the selected connector is plugged: the AFEC/VD status block of the ATV station model (docs/atv-tuner-model.md) with offset 0 and level 1
(HSYNC present, PAL 625/50, HTotal 1135, AVD field events), and no VIF bytes (no tuner in the path). The firmware drops NO SIGNAL, unmutes the
main window and keeps working normally (MENU tested).

Presenter: the line picture is drawn in the firmware's display window like the ATV station picture. On line sources the firmware un-mutes with a
read-modify-write of SC bank 0x10 reg 0x19 (805FF4E4) whose other bits were never written since the snapshot, so for line inputs only bit 1 is
checked (main-window black-screen bit in MStar XC driver naming; inferred). The picture is a still image, not decoded video; no colour-system or
Y/C separation effects are modelled. Sound is not part of this model (see the analog sound work).

## Checked (host run, live save state, `evidence/line-input/`)
- AV1 plugged, raw `0x4E`: NO SIGNAL gone, picture shown, MENU opens the Picture menu over it.
- AV2 via SOURCE list with only AV1 plugged: NO SIGNAL; after `line-signal=av2`: picture.
- S-Video (raw `0xF3`): picture; `line-signal=off`: NO SIGNAL comes back.
- SCART (boot source, no switch) with a user BMP: user picture; `line-signal=scart=off`: NO SIGNAL.
- ATV and DTV with AV1 plugged: unaffected (ATV NO SIGNAL without a station, DTV plays its stream).

## HDMI cable left plugged (fixed)
`Riu::externalInputTiming()` used to return the HDMI timing whenever an HDMI cable was plugged, whatever the firmware had selected, so the presenter
drew the HDMI picture with the line/ATV/DTV scaler window (a zoomed, offset piece of the picture) and the line picture never showed. The Android
app starts with the HDMI 1 card open, so plugging HDMI first and then AV broke both AV inputs. Now HDMI answers only while SC bank 1 reg 0x02
bits 2:0 = 7 (the same rule `inputTimingByte` already used); an unknown selection keeps the old answer.
Checked (host run, `android/tools/host_run.cpp`, live save state): HDMI plugged + AV1 plugged, raw 0xF7 then 0x4E: AV1 picture; back to HDMI:
HDMI picture; HDMI + AV1 + AV2 plugged, AV1 key, SOURCE, DOWN, OK: firmware selects av2, AV2 picture; AV1 with a user BMP: that picture.
