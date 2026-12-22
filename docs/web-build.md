# The MStar firmware in the browser (WebAssembly)

The showcase's **Live firmware** mode runs the original, unmodified MStar LCD4214 firmware in the visitor's browser. Nothing is recreated in JavaScript:
the page runs the same machine as the desktop control centre.

## What runs
- `native/gen/*.cpp`: the firmware, statically recompiled from MIPS to C++ (see the native port docs; differential test 567,901 trials, 0 mismatches).
- The emulator's machine model (`src/`): RIU peripherals, GE/GOP graphics, timers, interrupts, flash, the co-processor models, the snapshot loader.
- `native/linux/uclite.cpp` ("Unicorn-lite"): register and memory store only; no CPU emulator is linked (the firmware executes as compiled code).
- `native/runtime/native_runner.cpp`: the takeover from the save state is shared with the desktop build (`nativeTakeover`); with `-DMANTA_WEB`
  `main()` hands the machine to `webStart()` and the page drives it with `manta_step(n)` (resumes `run_guest` for about n guest instructions),
  `manta_key(function)` (virtual remote: `raw=0xNN` bytes through the emulated PM IR FIFO) and `manta_frame_*` (latest GOP preview frame as RGBA,
  composed exactly like the desktop presenter).

## Build
```
python native/web/build.py            # Emscripten SDK in work/dl/emsdk; output work/web/manta.js + manta.wasm (~41 MB)
python native/web/make_site_config.py work/web work/checkpoints/atv-boot.snap   # fills site/live/
node native/web/node_test.mjs work/web ARGS.json SNAPSHOT FIRMWARE OUTPREFIX     # headless check (speed, MENU frame)
```
Linux (2026-12-11): the Emscripten SDK binaries (`wasm-binaries.tar.xz` of a release, here 7.0.5) unpacked as `work/dl/emsdk/upstream` with a
`work/dl/emsdk/.emscripten` (LLVM_ROOT, BINARYEN_ROOT, NODE_JS) work with the same `build.py`; `native/gen` comes from `tools/firmware_extract.py`
+ `native/tools/mips_recomp.py` + `native/tools/gen_boot.py`, and the Unicorn headers from `third_party/unicorn-2.1.4-manta-source.zip` (`include/`).

Sound: with `--exploratory-dtv-audio` in the profile the worker drains `manta_audio_read` (48 kHz stereo int16) after every slice and posts
`{type:'audio'}` to the page while the page's Sound button is on; the page schedules the blocks with Web Audio. While sound flows the worker keeps
the emulator at most ~0.35 s ahead of the wall clock; when it is slower than real time the page plays silence in the gaps.

DTV tab, own content: a picture, a video (anything ffmpeg reads: mp4, webm, mov…) and/or a sound file are converted in the browser to the clip format
the DTV input expects (MPEG-2 720x576@25 ~1.2 Mbit/s + MP2 128 kbit/s in MPEG-TS, PIDs 0x100/0x101, at most 60 s; a picture alone lasts 10 s, a
picture with sound lasts as long as the sound) by `site/live/dtvconvert.js`, a worker running ffmpeg.wasm (`@ffmpeg/core` 0.12.10, single-thread,
loaded from jsDelivr on first use, ~32 MB). Host-side preparation of the aerial content only; nothing is uploaded. Checked 2026-12-11 in headless
Chromium (PNG + MP3: 4.5 s, H.264/AAC MP4: 3 s) and end to end on the native build (firmware shows the picture, DTV audio decodes, 0 errors).

Single-threaded on purpose: GitHub Pages cannot send the COOP/COEP headers that wasm threads need. The page runs the module in a Web Worker
(`site/live/worker.js`) in 25 ms slices and posts new frames to the page. C++ exceptions are native wasm exceptions (`-fwasm-exceptions`).

## Configuration
`site/live/config.json` holds the control-centre live profile (`frontend/emulator_session.py`, `build_command(..., 'live')`) with host paths remapped
into the wasm file system. The policy files keep their exact relative paths, because those are part of the save state's configuration fingerprint.
No input signal: the profile's generated PAL test signal is replaced by the absent-input options (`analog_input = none`, the default), and the save state is
the NO SIGNAL checkpoint `no-signal-ready-v2.snap`; the background follows the guest's own Blue Screen setting (`--exploratory-video-plane setting`).
`--exploratory-menu-no-autoexit` is no longer in the profile (menus close as the firmware decides). The firmware image is copied from `firmware/` by the Pages workflow at deploy; the
save state `site/live/state.snap` is committed.

## Profile since 1.5.0 (2026-12-22)
Added: standby and wake (`--exploratory-pm51-standby`), DTV recording (`--exploratory-bdma-kseg-addr --exploratory-tsp-pvr`), mp3 files
(`--exploratory-file-audio`), source sound and firmware volume (`--exploratory-output-gain`).

Not added: the USB player's coprocessor options, so photos, movies and recordings do not play here. With them live DTV ran at ~8 M/s instead of ~23 M/s
(node, same host). Recording needs a bigger stick than the page's 128 MB limit: the firmware answers "No Disk Space". The page has controls for the USB,
HDMI, antenna and DTV inputs only; the engine also knows YPbPr, VGA and the line inputs.

## Measured

Teletext update (2026-11-05): the live profile explicitly enables
`--exploratory-gop-palette-dma` and `--exploratory-gop-indexed-preview` alongside
the existing I8/gradient/full-height hypotheses. Original firmware renders the
station's page100 text; see `docs/atv-teletext-model.md` for model limits.
`native/web/node_teletext_test.mjs` verifies the actual WASM and virtual-remote
path. Worker JS/WASM requests use config content versions to refresh cached
code after deployment. TV channel-name storage is still unverified.
Node 24 (Windows, other emulator runs in parallel): 17–43 M guest instructions/s, the same order as the native desktop build. In the browser pane:
about 17 M/s; MENU and the arrows produce the same frames as the desktop build.
