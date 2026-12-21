# EXPLORATORY mp3 playback in the MUSIC tab: host runs (2026-12-21)

Native Linux engine, live save state, host-folder USB stick, real coprocessor, `--exploratory-file-audio --audio-wav FILE`. Summaries: [summaries.json](summaries.json).
Test files: 440 Hz mono 5 s, and 20 s stereo files with 440 Hz left and 1000 Hz right.

| Run | Result |
|---|---|
| `off` (option not given) | strict stop as before |
| `m2200` | plays to the end, Repeat All starts it again; WAV has the 440 Hz tone |
| `pause`, `ff`, `fb`, `stop`, `next` | driven from the on-screen buttons; the firmware's screens follow ([player.png](player.png): end of song, resumed after a pause, FF8X, stopped) |
| `vol` | four VOL+ presses raise the level (RMS 133 to 307), MUTE gives silence, a second MUTE brings the sound back |
| `s22`, `vbr`, `s48` | 22.05 kHz MPEG-2, VBR, 48 kHz 320 kbit/s: right pitch in each channel, no underruns |
| `wav`, `wma`, `m4a` | player opens, no sound, no stop (not supported) |
| `dtv_base`, `dtv_file` | DTV sound without and with the option: identical WAV files |
