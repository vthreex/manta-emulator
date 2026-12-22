# Manta TV Firmware Emulator — Agent Guide

Current state, verified features, and active work in progress live in [docs/STATUS.md](docs/STATUS.md). Older handoffs and session logs are archived in [docs/history/](docs/history/). `CLAUDE.md` only imports this file (`@AGENTS.md`), so edit `AGENTS.md` and both stay in sync.

## Project & Strict-by-Default Rule

This project boots the **original, unmodified firmware** of Manta and related televisions in software — primarily **MStar MSD309** (Manta LCD4214, plus exploratory Blaupunkt TP.MSD309.BP85) and **Sunplus SPHE8600** (Manta LED4202, Shivaki STV-24LED14) — so the TV's own OS and OSD render directly on emulated hardware without patching firmware or recreating UI in host code. The emulator is **strict by default**: unknown hardware stays unknown, invented hardware answers are never presented as real, and every hypothesis or unemulated-hardware model (e.g. DTV demodulator, `libmpeg2` / OpenH264 / FAAD2 / minimp3 decode, USB stick, Sunplus `--hyp` register tables) must be opt-in, explicitly labelled `EXPLORATORY` or `DIAGNOSTIC`, and reported in run summaries. Never replace working CPU engines or start a separate emulator.

## Repository Layout

- `src/` — Core MStar MSD309 emulator (`board/` machine & MMIO dispatch, `cpu/` Unicorn MIPS + OpenRISC + emu8051 VD/PM51 cores, `peripherals/` RIU/I2C/coprocessor, `video/` GE/GOP/scaler/`libmpeg2`/H.264, `audio/` DTV, source and file sound, gain stage and DSP core, `storage/` SPI flash and FAT32 USB sticks, `snapshot/` save states, `input/` & `inputs/`, `ui/` Win32 window & SHM frontend host, `main.cpp`).
- `native/` — Static MIPS-to-C++ recompiler and runtime for MStar LCD4214 (`native/tools/gen_boot.py` & `native/tools/mips_recomp.py` generate `native/gen/`, `runtime/` execution & pages, `linux/` Linux/X11/uclite port, `web/` Emscripten WebAssembly build).
- `android/` — Android app (Material 3, arm64): the web build's session compiled with the NDK; see [docs/android-app.md](docs/android-app.md).
- `tools/` — Standalone runners, probes, and analysis scripts, including `tools/sunplus_run.cpp` & `tools/sunplus_gpu.hpp` (Sunplus SPHE8600 runner), `tools/bootstrap.ps1` & `tools/build_unicorn.ps1` (Windows MinGW + patched Unicorn 2.1.4 setup), `tools/linux-build.sh` (the same on Linux), `tools/windows/` (installer), and hardware-specific probes.
- `frontend/` — PySide6 Qt Control Centre (`manta_control.py`, `emulator_session.py`, `remote_widget.py`, `usb_builder.py`, `run_manta_control.cmd`) supporting board switching, remote control, live SHM preview, and machine settings.
- `tests/` — Native C++ unit tests (`core_tests.cpp`, no firmware needed) and Python/Node regression drivers (most require firmware images).
- `docs/` — Reverse-engineering notes, register maps, architecture docs, protocol specs, [STATUS.md](docs/STATUS.md), and `history/`. [docs/README.md](docs/README.md) is the index: which pages are kept current and which are dated research logs.
- `site/` — Static GitHub Pages showcase and live WebAssembly firmware build (`site/live/`).
- `evidence/` — Validation JSON summaries, logs, and captured OSD frames per platform and session.
- `configs/`, `firmware/`, `third_party/` — Input keymaps, Sunplus hypothesis TSVs, frontend profiles, firmware images, and bundled third-party sources/patches (`libmpeg2`, `openh264`, `faad2`, `minimp3`, Unicorn IRQ/timer patches).

## Build & Test (Windows / MinGW + Ninja)

First-time setup (installs CMake/Ninja into `build/.deps`, builds patched Unicorn 2.1.4 into `build/.deps/engine`, configures CMake with MinGW `gcc`/`g++`, builds targets, and runs CTest):

```powershell
./tools/bootstrap.ps1 -Targets manta,sunplus_run,core_tests
```

To build `manta_native_full` as well, first generate `native/gen/tables.cpp` from the MStar firmware (if not already present):

```powershell
python native/tools/gen_boot.py
./tools/bootstrap.ps1 -Targets manta,manta_native_full,sunplus_run,core_tests
```

Incremental rebuilds after `build/` is configured (never relink while an emulator process holds the `.exe` open):

```powershell
ninja -C build manta manta_native_full sunplus_run core_tests
```

Build speed: if `ccache` is on `PATH`, `tools/bootstrap.ps1` and the Android Gradle build put it in front of the compilers automatically (`MANTA_NO_CCACHE=1` / `-PmantaCcache=false` turn it off), and `bootstrap.ps1` skips the pip tool install when the pinned set is already in `build/.deps`. CI shares its build steps through `.github/actions/mingw-build` and `.github/actions/build-apk`, which cache `build/.deps`, ccache and Gradle.

Run native unit tests (no firmware image needed):

```powershell
./build/core_tests.exe
ctest --test-dir build --output-on-failure
```

WebAssembly build (requires Emscripten `emcc` on `PATH` and `native/gen/`):

```powershell
python native/web/build.py
```

Copy the resulting `manta.js` and `manta.wasm` into `site/live/` and update `sizes`/`versions` (first 12 hex digits of SHA-256) in `site/live/config.json`.

## Running Headless & Starting the Qt Control Centre

### Qt Control Centre (all boards)

```powershell
python frontend/manta_control.py
# or on Windows:
frontend\run_manta_control.cmd
```

### MStar MSD309 — Manta LCD4214 (headless)

From a save state (native recompiled engine):

```powershell
./build/manta_native_full.exe --firmware firmware/manta-lcd4214-original.bin --native-cpu --load-state path/to/state.snap --headless --max-instructions 2000000000 --summary out.json
```

Cold boot from reset vector (native engine; omit `--native-cpu` and use `build/manta.exe` for the Unicorn interpreter):

```powershell
./build/manta_native_full.exe --firmware firmware/manta-lcd4214-original.bin --native-cpu --native-cold-boot --headless --max-instructions 8000000000 --summary out.json
```

### Sunplus SPHE8600 — Manta LED4202 (headless cold boot)

Pass a Sunplus hypothesis TSV with `--hyp` (see [docs/STATUS.md](docs/STATUS.md) regarding syncing the latest hypothesis fixes into `configs/sunplus/`):

```powershell
./build/sunplus_run.exe firmware/sunplus-manta-led4202-cv9202h.bin --cold-boot --cpu 24kec --flash-xip 0x18000000 --readback --unknown-zero --map-iop --iop-set 0x1eec=0x98000000 --iop-set 0x0=0 --iop-set 0x8=1 --irq-vec 0x48 --poll-limit 50000000 --max-idle 45000 --max-blocks 400000000000 --gpu --hyp configs/sunplus/hyp-003-boot-kind-b.tsv --key-fn 0x80cee834 --bg-fn 0x800502b8 --clut-addr 0x85cbf4b8 --hle-udelay 0x8007bfb0 --hle-udelay 0x80181008 --save-osd out.ppm
```

### Sunplus SPHE8600 — Shivaki STV-24LED14 (headless cold boot)

```powershell
./build/sunplus_run.exe firmware/sunplus-shivaki-stv-24led14.bin --cold-boot --cpu 24kec --flash-xip 0x18000000 --readback --unknown-zero --map-iop --iop-set 0x1eec=0x98000000 --iop-set 0x0=0 --iop-set 0x8=1 --irq-vec 0x48 --poll-limit 50000000 --max-idle 45000 --max-blocks 400000000000 --gpu --hyp configs/sunplus/hyp-003-boot-kind-b.tsv --key-fn 0x80d42c34 --bg-fn 0x80050dec --clut-addr 0x85b217b0 --state-follow 0x80dd80e4:0xBFFE1DB0 --state-default 1 --hle-udelay 0x8007d0e0 --hle-udelay 0x80181bdc --save-osd out.ppm
```

## Key Gotchas

- **MIPS signed offsets:** `lui 0x806E; lw -0x7BBC` resolves to `0x806D8444` (negative 16-bit offsets subtract from the upper half).
- **Hot-path overhead:** Never call `getenv`, hash RAM, or attach global per-block hooks in hot MMIO/CPU paths unless explicitly requested by debug flags.
- **Line endings:** Some files (`src/peripherals/riu.cpp`, `riu.hpp`, etc.) use CRLF; preserve existing line endings when editing.
- **Docs:** a change in behaviour updates its row in [docs/STATUS.md](docs/STATUS.md) and its topic page in the same PR. Dated research logs (marked at the top) stay as written.
- **Releases:** a push to `master` that changes `VERSION` publishes `v<VERSION>` by itself (`.github/workflows/release.yml`). Leave `VERSION` alone unless a release is wanted.
- **Git discipline:** Commit verified changes in logical units and avoid bundling unrelated work-in-progress files from other boards or sessions.
