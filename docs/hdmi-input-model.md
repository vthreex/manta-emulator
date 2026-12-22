# Generated HDMI / DVI input signal (EXPLORATORY)

`--exploratory-hdmi-signal MODE` (e.g. `1920x1080@60`, `1920x1080i@60`, `1280x720@50`, `720x576@50`, `640x480@60`; list in `src/video/hdmi_modes.hpp`)
or the raw form `--exploratory-input-timing HPERIOD:VTOTAL:SYNC[:VSTART:HSTART:VEND:HEND]`. Off by default; strict runs are unchanged. The values
are generated from standard CEA-861 / VESA timings; nothing here is a measurement of the real board.

## What the original firmware reads (all from its own code)
* Scaler bank 1 (main window), gatherer `805F2EA0`:
  * reg `0x1E` high byte (`5E79`): bit0 / bit1 -> status bits 0/1 (sync polarity; which is H and the sense are an ASSUMPTION), bit3 -> status `0x10` = Interlace.
  * reg `0x20` (`5E80`) `& 0x3FFF` = H period in crystal clocks; `0x3FFF` or < 10 = H sync lost (status `|= 4`).
  * reg `0x1F` (`5E7C`) `& 0x1FFF` = V total; `0x1FFF` or < 200 = V sync lost (status `|= 8`).
  * H freq x10 = (XTAL / Hperiod) / 100 (`805F1B94`), V freq x10 = H freq x10 * 1000 / V total (`805F1BD8`); XTAL 12 MHz is an ASSUMPTION that
    the firmware's own banner confirms (it reports 60 Hz for the 1080p60 timing).
* Active window, gatherer `805F2FE0`: x = reg `0x13`, y = reg `0x12`, width = reg `0x15` - x + 1, height = reg `0x14` - y + 1 (12 bit each).
* HDMI sources (`0x50`-`0x53`): `805EA9D8` -> `805FB8BC(port)` bit 15 of `0x1F22145C` (port 0) / `0x1F221460` (port 1, source `0x52`): set = clock lost.
* HDMI packet status: `805FB0F8` reads `0x1F221584`; `805EA6DC` splits the low byte into 8 flags at `0x806B9610`; `803E1520` debounces flag 0 and
  then re-reads the AVI InfoFrame (`805EA800`). With the flags at 0 the firmware treats the input as **DVI**.

## Results (native, from the NO SIGNAL snapshot, HDMI1 = raw `0xF7`, then INFO `0x16`)
| mode | the firmware's own INFO banner |
|---|---|
| none (no signal) | NO SIGNAL dialog |
| 1920x1080@60 | **DVI1 1080p@60Hz** (NO SIGNAL hidden, audio DSP re-activated, `MApp_Scaler_SetVideo3DMode` runs) |
| 1280x720@50 | DVI1 720p@50Hz |
| 720x576@50 | DVI1 576p@50Hz |
| 640x480@60 | DVI1 640x480@60Hz |
| 1920x1080i@60 | DVI1 1080i@60Hz (needs V total = whole frame and the window over both fields; per-field values give 1920x540) |

## Input selection
The generated timing answers only while the firmware selects the digital input: SC bank 1 reg `0x02` bits 2:0 = 7 (observed HDMI `0x407`/`0x487`,
AV `0x584`, YPbPr `0x4F0`, VGA `0x80`). On ATV/AV/SCART the TV keeps showing NO SIGNAL. YPbPr and VGA have their own runtime functions (docs/analog-input-model.md).

## HDMI2 (second connector)
* Port select, from the original firmware: its source switch writes `0x1F221384` bits 2:0 = **2** when HDMI1 is selected (writer `806013B0`) and **1** when
  HDMI2 is selected (writer `80601484`); the PM register `0x1F001D2C` bits 5:3 follow the same 2 / 1 pattern. Found by a bank-resolved write-log diff
  (host run from the live state, HDMI1 = raw `0xF7` vs HDMI2 via SOURCE raw `0x41`, DOWN x3, OK). Only these two values are observed; other bits unknown.
* Model (EXPLORATORY): each connector has its own cable. The timing (and the picture) answered while bank 1 reg `0x02` & 7 = 7 is the cable on the
  connector named by `0x1F221384`; before the firmware has written it (unknown) the HDMI1 cable answers, as before this model; any other value = no cable.
* Run time: `hdmi-signal=2:MODE` / `hdmi-signal=2:off`, `input-picture=2:FILE.bmp` (empty = built-in). No prefix (or `1:`) = HDMI1, unchanged.
  Startup: `--exploratory-hdmi2-signal MODE`.
* Results (host run, live state, same INFO key): HDMI1 cable only + HDMI2 selected -> NO SIGNAL (banner `HDMI2`); HDMI2 cable 720p50 -> **DVI2 720p@50Hz**
  with its own picture; HDMI2 cable only + HDMI1 -> NO SIGNAL; both plugged, HDMI1 -> HDMI2 via the list -> each shows its own picture; `hdmi-signal=2:off`
  while on HDMI2 -> NO SIGNAL dialog.
* Not modelled: the per-port clock-lost bit (`805FB8BC`: bit 15 of `0x1F22145C` / `0x1F221460`); the live profile reads it 0 (clock present) for both ports
  via `--diagnostic-riu-zero-unknown-reads`, and the timing alone already decides NO SIGNAL.

## Sound (HDMI1 / HDMI2, EXPLORATORY host-side sound)
* Uses the shared source-sound player (`--exploratory-source-sound`, docs/source-sound-model.md): `source-sound=hdmi1=FILE|tone` / `source-sound=hdmi2=...`,
  `...=off`. The PCM is the user's file or a tone; no sound passes through the audio DSP. The firmware's mute (1F225B18 bit 7) is applied,
  and its volume with `--exploratory-output-gain` (docs/audio-dsp-core.md).
* When it plays, read from the original firmware (bank-resolved write logs + run summary `source_sound.registers`, host run from the live state):
  * HDMI selected, **no signal**: audio input select `0x1F2258D0` = `0xAD` (writer `804FAE34`), speaker muted (`0x1F225B18` = `0xFF`). Same on HDMI1 and HDMI2.
  * HDMI selected **with the generated signal**: the firmware detects a DVI source (banner `DVI1` / `DVI2`) and switches the audio input to `0xAA`, the value
    it also writes for AV1 / S-Video / YPbPr / VGA, and unmutes (`0x1F225B18` = `0x33`). So with a DVI source it takes sound from an analog input, as TVs do for
    DVI; which analog jack that is on this board is not known. `0xAD` is taken to be the HDMI (digital) audio input (inferred, not documented).
* Model: the clip of `hdmiN` plays while the firmware routes that connector (`0x1F221384`, see HDMI2) with a cable to the scaler (bank 1 reg `0x02` & 7 = 7)
  and the audio input is `0xAD` or `0xAA`, and the speaker is unmuted (`Riu::hdmiAudioRouted`, `Msd309Machine::hdmiAudibleSource`).
* Results: HDMI1 cable + tone -> plays on HDMI1 (`playing: hdmi1`); HDMI2 cable + tone -> plays on HDMI2; HDMI1 cable only, HDMI2 selected, tone set for
  HDMI2 -> silent (NO SIGNAL, muted); MUTE key (raw `0x0F`) -> `0x1F225B18` = `0xB3`, silent; `hdmi-signal=off` -> silent.
* Tried and not kept: answering HDMI packet flag 0 (`0x1F221584` bit 0, read by `805FB0F8`) as set. The firmware reads it but still reports DVI and keeps
  `0xAA`; the HDMI-mode decision needs more (AVI InfoFrame bytes around `0x1F204F00`, read by `805FB750`; `0x1F2213C0` read by `805FB908`). Not modelled.

## Picture (`--exploratory-input-picture FILE.bmp`, default: a built-in generated landscape with a colour-bar strip)
Once the firmware detects the signal it programs the pipeline itself (bank-resolved write log, HDMI1 1080p60 vs no signal): capture window bank 1 regs
`0x04`..`0x07` = V 41, H 192, 1080 x 1920; IPM fetch 1920 / 1080 lines (bank 0x12); scaling 1:1 (bank 0x23; the panel LC420WUE is 1920x1080);
YUV->RGB matrix (banks 0x10 / 0x0F); bank 0x10 reg `0x19` written 0. The presenter (`Msd309Machine::publishPreview`) draws the picture behind the OSD only while
bank 0x10 reg `0x19` = 0 (main-window mute, meaning inferred from that write), inside the main display window (bank 0x10 regs `0x08`..`0x0B`, panel pixels;
observed 112..2031 x 0..1079 = the panel DE window regs `0x04`..`0x07`), cropped like the capture window. Nearest scaling.
Verified behaviour: plug in -> picture, WIDE -> the firmware's aspect modes crop/zoom it, unplug -> the firmware mutes and shows NO SIGNAL again.

## Colour pipeline (picture settings act through the firmware's own registers)
The picture is not pasted over the screen as-is: it goes through the colour registers the original firmware programs, so the PICTURE menu changes it.
* Tested by register diff (write log from the NO SIGNAL snapshot, HDMI1 1080p60, menu setting changed with the virtual remote):
  * Contrast +40 steps rewrites the VOP matrix bank 0x10 regs `0x26`..`0x2E` (writer 805DD950): `0574 03BF 0000 11A1 03BF 10A7 0000 03BF 066F` ->
    `058F 03D1 0000 11A9 03D1 10AA 0000 03D1 068F` (every coefficient ~+2%).
  * Brightness +40 steps writes bank 0x0F regs `0x36`/`0x37`/`0x38` (writer 805DE4FC..805DE50C): `03F0` -> `04C8` each; the matrix is unchanged.
* Model (ASSUMPTIONS, labelled in the code): input RGB -> YCbCr BT.601 full range (Cb/Cr centred); matrix rows R/G/B x columns Cr/Y/Cb,
  13-bit sign-magnitude s2.10 (bit 12 = sign; with the base values this is the standard YCbCr->RGB inverse with Y gain 0.94), enable = bank 0x10
  reg `0x2F` bit 0; brightness = (reg - 0x400) / 4 added to R/G/B after the matrix (11-bit, 10-bit output units). Gamma, DLC, sharpness and
  noise reduction are not applied.
* Result: Contrast up -> brighter, more saturated picture; Brightness up -> raised black level (the black bar turns grey), as on a real set.

## 3D (key raw `0x00`, only with a signal)
The 3D key opens the original '3D Set' page: 3D On/Off, 3D Mode (AUTO, side by side, top bottom, line by line, frame alternative), L/R Switch,
2D to 3D (switches 3D off) and 3D Scene (depth, 2D to 3D only). Register diffs of every setting (write log from 1640 M, same snapshot and keys):
* Every mode change reloads a scaler table (805F887C) and sets the frame-buffer addressing in SC bank 0x12: regs `0x10/0x11` and `0x12/0x13` =
  two eye base addresses (units of 2 pixels), `0x16` = line pitch, `0x17` = fetch width; reg `0x03` = `0x202` in every two-eye mode, `0x232` for
  frame alternative, 0 in 2D. Bank 0x23 regs `0x07/0x08` = horizontal ratio (2^20 = 1:1).
  * side by side: second eye +960 px, fetch 960 (`0x3C0`), H ratio 0x080001 (1/2).
  * top bottom: second eye +518,400 units = 540 lines.
  * line by line: second eye +1 line, pitch 3840 (`0xF00`).
  * 2D to 3D: second eye +80 px (Scene 5) / +96 px (Scene 6), fetch 1840 / 1824, H ratio 1840/1920: a uniform shift of the same picture.
* Model (EXPLORATORY): each eye is read at exactly those addresses from the captured frame and scaled into the display window. ASSUMPTION: the
  panel output interleaves the eyes line by line (passive 3D), which without glasses and at preview size is drawn as a 50/50 mix of both eyes.
  Frame alternative needs a moving source; a still picture has identical eyes and is drawn like 2D. Not verified panel output.
* Test pictures: any side-by-side / top-bottom image through "Picture..."; a wrongly chosen mode mixes the wrong halves, as on a real set.

## Run time and browser
* Remote functions `hdmi-signal=[PORT:]MODE` / `hdmi-signal=[PORT:]off` (plug / unplug, PORT 1 or 2, default 1) and `input-picture=[PORT:]FILE.bmp` (empty = built-in), e.g. in `--ir-script`.
* Live page box "HDMI input": mode list, "Picture..." (any image, converted to a 32-bit BMP in the browser), "Switch to HDMI1" (raw `0xF7`), Plug in / Unplug.
  After Restart/Reboot a plugged cable is plugged in again.

## Not modelled yet
* HDMI packets (flag 0 / AVI InfoFrame) -> the banner says DVI1, as a real set does for a source that sends no HDMI packets (e.g. a DVI source).
* Gamma/DLC/sharpness/noise reduction, real HDMI (digital) audio (see Sound), HDCP, and the sub window. Colour/Tint are folded into the same matrix by the firmware
  (expected, not yet tested by a register diff).
