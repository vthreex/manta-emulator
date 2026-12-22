# Movies from USB (`--exploratory-copro-media`)

EXPLORATORY, opt-in, reported in the run summary under `exploratory_copro.media`. The original movie player (VDPlayer) runs unmodified in the
multimedia coprocessor image (resource 0x61); this option answers the hardware it drives. Movie sound also needs `--exploratory-file-audio`.
Use it with the coprocessor options of [usb-pendrive.md](usb-pendrive.md), including `--exploratory-copro-uart-pace --exploratory-copro-realtime`.

## What is real

Demuxing, codec choice, A/V sync, the player bar, pause, fast forward, stop, repeat, the end of a file and all messages are the firmware's own code.

## What is not

| Part | Stand-in | Code |
|---|---|---|
| H.264 decoder (HVD) and its firmware | OpenH264 behind the driver's register, mailbox and shared-memory protocol | `src/peripherals/hvd.hpp`, `src/video/h264_video.*` |
| MPEG-2 decoder (MVD) for .ts and recordings | libmpeg2 | `src/peripherals/mvd_copro.hpp` |
| Decoder DSP for movie sound | FAAD2 (AAC) or minimp3 (MPEG audio) | `src/audio/file_audio.*`, [file-audio-model.md](file-audio-model.md) |
| Search and copy engine (BDMA) | host copy/search | `src/peripherals/copro_media.hpp` |
| Picture on the panel | drawn in the display window the firmware programs | `movieSerial`/`moviePicture` in `src/board/machine.cpp` |

Nothing here was measured on a set. Every register and field the models use is read from the driver code; the evidence is in the code comments.

## Findings that made it work

- The coprocessor sees both DRAM banks. The player clears and fills buffers at 0x88100000.. (MIU1), which used to be missing: "Loading..." for ever.
- **Time unit.** The player sends HVD command 0x20206 with 2 and then handles picture times in ms: it sets the system clock to 90 x that time.
  ASSUMPTION: 0 = 90 kHz, every other value = ms.
- **System time clock.** TSP registers 420488 (low 32 bits) and 420490 (bit 32), reached through 2B20..2B38. `Riu::stc()` runs them at 90 kHz of the
  emulator's clock. With a clock that stood still the player waited for its sound. ASSUMPTION: the clock never stops; the player sets it again after a pause.
- **Sound feeding.** The DSP interrupt (hardware 61, OS vector 0x3D) also reaches the coprocessor (status 0x32B5 / mask 0x3295 bit 5). Its handler
  (image 0x108D8) fills the same ring as the MUSIC tab. The tag starts at 1 after each decoder reset, so the model forgets the old tag on reset (ASSUMPTION).
- **Idle cost.** Starting from a save state the logo is never decoded, so the coprocessor idle loop used to run at full length (400 M dispatches from
  the live state: 20.2 s, 8.5 s without coprocessor). With `--exploratory-copro-realtime` it is shortened there too (8.1 s, within the noise of the run
  without coprocessor). The skip covers only the firmware's delay loop (0x806EC) and never passes a tick of its timer. A first version did both and lost
  coprocessor time: the TV side stopped a movie after 16 to 18 s. Test with files longer than that.
- **Live TV.** With `--diagnostic-riu-zero-unknown-reads` the coprocessor read the GE queue status as 0 ("[GE] Wait command queue: n : 0, 10") and hung as
  soon as DTV started its other image. It now asks for the modelled bits only.

## Checked (native Linux engine, live save state, real remote keys)

mp4 H.264 High 1280x720 25 fps + AAC, 20 s: all 500 pictures, sound without gaps, pause and resume, FF 2x, ends by itself and repeats.
mp4 320x240 + AAC, avi 640x360 H.264 Main + MP3, mp4 without sound, and a 90 s mp4 640x360: play to the end. DTV still plays with the Android profile's options.
Pictures in `evidence/usb-movie/`.

## Limits

- H.264: progressive 8-bit 4:2:0 only (OpenH264). Interlaced, 10-bit, 4:2:2 and 4:4:4 are not decoded.
- Sound: AAC-LC/HE-AAC and MPEG audio. AC-3, DTS and WMA were not tried and are not decoded.
- Other video codecs (MPEG-4 ASP/Xvid, VC-1, MJPEG) have no model.
- A 4:3 file fills the 16:9 screen, because that is the display window the firmware programmed in these runs.
- The state of the decoders is not in save states: a state loaded in the middle of a movie does not continue it.
- Rewind, seeking by time and subtitles were not checked.
- Desktop only in 1.5.0. The browser profile leaves these options out for speed (next section). The Android profile has them, but the app cannot plug in a stick.

## Browser build and live DTV with the coprocessor (2026-12-22)

- The browser and Android builds use the recompiled CPU with a register store instead of Unicorn, so `--exploratory-copro-mips-irq` used to stop the run
  ("MIPS external interrupt lines require the Manta IRQ extension"). The recompiled CPU already reads the line state itself (`native_runner.cpp`,
  `c.ext_irq`), so `Engine::setIrqLines` is now a no-op in `MANTA_NATIVE_RUNNER` builds.
- With `--exploratory-copro-media`, live DTV (from the NO SIGNAL save state, SOURCE -> DTV) stopped after about 8 s: "TSP section DMA ring is outside the
  supported descriptor layout". The ring's read pointer arrived as the plain DRAM address (0x02f43020) while start/end/current use the 0x8xxxxxxx alias.
  Which CPU writes it is not established. The section DMA model now compares the read pointer under the same two-alias rule it already applies to every
  transfer (`tsp_section_dma.hpp`); other addresses still stop.
- Speed: with the coprocessor profile, live DTV in the browser build (node, same host) runs about 8 M dispatches/s against about 23 M/s without it,
  because the coprocessor code outside its delay loop runs 1:1 with the MIPS. The browser profile (`site/live/config.json`) therefore does not pass the
  coprocessor options yet (the Android profile does, with the same cost); it does pass `--exploratory-file-audio` and `--exploratory-source-sound`.
