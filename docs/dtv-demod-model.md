# DVB-T demodulator mailbox + multiplex model (EXPLORATORY)

**Today:** DTV locks, scans, shows channel names, the programme guide, MPEG-2 video and sound, and can record to USB ([pvr-record.md](pvr-record.md)). The sections run in date order, so the
early ones describe problems that later ones solve.

Options: `--exploratory-dtv-demod` (mailbox responder; also keeps the original demodulator 8051 from starting) and
`--exploratory-dtv-muxes MHZ[|spec],...` / remote function `dtv-muxes=...`. DTV also needs the DTV hypothesis set used by
tests/dtv_regression.py (`+ack` on 1F206728/29, `+init` reset values, `--exploratory-provenance-extensions`, 1F203FE1 `+rmw`).

* Mailbox (original MIPS driver): address 1F224C04/C01, data C05, command C00 (1 read, 2 write, 4 write-other), doorbell 1F206905 = 2,
  completion C00 = 0xFF within 255 polls (804F2D78 / 804F2E5C / 804F2F14). Without the demodulator CPU every request timed out.
  The model acknowledges at once and keeps a register file (`DMD` lines with MANTA_DMD_LOG=1).
* Lock query 804F4FEC (stage table 806254E8): stage 0 FSM 0x23E0 == 0x0B (3 s hold logic), 1: 0x232C bit1, 2: 0x2070 bit3, 3: 0x2145 bit0,
  4: 0x212F bit0, 5: 0x24CF bit4. All read "locked" while the tuned RF (dtvTunedMHz, firmware formula trunc((MHz+36.167)*6)) is within
  1 MHz of a user multiplex.
* Result: DTV channel 1 TVP1 at 682.0 MHz (divider 4309, UHF 47) -> the firmware shows its normal DTV banner (TVP1, "No Information",
  DTV, Polski) instead of NO SIGNAL. No transport stream / video yet.

## With a transport stream (2026-11-09)
`--exploratory-dtv-stations "MHZ|8|FILE.ts" --candidate-tsp-packets --exploratory-tsp-packet-cycles 60000` (the other session's real TS input)
now works together with `--exploratory-dtv-demod`: every TS station is also a lockable multiplex; the options may be added to an older save
state (the input starts at its first packet). In this exploratory mode only:
* MBX (1F206700 bit0 "message pending") needs `--exploratory-mmio-bits 1f206700:01:00+ack`; without it the UI loop (805DB94C) hangs on DTV.
* TSP section DMA drops a fragment that does not fit (the section fails its CRC) instead of stopping (TspSectionDma::dropOnOverflow).
* TSP-CPU reads of unknown bits return 0 (same zero-unknown hypothesis as the live MIPS reads).
* MPEG video decoder command register 0x1101 (1F202201) reports bit1 "command done" (driver 80513C5C polls up to 2000x per command).
Result: DTV with dtv-one.ts locks, the firmware reads the stream (the banner name changes from TVP1 to the stream's service), MENU works,
"Signal Information" is enabled. No decoded video; the firmware keeps the video window muted.

## Channel names and EPG from a generated stream
`tools/make_dtv_ts.py CONFIG.json OUT.ts` writes PAT, PMT, NIT (network name + logical channel numbers), SDT (channel names),
EIT present/following (programme titles + descriptions) and TDT (clock); example `configs/dtv/example-mux.json`.
With it the original DTV Manual Tuning on UHF 47 finds "DTV 2" (evidence/dtv-scan-generated-2-services.png) and the original
PROGRAMME GUIDE lists "1 Emu News / Evening News" and "2 Emu Movies / The Long Boot" with the TDT clock (evidence/dtv-epg-generated.png).

## Live page and control centre
Both profiles now start with the DTV options, the DTV hypothesis set (incl. MBX `1f206700:01:00+ack`) and the example multiplex on UHF 47.
Live page box "DTV broadcast": channels (name, now/next title + description) are built into DVB tables in the page (site/live/dtvts.js,
byte-identical to tools/make_dtv_ts.py) and swapped in at run time (`dtv-stations=MHZ|8|FILE`). Verified in the wasm build (node): DTV ->
DTV Manual Tuning -> PROGRAMME GUIDE lists Emu News / Emu Movies; HDMI input unchanged. The TS-processor CPU has no diagnostic budget in this mode.

## Video decoder (MVD) handshake (exploratory)
With real MPEG-2 packets in the stream (tools/make_dtv_ts.py `"av": FILE.ts`, packets of PID 0x100/0x101 from an ffmpeg-made TS),
the firmware starts its MPEG video decoder. Command protocol (driver 80513FD0): arguments 0x1104..0x1109, command 0x1102, ack 0x1101 bit1,
answer back in the argument registers. Machine::mvdCommand answers the start-up handshake: 0x74 "alive" = 1 (80514FBC), 0x5E version =
0x11114237 (8051514C). The driver then runs its full set-up and play sequence (59 57 58 55 20 21 5C 13 14 15 12 10 11 08 0C 3C 65 39
01 1F 0A 0B 03). No status command is polled afterwards; the decoded-frame report (interrupt or shared memory) is the next unknown,
and the picture stays muted.

## Decoder interrupt and open problem (2026-11-09)
* Decoder interrupt path decoded: ISR 8050F6C8 gets its status from MVD command 0x30 (80514174), acks with 1F202200 bit2 (80513418),
  re-enables MsOS interrupt 3 = hardware IRQ 3 (table 80654D2C; mask 1F2033D0/D4, final status 1F2033F0/F4 read by 8060A840).
  On status bit 0x1000 it checks the shared frame-info byte +0x2B (8050EE70) and command 0x0D == 1 (8050DE70), then raises
  E_MVD_EVENT_UNMUTE. Modelled (Machine::mvdTick, IRQ bank 0 in Riu): one "frame shown" every 2 M dispatches while locked.
  MANTA_NO_MVDIRQ=1 disables it.
* OPEN: after DTV Manual Tuning, leaving the menu shows NO SIGNAL on the found channel (both with and without A/V packets, with and
  without the decoder interrupt, with three different signal-quality presets via MANTA_DMD_PRESET). The channel view polls
  demodulator registers 0x2122/0x2224/0x2125/0x2113/0x2332 (quality loop 804F37C0). The DTV NO SIGNAL decision is not found yet;
  the decoder ISR never ran (no command 0x30), so the un-mute path is untested.

## 2026-11-10 progress (DTV picture still blocked)
* NO SIGNAL on a clear DTV channel = screen status 1 written by 80470E60 as a placeholder (signal OK, service OK, not scrambled);
  a CA descriptor in the PMT correctly gives NO CI MODULE (status 6). MANTA_WATCH_RAM=1 logs status changes with PCs.
* The firmware never registers the decoder interrupt (8050F4A0 only called to unregister), so the un-mute comes from polling.
* Model now fills the decoder's frame-info buffer (+0x00/+0x14 counters, +0x2B) and the sequence-header buffer (pointer 806D8538,
  a D0000000 MIU1 alias: +4 width 720, +8 height 576, +0x10 frame-rate code 3, +0x20/21 aspect 4:3). Verified: the driver's copy at
  806D8560 now holds 720x576 -> the TV reads the picture size. Status still 1: the clearing condition is not found yet.
* Ruled out: decoder IRQ, counters, signal-quality readings, SDT running status, scan-flag clear (803FF83C).
* Next: find what clears status 1 after the size is known (candidates 804D4474, 804D9368, 80451478; watch with MANTA_WATCH_RAM).

## 2026-11-11: DTV picture shown
Three gates were missing (all EXPLORATORY answers for hardware the emulator does not run):
* Free-to-air services: 80475B74 needs audio GetInfo(0) = audio reg 0x112E58 (1F225CB0) bits 1:0 != 0 ("audio decoding"); otherwise
  screen status 1 = NO SIGNAL. Answered while a multiplex is locked and the video decoder plays. (SDT running_status 4 is correct.)
* Snapshots did not keep the PLL tuner frame, so every checkpoint test ran untuned: new optional sections `pll-tuner` and `mvd`.
* Picture info: for decoder type 0x10 the driver (805106B0) reads sequence-buffer +0x28 as the MPEG-2 frame_rate_code (table 8062E788,
  3 = 25000). With it 803E7674 accepts 720x576@25, the video state machine (806B9004) goes to 1 and the firmware unmutes.
Note: `lui 0x806E; -0x7BBC` = 0x806D8444 (decoder active flag), not 0x806E8444.

## 2026-11-11: real MPEG-2 video (EXPLORATORY MVD output model)
The picture on a DTV channel is now decoded from the stream. `src/video/mpeg2_video.*` takes every packet that reaches the emulated TS
input (TspTransport::arrivalObserver, also packets the busy section window drops) whose PID the ORIGINAL firmware has programmed into a
TSP PID filter slot with destination field bits 23:22 = 01 (observed: 01 for the PMT video PID, 10 for audio, 00 PCR/idle; bit 21 =
section output), reassembles PES and decodes it with libmpeg2 0.5.1 (third_party/libmpeg2, GPL-2.0-or-later). Pictures are shown at the
stream's frame rate on the virtual 312 MHz clock (decode on demand); a full input buffer (2048 packets) refuses input until the next
sequence header, so only whole groups of pictures reach the decoder. Until the first picture the DTV picture is black (no stand-in).
Not modelled: the decoder RISC, PTS/PCR timing, audio (the "audio decoding" status is still answered by the model).
Example: configs/dtv/example-mux.json with example-clip.ts (6 s Mandelbrot zoom, MPEG-2 1 Mbit/s); the live page's DTV tab takes a .ts clip.
Snapshots: the TS file, the packet period and the TSP divider are not part of the configuration fingerprint; a different TS file
restarts the input at its first packet.

## 2026-12-11: DTV sound (EXPLORATORY MAD output model)
`--exploratory-dtv-audio` (needs `--exploratory-dtv-demod`): `src/audio/mpeg_audio.*` takes every TS packet whose PID the ORIGINAL firmware has
programmed into a TSP PID filter slot with destination bits 23:21 = `100` (audio decoder; observed after selecting DTV from the site save state:
slot 29 `a49f8101` = PID 0x101, next to slot 30 `a45f8100` = video PID 0x100, `MANTA_TSP_FILTER_LOG=1`), reassembles PES (stream id 0xC0..0xDF)
and decodes MPEG-1/2 Layer I/II/III with minimp3 (third_party/minimp3, CC0). PCM is released on the virtual 312 MHz clock, resampled to 48 kHz
stereo, and goes to the host sound device (desktop window), the page (browser, `manta_audio_read`) and/or `--audio-wav FILE`. Not modelled: the
audio DSP itself, sound mode/AVL, PTS/PCR sync (firmware volume and mute came later with `--exploratory-output-gain`, [audio-dsp-core.md](audio-dsp-core.md)). The model answers nothing to the guest (fingerprint-neutral output option).
Input policy as for video: a full queue (384 packets, ~3 s at 192 kbit/s) refuses input and resumes at the next PES start once half has played.
The example clip (configs/dtv/example-clip.ts, site/live/files/dtv-clip.ts) had a silent MP2 track; it now carries an original 6 s synthesized
arpeggio (MP2 128 kbit/s, video packets unchanged) and example-mux.ts / site dtv.ts were rebuilt with tools/make_dtv_ts.py.

