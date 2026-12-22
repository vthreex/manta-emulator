# REC to a USB stick (original firmware PVR)

Status: **partly works, EXPLORATORY.** Pressing REC on a DTV channel makes the original, unmodified firmware create its own recording file on the
virtual stick and keep writing the emulated broadcast into it. The file is a real transport stream that ffmpeg decodes. Since
2026-12-22 the firmware's own media player also plays it back (last section). Timeshift was not tried. The recording options are on in the desktop, browser
and Android profiles since 1.5.0, but only the desktop has a stick big enough to record to.

## How to run it

```sh
# live profile from the NO SIGNAL snapshot, plus:
--exploratory-bdma-kseg-addr --exploratory-tsp-pvr
--ir-script 1301000000:usb-insert=STICK_FOLDER,1310000000:raw=0x41,1324000000:raw=0x0b,...(UP x5),1394000000:raw=0x0d,1790000000:raw=0x53,2100000000:usb-eject
```

* The stick must be large enough: a 256 MiB stick gets the firmware's own "Warning! No Disk Space. Stop Recording." popup. A folder stick is 2 GiB;
  an image from `tools/make_pendrive_image.py --size-mib 1024 --cluster-kib 4` also works.
* Press REC (raw `0x53`) after the channel banner has closed (1790 M dispatches in the script above; at 1705 M the banner swallows it).
* On `usb-eject`, or at the end of the run, `_MSTPVR/<date>_<time>_[<service>]_[<event>].ts` is copied into the stick folder
  (or `--exploratory-usb-export DIR`), see [usb-pendrive](usb-pendrive.md).

## What the firmware does (evidence)

* On stick insert it creates `/_MSTPVR`. The REC key path `804a7198/804a7430` checks the disk (`803d40f0` returns 2 with a stick; without one the
  firmware shows "Disk not ready", OSD 0x14), then `804a5ffc` builds the file name and `804a537c` starts the recorder.
* Recorder setup programs the TSP PVR registers through its HAL (T3-family layout, kogan-tv-gpl `mhal_tsp_reg.h`): ping-pong buffers
  `[0x3613000, 0x36EB000)` and `[0x36EB000, 0x37C3000)` (head/tail at `0x1f202b40/44`, `0x1f202b50/54`, `0x1f202a04/08`, `0x1f202a14/18`, 8-byte units),
  `reg15b4` PINGPONG + PVR_PID, then PVR enable (`805d6d84`, Hw_Config4 `|= 0xa`) and a FLUSH pulse (`805d6f04`).
* PID filter slots 32..40 carry the recorded PIDs (PAT, NIT, SDT, EIT, TDT, PMT, video, audio), all with bit 26 (`TSP_PIDFLT_PVR_ENABLE`).
* The recorder loop `80408bd4` reads the write pointer (`MApi_DMX_Pvr_WriteGet` -> `805d6ee0`, `0x1f202b58/5c`), checks for overrun, writes
  [read pointer, write pointer) to the file and checks that byte 4 of every 6144-byte block is `0x47` (`80408f68`). A missing sync byte returns `0x2d`
  and the state machine (`8048eaa8` -> `8040a004`) stops and restarts PVR. So the buffer holds **192-byte units: a 4-byte header and the packet.**
* Before REC can reach the recorder, the PVR set-up copies section payloads (184 bytes) with BDMA mode `0x3030` from a KSEG1 source (`0xa3402354`)
  to a physical destination. The strict BDMA model stopped the run there; earlier attempts therefore ended after 393,216 bytes of stale buffer.

## What the emulator adds (all opt-in, EXPLORATORY)

* `--exploratory-bdma-kseg-addr` (needs `--exploratory-bdma-mem-copy`): a KSEG0/KSEG1 source or destination of a `0x3030` copy decodes to its low 29 bits.
  Hypothesis, unverified. Summary: `exploratory_bdma_kseg_addr`, `bdma_kseg_copies`.
* `--exploratory-tsp-pvr` (needs `--exploratory-dtv-demod --candidate-tsp-packets`), `Riu::pvrRecord`: while Hw_Config4 bit 1 is set, every input packet
  whose PID is in a filter slot with bit 26 (or every packet with PVR_ALL) is written to the ping-pong buffer as a 192-byte unit; the write pointer
  register follows. FLUSH (seen at the register write) and a fresh enable restart at the head.
  Unverified parts: the 4-byte header is the arrival time in 90 kHz ticks of the virtual 312 MHz clock, little-endian (real source and byte order unknown);
  PVR_ALL, never written by the firmware, is assumed to reset to 0 (counted in `packets_with_pvr_all_assumed_reset_0`); buffer-ready interrupts are not raised
  (the firmware polls). Anything else (undefined buffers, unknown mode bits, a buffer outside guest RAM) is refused and reported (`last_refusal`).
  Summary: `exploratory_tsp_pvr` with `enables`, `flushes`, `packets_recorded`, `bytes`, `buffer_switches`, `refused`, `write_address`.
* No state in snapshots: a snapshot taken during a recording resumes with the engine restarting at the buffer head on its next packet.

## Results (2026-12-20, native engine)

* Live packet pace (12,000 cycles per packet, about 15x the fixture's real rate): one enable, 208,934 packets recorded, 40.5 MB file, every unit has its
  sync byte at offset 4; ffmpeg finds program 1 "Emu News" (MPEG-2 720x576 video, MP2 audio) and decodes 5,939 video frames. The 44 continuity gaps are
  packets the one-slot TSP input dropped, not the recorder.
* Real-time pace (`--exploratory-tsp-packet-cycles 179237`, the 2.6 Mbit/s fixture on the 312 MHz clock): 13,970 packets in 360 M dispatches, 396 frames decode.
* Evidence: [evidence/pvr-record](../evidence/pvr-record/) (summary extract, ffprobe output, a decoded frame).

## Open

* Timeshift: not tried.
* The REC OSD/stop flow while recording, and recording a second time in the same run: not checked.
* The real PVR timestamp source and byte order, the reset values of PVR_ALL / TS_HEADER / ENDIAN, and the PVR interrupts.

## Playing a recording from USB (2026-12-22, EXPLORATORY)

Needs `--exploratory-copro-media --exploratory-copro-realtime` (plus the usual coprocessor flags). The original player on the coprocessor reads the
file, feeds it through the TSP file input (`src/peripherals/tsp_filein.hpp`) and drives the MPEG-2 decoder model (`src/peripherals/mvd_copro.hpp`).

- Works in test runs: a REC file plays full screen with picture and sound (587 pictures, 0 decode errors, 0 lost blocks, 0 sound gaps); a plain
  MPEG-2 `.ts` plays; at the end of the file the player reports "finished" and the TV starts it again, as it does for mp4.
- The "Unsupported File" at the end came from unanswered questions: file-input queue count (`0x2AFC`), decoder status (`0x34`), flush (`0x7A`),
  buffers empty (frame info `+0x50` bit 3), first picture shown (sequence info `+0x15`), TSP FIFO empty (`0x2AC8`, the shutdown hang).
- Assumptions: file-input rate 216 Mbit/s, decoder status values, FIFOs always empty.
- Live DTV was checked afterwards for 1.5.0 and needed a fix (usb-movie.md, last section). Not checked: pause and the stop key. About 41 decode errors per pass on a truncated recording.
