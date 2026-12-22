# Status (2026-12-22, v1.5.0)

What the emulator does today with the **original, unmodified firmware**. Every row says how the result is obtained:

- **real**: the original firmware does the work on emulated hardware.
- **exploratory**: a labelled, opt-in model answers for hardware that is not emulated.
- **missing**: not done.
- **unverified**: present in the tree or built externally, but not verified end-to-end.

Older status pages and session logs live in [history/](history/). [README.md](README.md) lists every page in this folder.

---

## MStar MSD309 (Manta LCD4214)

*(Rows without a date come from the 2026-11-12 verified baseline. Later rows carry the date they were checked.)*

**Which front end has what (1.5.0).** Desktop: everything below. Browser: no USB photos, movies or recordings, and only the USB, HDMI, antenna and DTV
inputs have controls. Android: all signal inputs, but the app has no way to plug in a USB stick, so nothing that needs one can be used there.

| Area | State | How | Notes |
|---|---|---|---|
| Boot from reset vector to NO SIGNAL screen | works | real | Recompiled native engine: desktop ~50 s, web ~90 s ([native-cold-boot](native-cold-boot.md)) |
| Save states | works | real | Load in ~1 s; full-machine, checksummed ([save-state](save-state.md)) |
| Menus, source list, INFO, factory/hotel/lock menus | works | real | Drawn by the firmware's own ZUI through emulated GE/GOP. Factory Setting also opens from the Input Source window with SOURCE 2 5 8 0 (2026-12-12; needs the EXPLORATORY `--exploratory-ge-pitch-wrap`, before that it stopped the emulator, see [factory-menu](factory-menu.md)) |
| Remote | works | real IR path | Key map with the evidence per key: [ir-key-semantics](ir-key-semantics.md). Candidates: L/R, REC, RECALL. No code found: ZOOM, REVEAL, HOLD, RADIO, REPEAT |
| Side-panel buttons (MENU, SOURCE, CH+/-, VOL+/-) | works | real keypad driver + exploratory ladder voltage | `PANEL_*` keys hold SAR channel 0/1 inside the level the stock keypad table gives (`804F1574`, thresholds `80625460`, codes `80625450` = the IR codes); 8 M-dispatch hold = one step. Side strip in the Qt app, Android and the web live build. No POWER on the keypad (not modelled). Verified 2026-12-13 from the live save state ([front-panel-keys](front-panel-keys.md), [evidence/front-panel](../evidence/front-panel/)) |
| USB pendrive: media player browsing, SW update to "Success." | works | real driver, exploratory USB device | [usb-pendrive](usb-pendrive.md). Image file or host folder (2 GiB sparse stick), hot plug, `usb-eject`, new guest files exported to the host. Photos, music, movies and recordings: rows below |
| USB photos (PHOTO tab) | works for baseline JPEG | real decoder program in the coprocessor image, exploratory JPEG block (`--exploratory-copro-jpd` with the other `--exploratory-copro*` options) | Thumbnails, full screen and slideshow, 4:2:0 / 4:2:2 / 4:4:4 up to phone size (checked 2026-12-21). Progressive JPEGs do not open. Desktop only ([usb-pendrive](usb-pendrive.md)) |
| USB movies (MOVIE tab) | works for H.264 + AAC/MP3 | real player in the coprocessor image, exploratory decoders (`--exploratory-copro-media --exploratory-file-audio`) | mp4 and avi with picture, sound, pause, 2x forward, end of file. MPEG-2 `.ts` files play too. Interlaced/10-bit H.264, Xvid and AC-3 are not decoded. Desktop only: the browser profile leaves the coprocessor off because live DTV drops from ~23 to ~8 M/s with it ([usb-movie](usb-movie.md)) |
| HDMI input (still picture) | works | exploratory signal | Firmware detects/names the mode and unmutes; picture passes through firmware colour matrix ([hdmi-input-model](hdmi-input-model.md)) |
| YPbPr / VGA input (still picture) | works | exploratory signal | `ypbpr-signal=` / `vga-signal=`; firmware names the mode (YPBPR 1080p@60Hz, VGA 1024x768@60Hz); VGA "Auto Adjusting..." finishes (exploratory ADC auto-phase handshake, 1.2.1) ([analog-input-model](analog-input-model.md)) |
| 3D (SBS / TB from HDMI) | works | exploratory | Key raw `0x00`; 50/50 eye mix (assumed passive panel) |
| ATV: tuner, search, fine tune, picture, interference | works | exploratory tuner + station model | [atv-tuner-model](atv-tuner-model.md) |
| ATV teletext | partly | exploratory VBI feed, real decoder | TEXT shows page 100 (generated or from a `.ttx`/`.t42` file) drawn by the firmware. Reviewed 2026-12-20 against the original decoder path (slot layout, ring reader, 8/30 initial page and NI pinned by `tools/teletext_layout_proof.py`); fixed snapshot resume of the feed and removed the `MANTA_TTX_OFF/REV` knobs. Slicer rate, write-index convention and GE/GOP pixels remain hypotheses ([atv-teletext-model](atv-teletext-model.md)) |
| DTV: lock, scan, channel names, now/next EPG, clock | works | real firmware + exploratory demod/TS input | [dtv-demod-model](dtv-demod-model.md) |
| DTV video | works | real routing + exploratory MPEG-2 decode (`libmpeg2`) | Firmware PID filter selects stream; displayed at stream frame rate; black until first picture |
| Sound: DTV | works | real routing + exploratory MP2 decode (`--exploratory-dtv-audio`, minimp3) | The audio PID the firmware routes to its audio decoder (TSP filter destination `10`) is decoded on the host and played (desktop: waveOut/ALSA; browser: Web Audio behind the page's Sound button) or written with `--audio-wav`. Firmware volume and mute are applied with `--exploratory-output-gain` (v1.4.0, the firmware's own speaker register writes through an inferred 1 dB/step law, [audio-dsp-core](audio-dsp-core.md)); sound mode/AVL are not. The audio DSP core exists as an opt-in (`--exploratory-audio-dsp`, SE program boots and runs; no PCM goes through it). Like the video, the aerial delivers the looping clip faster than real time, so sound plays in runs with occasional jumps. Verified 2026-12-11: native (782 MP2 frames, 0 errors, [evidence/dtv-audio](../evidence/dtv-audio/)) and headless Chromium (live page, ~26 s of sound scheduled in 30 s) |
| Sound: ATV / AV / S-Video / SCART / YPbPr / VGA | works (ATV; AV1/AV2/S-Video/SCART with `line-signal=`; YPbPr/VGA with `ypbpr-signal=` / `vga-signal=`) | real source selection + mute, host sound (`--exploratory-source-sound`, `source-sound=SRC[=FILE|tone]`) | A WAV/MP3 file or a 1 kHz tone per source plays while the firmware routes that source to its audio input mux (`1F2258D0`) and has its speaker unmuted (`1F225B18` bit 7: MUTE key, NO SIGNAL). Firmware volume applied with `--exploratory-output-gain` (v1.4.0). Verified 2026-12-12 on the host: ATV station plays, stops on MUTE, resumes on MUTE ([evidence/source-sound](../evidence/source-sound/), [docs/source-sound-model.md](source-sound-model.md)). Line inputs are identified correctly; they are heard once a signal model removes NO SIGNAL and the firmware unmutes |
| Sound: HDMI1 / HDMI2 | works (DVI source) | real port select + mute, host sound (`source-sound=hdmi1|hdmi2=FILE|tone`) | The firmware treats the generated signal as DVI and routes the analog audio input (0xAA); real HDMI mode not modelled ([hdmi-input-model](hdmi-input-model.md)) |
| Sound: USB (MUSIC tab) | works for mp3 | real player and file copy, exploratory decoder (`--exploratory-file-audio`, minimp3) | Play, pause, stop, FF/FB, Next, Repeat All, timer, volume and mute. WAV/WMA are silent, .aac files were not retried since the AAC decoder was added. The browser profile passes the option since 1.5.0, but playback there has not been checked ([file-audio-model](file-audio-model.md)) |
| AV1 / AV2 / S-Video / SCART inputs (still picture) | works | exploratory signal (`line-signal=`) | Connector chosen from the firmware's own mux writes; NO SIGNAL drops, picture shows, MENU works ([line-input-model](line-input-model.md)) |
| POWER / standby | works (EXPLORATORY wake) | real firmware standby path + opt-in PM51 handshake model (`--exploratory-pm51-standby`) | POWER runs the firmware's own standby routine: it hands off to the PM51 (writes 1, 0, 0x10 to `1F001CA5`, prints `Wait for PM51 standby`) and polls `1F001C48` for 2. The PM51 standby program is still not emulated, so the opt-in model answers 2 (`PM51 run ok`), blacks the panel and ignores keys; POWER in standby is treated as the whole-chip reset a wake amounts to, and every front-end boots the TV again keeping the flash it wrote (browser/Android: cold boot or the user's last boot mode; Windows app: restart). Verified 2026-12-20 natively from DTV: POWER, handshake, POWER, reset |
| Preset image (`firmware/manta-lcd4214-preset.bin`) | works | real firmware-written database | Stock code + the database the firmware saved after its own Auto Tuning and Blue Screen Off: cold boot lands on ATV 55.25 MHz with picture, no scan; no antenna -> black NO SIGNAL ([firmware-preset](firmware-preset.md), 2026-12-12). Original-image snapshots do not load with it |
| REC / timeshift | partly | original PVR, exploratory TSP PVR engine | [pvr-record](pvr-record.md): REC on DTV writes `_MSTPVR/*.ts` (decodable TS) with `--exploratory-bdma-kseg-addr --exploratory-tsp-pvr`, on in every profile since 1.5.0. It needs a big stick: the browser's is at most 128 MB and the firmware refused a 256 MiB one ("No Disk Space"). Recordings play back in the TV's media player on the desktop (2026-12-22). Timeshift: not tried |
| GE stretch filter, alpha, dither | partly | exploratory | Pixels not verified against a real set |

### Browser build (`site/`)
`site/live/` runs the recompiled MStar engine as WebAssembly from a save state with tabbed inputs (USB, HDMI, Antenna, DTV). Native desktop speed on DTV was measured at ~23 M instructions/s (2026-11-12); browser ~half that.
Rebuilt 2026-12-11 from current master (fast-MMIO, fast poll-loop runtime) with Emscripten 7.0.5 on Linux, plus DTV sound: same node test from the site save state, NO SIGNAL idle 22 -> 35 M/s, DTV playback ~21 s -> ~16 s for the same 400 M dispatches; headless Chromium NO SIGNAL 23 -> ~29 M/s. Note: remote keys clicked in *headless* Chromium did not reach the firmware with either the old or the new build (looks like a test-harness limitation; check by hand in a real browser).

Rebuilt 2026-12-12 (DTV speed): same node test, steady DTV playback ~19.5 -> ~26 M/s (real time needs ~19 M/s for 25 fps), NO SIGNAL idle unchanged (~37-40 M/s); native DTV ~18% faster with identical decoded output. Changes are host-side only: TSP filter-table bytes live in a dense page instead of an ordered map, unchanged GOP OSD layers are not recomposed for every video picture (checked bit-identical over 255 composes / 100 video frames), and the DTV picture is scaled with per-row/column tables (same arithmetic). Generated runs now yield at loop back edges (fixes the POWER freeze, see the POWER row); the wasm grew 38.1 -> 40.5 MB from that check.

Rebuilt 2026-12-22 for 1.5.0 (POWER wake-up, REC options, mp3 option). Steady DTV with sound measured ~23-24 M/s in node. With the coprocessor options it ran at ~8 M/s, so the profile leaves them out: USB photos, movies and recordings do not play in the browser.

### Windows app (installer + auto-update)
Added 2026-12-12: releases carry one Windows file, `MantaEmulator-Setup-v<VERSION>.exe` (Inno Setup, per-user, no admin; Qt control centre built with PyInstaller, `bin/` emulator executables incl. the native engine, the firmware images from `firmware/`, of which the LCD4214 preset image is the default; it cold-boots, no save state is bundled). Installed, the app checks GitHub Releases on start-up and offers to update; it downloads the new setup, checks GitHub's SHA-256 asset digest, installs silently and starts again (`frontend/updater.py`, `tools/windows/`). Verified in CI (windows-latest): silent install, app starts and keeps running 15 s offscreen, silent re-install over it, uninstall. The update download/digest check was verified against the live GitHub API from Linux; several installer releases exist by now (1.1.0 to 1.5.0), but no full click-through update on a real desktop is recorded here, so that stays **unverified**.

### Android app (`android/`)
Added 2026-12-12 ([android-app](android-app.md)): the browser build's step-wise session compiled natively for arm64 with the NDK (`libmanta.so`, same sources and live profile, `-DMANTA_WEB -DMANTA_ANDROID`), Material 3 UI with the evidence-labelled remote, EXPLORATORY HDMI 1/2, AV, S-Video, SCART, YPbPr, VGA, ATV and DTV inputs, sound, optional ADB/root clock tweaks. **unverified on a phone**: the APK builds, and the same embedding built for the host resumes the live save state (~54 M/s, MENU opens the firmware's Picture menu) and cold-boots to NO SIGNAL in 1.2 G instructions (~115 M/s on the build machine). No ARM device was available in that session, and no phone measurements have been recorded since.
Since 1.5.0 the app's profile also passes the USB coprocessor options, but the app has no control to plug in a stick, so they only cost speed: the browser engine, the same code, ran live DTV at about a third of its speed with them. Not measured on a phone.

### Blaupunkt TP.MSD309.BP85 (OKbin)
An exploratory board preset exists in `frontend/emulator_session.py` (`work/checkpoints/okbin-nosignal.snap`, ADC keypad + IR SOURCE). The checkpoint is a local file and is not in the repository. The code, `configs/input/okbin-ir-keymap.tsv` and `evidence/blaupunkt/` are committed; the preset itself is **unverified**. Findings: [other-board-bringup](other-board-bringup.md).

---

## Sunplus SPHE8600 — Manta LED4202 (`CV9202H`)

*(Both Sunplus sections date from the 2026-12-01..04 sessions; the runner and the hypothesis files were last changed on 2026-12-11 and not re-tested here. `work/` paths are
local files that are not in the repository: a clone or the installed app falls back to `configs/sunplus/hyp-003-boot-kind-b.tsv`, which lacks the
`hyp-v2.tsv` fixes listed below.)*

Verified on `sunplus_run_v3.exe` (block-hook mode, `--cold-boot`, `--hyp work/sunplus-stv/hyp-v2.tsv`, firmware `Manta_en_country1.bin`).

| Area | State | How | Notes |
|---|---|---|---|
| Full cold boot from raw SPI flash reset | works | real CPU/ROM stages + exploratory `HW_HUFF_JR` (`0xBFFE3800`) + exploratory `hyp-v2.tsv` | Stage-1 `0x2f6c` (`18,796 B`) -> `HW_HUFF` 16-bit rotate-XOR CBC descrambler + RFC 1951 DEFLATE -> `355,328 B` stage-2 (`Go OS 2.110`, `main code correct`, `bootloader correct`) -> LZMA `mainSys` -> eCos + DirectFB 1.1.0 -> `1216x660` LUT8 OSD (`osd=04a17a00`, `clut=05cbf4b8`) |
| Clean boot without auto-opening Menu | works | exploratory (`hyp-v2.tsv`) | `0xBFFE83E0 = 0x000000ff` (SARADC keypad 3.3 V idle pull-up; `0x00` held front-panel MENU down on boot); `0xBFFE0000 = 0x00000002` (normal consumer boot; `0x1 == IOP[8]` previously triggered Factory Aging Mode at `0x8004bda4`) |
| Floating `SCART / No Signal` OSD box on cold boot | works | real firmware UI + exploratory MMIO (`hyp-v2.tsv`) | `0xBFFE8CE8 = 0x00000001` (TVD CVBS/SCART sync `(reg & 7) == 1` -> `NO_SIGNAL`); `0xBFFE02BC or 0x00004000` (GPIO 14 active-low front-panel key `0x1006` idle HIGH; `0` spammed 448 phantom keys resetting the No Signal timer `0x812e16b4`); `0xBFFF1270 = 0x0000003f` (standby SARADC ch2 idle). Pure cold boot (zero keys) fires `ATV_GLOBAL_EVENT_NO_SIGNAL` (`0x812e54fc`) + `0x3008` (`0x812e55e4`) and bounces `SCART / No Signal` (`PopMsg_OpenMenu` `0x812b0554`, 12 moves in 45k idles, `gpuKicks=161`) |
| Hardware Blue Screen background (`--bg-fn`) | works | exploratory hook on real firmware call | `--bg-fn 0x800502b8` hooks `SetBgColor(R, G, B)`, captures `(a0, a1, a2)`, sets `m.gpu.dirty = true`, and blends transparent OSD pixels over `(bgR, bgG, bgB)` in SHM and `--save-osd`. Verified `bg=(0,0,255)` on SCART, ATV, and HDMI 1 |
| Source switching (`SOURCE` menu, ATV, DTV, HDMI 1) | works | real firmware UI + exploratory MMIO | `0xBFFEA044 = 0x000000ff` (TPI H-period high byte non-zero) fixes the `divu` divide-by-zero trap at `0x80d58028` (`ra=0x80d921d8`) when switching to ATV. Verified: ATV -> `ATV / No Signal` on Blue Screen (`gpuKicks=197`), DTV -> `DTV / Database Empty`, HDMI 1 -> Blue Screen `(0,0,255)` |
| Menus, remote event injection (`--key-fn 0x80cee834`), persistent SPI NVRAM (`--nvram`) | works | real UI, exploratory GPU FIFO + key injection | See [sunplus-sphe8600-architecture](sunplus-sphe8600-architecture.md) and [sunplus-boot-and-gpu-notes](sunplus-boot-and-gpu-notes.md) |
| Factory menu macro (`--factory-fn 0x8004fab0`, `SOURCE 2 5 8 0`) | unverified | exploratory | Present in `tools/sunplus_run.cpp` and `frontend/emulator_session.py` (added after Dec 4); not tested |
| Fast-mode cold boot (`sunplus_run_v4.exe` / `--hle-udelay`) | unverified | exploratory | See Work in Progress below |
| Boot logo in Control Centre | exploratory | host JPEG extract | `sunplus_extract_boot_logo()` extracts the embedded JPEG from SPI flash; guest hardware JPEG decode is not emulated |
| Video/signal inputs, audio, USB/media playback | missing | no models | Inputs show Blue Screen / No Signal or Database Empty |

---

## Sunplus SPHE8600 — Shivaki STV-24LED14 (`CV9202`)

Verified on `sunplus_run_v3.exe` (block-hook mode, `--cold-boot`, `--hyp work/sunplus-stv/hyp-v2.tsv`, firmware `STV-24LED14.BIN`).

| Area | State | How | Notes |
|---|---|---|---|
| Full cold boot from raw SPI flash reset | works | real ROM stages + exploratory `HW_HUFF_JR` + `hyp-v2.tsv` | Stage-1 `0x302c` (`18,796 B`) -> `353,280 B` stage-2 -> LZMA `mainSys` -> DirectFB 1.1.0 -> `1216x660` LUT8 OSD (`osd=04a7aa00`, `clut=05b217b0`, `gpuKicks=187`) |
| Floating `SCART / Нет сигнала` OSD box on cold boot | works | real firmware UI + exploratory MMIO | Verified on pure cold boot with zero injected keys; `bg=(0,0,0)` matches Shivaki's Blue Screen=Off default |
| `--bg-fn` hook & remote keys | partly / unverified | exploratory | Wired in `frontend/emulator_session.py`: `--key-fn 0x80d42c34`, `--bg-fn 0x80050dec`, `--clut-addr 0x85b217b0`, `--state-follow 0x80dd80e4:0xBFFE1DB0 --state-default 1`. `SOURCE` menu verified; Blue Screen toggle and ATV/DTV/HDMI switches not re-tested |
| Fast-mode cold boot (`sunplus_run_v4.exe` / `--hle-udelay`) | unverified | exploratory | `--hle-udelay 0x8007d0e0 --hle-udelay 0x80181bdc` wired in `frontend/emulator_session.py`; not verified |

---

## `--bg-fn` `SetBgColor` Hook & Blue Screen / Source Switching Summary

- **Mechanism (`tools/sunplus_run.cpp`):** `--bg-fn HEX` hooks the firmware's `SetBgColor(R, G, B)` entry point, reads `a0` (R), `a1` (G), `a2` (B), updates `m.bgR/bgG/bgB`, and sets `m.gpu.dirty = true`. Both `publishShm()` (live Control Centre) and `--save-osd` composite transparent LUT8 OSD pixels over `(m.bgR, m.bgG, m.bgB)` instead of hardcoded dark grey `(16, 20, 28)`.
- **Board addresses (wired in `frontend/emulator_session.py`):**
  - Manta LED4202: `--bg-fn 0x800502b8` (note: this function writes RGB directly to guest RAM at `gp - 0x1ac7` = `0x8020abd9..0x8020abdb`)
  - Shivaki STV-24LED14: `--bg-fn 0x80050dec`
- **Required MMIO hypotheses (currently in out-of-repo `work/sunplus-stv/hyp-v2.tsv`, NOT yet synced to `configs/sunplus/hyp-003-boot-kind-b.tsv`):**
  - `0xBFFE83E0 0x000000ff` — SARADC keypad idle pull-up
  - `0xBFFE02BC or 0x00004000` — GPIO 14 front-panel key idle HIGH
  - `0xBFFF1270 0x0000003f` — standby SARADC ch2 idle pull-up
  - `0xBFFE8CE8 0x00000001` — TVD CVBS/SCART sync `NO_SIGNAL`
  - `0xBFFEA044 0x000000ff` — TPI H-period high byte (prevents ATV `divu` crash at `0x80d58028`)
  - `0xBFFE0000 0x00000002` — normal consumer boot (exits Factory Aging Mode)

---

## Work In Progress: `sunplus_run` Fast Mode / Idle-Loop Skip / v4 Speed Work

### Why `sunplus_run_v3.exe` was slow
1. Global `UC_HOOK_BLOCK` (`onBlock`) disabled Unicorn/QEMU TCG block chaining and invoked C++ on every basic block (~321M calls per 45k-idle Manta cold boot).
2. `--realtime-after 20000` slept `std::this_thread::sleep_for(milliseconds(2))` on every idle tick. On Windows (15.6 ms default timer quantum), each idle slept ~15.6 ms (~64 idles/s, ~10x slower than realtime once booted).

### What was changed in `tools/sunplus_run.cpp`
- Added `fastMode` (active whenever `--watch`, `--uart-in`, `--writes` are absent and `--max-blocks` is 0 or `>= 100e9`):
  - Skips global `UC_HOOK_BLOCK`.
  - Uses 1-address `UC_HOOK_CODE` hooks for `--bg-fn` and `--state-follow` (using a `sfReadsLeft = 8` counter in `regValue()` instead of `m.blocks - m.sfLast`).
  - Clears external IRQ lines immediately in `regValue()` when the ISR reads the pending register (`pendLeft`).
- Replaced per-idle `sleep_for(2ms)` with `steady_clock` wall-clock pacing (1,000 idles/s target, sleeping 1 ms only when >16 ms ahead) and `idles`-based key cadence (`keyGap`).
- Slice execution + `WAIT` detection:
  - Attempt 1 (`sliceInsns = 5,000,000`, `isAtWait()` checking only `*pc`): **hung >30 s** because Unicorn exits MIPS `WAIT` (`0x42000020` at `0x801ff588`) with `pc` at `WAIT + 4` (`0x801ff58c`), so `isAtWait()` was always false.
  - Attempt 2 (`sliceInsns = 0`, no `CP0_COUNT` ticking outside `WAIT`): **hung >25 s** because SPHE8600 early boot polls `CP0_COUNT` in `udelay()` busy-wait loops without `WAIT`.
  - Attempt 3 (current `tools/sunplus_run.cpp`): `sliceInsns = 10,000,000` with `isAtWait()` checking both `p` and `p - 4` for `0x42000020`.
- **Additional changes present on disk in `tools/sunplus_run.cpp` & `frontend/emulator_session.py` (Dec 4–6, unverified):**
  - `--hle-udelay` hooks (`0x8007bfb0`, `0x80181008` for Manta LED4202; `0x8007d0e0`, `0x80181bdc` for Shivaki STV-24LED14) that advance `CP0_COUNT` by `min(us, 10000) * udelayTicksPerUs` and return `0` immediately.
  - Spin-loop detector in the slice loop (`curPc` within ±8 bytes across slices switches to 2,000-insn slices with exponential `tickCount` warp) and `SUNPLUS_PROGRESS` / `SUNPLUS_TRACE` debug env vars.
  - `sunplus_runner()` in `frontend/emulator_session.py` now prefers `work/build-sunplus/sunplus_run_v4.exe`.

### Benchmark numbers so far
- **`sunplus_run_v3.exe` (global `UC_HOOK_BLOCK`, no `--realtime-after`):**
  - Manta LED4202 cold boot to 45k idles (`321M` blocks): ~25–30 s wall-clock headless.
  - Shivaki STV-24LED14 cold boot to 45k idles (`252M` blocks): ~20–25 s wall-clock headless.
  - Live Control Centre with `--realtime-after 20000`: post-boot speed throttled to ~64 idles/s by Windows' 15.6 ms sleep granularity.
- **`sunplus_run_v4.exe` (fast mode):** **No passing benchmark recorded yet** (attempts 1 & 2 timed out at 30 s and 25 s; attempt 3 + Dec 4–6 `--hle-udelay`/spin-detector build has not been benchmarked or verified).

### Exact next steps
1. Verify `work/build-sunplus/sunplus_run_v4.exe` matches current `tools/sunplus_run.cpp` (rebuild `sunplus_run` and restage if needed) and run a timed headless Manta LED4202 cold-boot benchmark (`--cold-boot`, `--max-idle 45000`, `--hyp work/sunplus-stv/hyp-v2.tsv`, `--bg-fn 0x800502b8`, `--hle-udelay 0x8007bfb0 --hle-udelay 0x80181008`, `--save-osd ...`). Confirm `uc=OK`, `bg=(0,0,255)`, `gpuKicks` ~161, and visible `SCART / No Signal` box, and record wall-clock seconds.
2. Run the same timed verification on Shivaki STV-24LED14 (`--bg-fn 0x80050dec`, `--hle-udelay 0x8007d0e0 --hle-udelay 0x80181bdc`) and verify interactive key latency in the Qt Control Centre.
3. If `sliceInsns = 10,000,000` (non-zero `count` in `uc_emu_start`) still prevents Unicorn TCG block chaining and leaves boot slow, test switching `sliceInsns` to `0` once `--hle-udelay` covers all `CP0_COUNT` busy-waits (or after `idles > 0`), and check whether replacing `--bg-fn`'s `UC_HOOK_CODE` with a direct RAM read (`0x8020abd9` on Manta) improves JIT speed.
4. Copy the verified `work/sunplus-stv/hyp-v2.tsv` fixes into a tracked file in `configs/sunplus/` and update `frontend/emulator_session.py` to use it as the default (instead of depending on out-of-repo `work/sunplus-stv/hyp-v2.tsv`).

---

## Tests & CI
- CI workflow (`.github/workflows/ci.yml`) builds `manta`, `sunplus_run`, and `core_tests` with Windows MinGW via `tools/bootstrap.ps1` and runs CTest on every pull request and on pushes to `master` that touch more than docs, evidence or the site. A docs-only merge builds and releases nothing.
- Releases: a push to `master` that changes `VERSION` builds the installer and the APK and publishes `v<VERSION>` (`release.yml`).
- `core_tests`: **4,573 checks passed** (2026-12-22, Linux, v1.5.0 code). They also pass in Windows CI.
- Python regression drivers in `tests/` require the original firmware images; no CI job runs them.

## Known structural debts
- `Msd309Machine` (`src/board/machine.cpp`) and the MMIO read dispatcher should be split by peripheral.
- `Options` and the hand-kept option sets in `src/main.cpp` should become a declarative registry.
- Both `src/input` and `src/inputs` exist.
- `firmware/` contains original vendor images (redistribution policy is an open owner decision).
- The Android profile passes USB coprocessor options the app cannot use yet (see the Android section).
