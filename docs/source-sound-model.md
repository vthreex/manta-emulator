# Source sound model (EXPLORATORY)

Sound for ATV and the analog inputs: ATV, AV1, AV2, S-Video, SCART, YPbPr, VGA (HDMI1/HDMI2 are accepted names for the HDMI audio work; they
stay silent until `Msd309Machine::hdmiAudibleSource()` is filled in). Code: `src/audio/source_sound.*`, gate in `Msd309Machine::soundSource()` /
`audibleSource()` (`src/board/machine.cpp`). Evidence: [evidence/source-sound](../evidence/source-sound/).

## Use
* Startup option `--exploratory-source-sound` (output model only, not machine state: allowed on top of a save state). Without a sound plugged
  in it does nothing.
* Remote function, changed at run time like plugging a cable: `source-sound=SRC[=FILE|tone]`, `source-sound=SRC=off`.
  `SRC` = `atv`, `av1`, `av2`, `svideo`, `scart`, `ypbpr`, `vga` (`hdmi1`, `hdmi2` reserved). `FILE` = WAV (PCM 8/16/24/32-bit or float, any rate,
  mono/stereo) or MP3 (MPEG-1/2 Layer I/II/III, via minimp3), played in a loop; empty or `tone` = built-in 1 kHz sine at -12 dBFS.
* Output goes the same way as DTV sound: desktop waveOut/ALSA, browser/Android `manta_audio_read` (48 kHz stereo int16), `--audio-wav FILE`.
  The run summary has a `source_sound` block (`plugged`, `selected_source`, `audible_source`, the register values, `playing`, `starts`).

## What is real (read from the ORIGINAL firmware's own register writes; nothing is answered to the guest)
* **Speaker mute** `1F225B18` bit 7. The firmware sets it with the MUTE key (0x26 -> 0xA6, also bit 7 of `1F225B44`/`1F225B4C`) and writes 0xFF
  on every switch to a source without a detected signal (NO SIGNAL); it clears it when a signal is found (ATV station locked: 0x26).
  The model plays only while bit 7 is clear, so the firmware's own mute and no-signal decisions are heard.
* **Audio input mux** `1F2258D0` (also `D4`, `EC`): 0xAE on ATV, 0xAA on the analog line inputs, 0xAD on HDMI (research table), 0xA8 on DTV
  (so DTV, which shares the CVBS video path value and leaves `1F204A00/08` as they were, never matches a line input).
* **Which connector** (line inputs share 0xAA): SC bank 1 reg 0x02 bits 2:0 = 0 (analog ADC) with `1F204A04` = 0x6000 YPbPr / 0x4000 VGA;
  = 4 (CVBS/Y-C) with `1F204A00` = 0x28 SCART, 0x18 S-Video, 0x08 AV1/AV2 told apart by `1F204A08` = 0x0904 AV1 / 0x0902 AV2.
  ATV uses the same video path as AV1; the audio mux tells them apart. ATV also needs a locked station (`atv-stations=...`).

## What is NOT real
* The audio DSP is not emulated: the sound is the user's file or the tone, not demodulated SIF / sampled line-in audio.
* Firmware volume, balance, sound mode, AVL and the equaliser are **not** applied. VOL+/VOL- move `1F225B18` low bits, `1F225B44` and
  `1F225B50` (table in the evidence), but their scale is not decoded, so applying them would be a guess.
* One sound per source, not per ATV station.
* PCM is released on the virtual 312 MHz clock (like the DTV models), so it follows emulated time, not the wall clock.

The AV/S-Video/SCART line-signal work (PR #9) adds `Riu::selectedLineInput()` with the same `1F204A00/08` values (plus `1F204A0C`);
once both are merged `soundSource()` can call it for the CVBS inputs.

## Limits today
* The line inputs show NO SIGNAL until a line-signal model answers the AFEC/VD (AV/S-Video/SCART) or the ADC mode detector (YPbPr/VGA);
  the firmware then keeps its speaker muted and so does this model. Their sound becomes audible as soon as those signal models make the
  firmware unmute (`selected_source` in the summary already names the right input).
* With the live state's stored ATV channel (864.25 MHz) the firmware unmutes the sound but keeps the main window blue; the picture side is
  the ATV tuner model's work (docs/atv-tuner-model.md).
