# Android app (`android/`)

A native Android app that runs the same thing as the browser build (`site/live/`): the original MStar LCD4214 firmware, statically recompiled
from MIPS to C++ (`native/gen`), on the emulator's machine model (`src/`), from the same live profile and NO SIGNAL save state. Nothing is
recreated in Kotlin: every picture is the firmware's own GOP output.

## How it is built
- `android/app/src/main/cpp/CMakeLists.txt` compiles the web build's source list (`native/web/build.py`) with the NDK for `arm64-v8a` into
  `libmanta.so`, with `-DMANTA_WEB -DMANTA_ANDROID`: `MANTA_WEB` selects the step-driven session (`webStart` / `manta_step` / `manta_key` /
  `manta_frame_*` / `manta_audio_read` in `native/runtime/native_runner.cpp`). The only source change outside `android/` is that
  `native_runner.cpp` includes `emscripten.h` only under Emscripten.
- `manta_jni.cpp` is the JNI bridge: it calls `main()` with the profile's arguments in the unpacked file tree, posts each new frame straight
  into the `SurfaceView`'s `ANativeWindow` (the compositor scales 1360x768 to the view), forwards emulator stdout/stderr to logcat and the app's
  log screen, and pins the guest thread to the fast cores on request.
- `android/tools/prepare_gen.py` recompiles `firmware/manta-lcd4214-original.bin` into `native/gen` (runtime image + cold-boot regions, as for
  the desktop and web builds); Gradle runs it when `native/gen` is missing.
- `android/tools/prepare_assets.py` copies the live profile into the APK's assets: `site/live/config.json`'s file layout (firmware, save state,
  policy files, keymaps, the DTV multiplex) with `/data/...` paths made relative. It then changes the arguments: it adds source sound, mp3 sound and
  the USB coprocessor options (`--exploratory-copro*`, JPEG block, movie decoders) and drops the three mailbox stand-in bits those replace. The app unpacks
  the tree to its private storage once per content version and `chdir`s into it, so the relative policy paths (part of the save state's
  configuration fingerprint) resolve exactly as in the browser.

```
python3 android/tools/prepare_gen.py          # once; ~3 s
cd android && ./gradlew assembleRelease       # app/build/outputs/apk/release/app-release.apk (~4 min on 4 cores)
```
Needs JDK 17+, Python 3, the Android SDK (platform 36), NDK 27.2.12479018 and CMake 3.22.1. `.github/workflows/android.yml` does the same and
uploads the APK as a workflow artifact; the Release workflow builds it too and attaches it to every release as `manta-tv-v<version>-android-arm64.apk`. Builds are signed with `android/test-signing.jks` (password `manta-test`): a shared **test** key so
updates install over each other; it is not a release identity.

Host check without a phone (same calls the app makes through JNI):
```
python3 android/tools/prepare_assets.py /tmp/a
cmake -S android/app/src/main/cpp -B /tmp/host -G Ninja -DCMAKE_BUILD_TYPE=Release && ninja -C /tmp/host
/tmp/host/manta /tmp/a/manta          # resumes the save state, 300 M instructions, presses MENU, writes smoke-*.ppm
/tmp/host/manta /tmp/a/manta cold     # cold boot from the reset vector instead
```

## What the app does
- **Turn on** resumes the NO SIGNAL save state (about a second). **Cold boot** runs the recompiled boot ROM from the reset vector with the
  flash the firmware wrote last time (`--nvram`, saved on every power cycle). A power cycle restarts the app's process, as the browser makes a
  fresh WebAssembly instance: the native machine keeps global state.
- Remote: only functions in `configs/input/ir-keymap.tsv` can be pressed; CANDIDATE entries carry a dot, long-press shows each key's evidence.
  Hardware keyboards, gamepads and TV-box remotes map to the same functions (arrows, OK, MENU, EXIT, digits, CH/VOL, ...).
- Inputs panel, all **EXPLORATORY** (same messages as `site/live/worker.js`): generated HDMI signal with a picture, ATV stations, DVB-T multiplex
  (the example multiplex, or an own `.ts`), and HDMI 2, AV 1, AV 2, S-Video, SCART, YPbPr and VGA with a picture and a sound each. The web page's
  in-browser ffmpeg conversion is not in the app.
- **No USB stick:** the app has no control that plugs one in, so USB photos, music, movies, recording and software update cannot be used. Since 1.5.0
  `prepare_assets.py` already adds the USB player's coprocessor options to the profile. They bring nothing until there is a stick, and they cost speed
  (see Speed below).
- **POWER** puts the TV into the firmware's own standby; POWER again boots it in the last boot mode (docs/ir-source-power.md).
- The side strip has the TV's own panel buttons (docs/front-panel-keys.md).
- DTV sound (`--exploratory-dtv-audio`) plays through an `AudioTrack`; blocking writes pace the machine to the sound's real time while it plays.
- Source sound (`--exploratory-source-sound`, added by `android/tools/prepare_assets.py`): `source-sound=SRC[=FILE|tone]` sent like a key plugs a WAV/MP3 or a tone into ATV/AV1/AV2/S-Video/SCART/YPbPr/VGA/HDMI1/HDMI2; it plays through the same `AudioTrack` while the firmware selects and unmutes that source (docs/source-sound-model.md).

## Performance modes
- **Standard** (no root, no ADB): the guest thread is pinned to the fastest CPU cluster (`sched_setaffinity` on our own thread), gets
  `THREAD_PRIORITY_URGENT_DISPLAY`, and an Android performance hint session (API 31+) with a 16 ms budget; optional sustained performance mode.
- **ADB boost**: the app lists commands to run once from a computer (`cmd power set-fixed-performance-mode-enabled true`, `cmd game mode
  performance`, device-idle whitelist) and their undo commands. The app cannot run them itself.
- **Root boost**: through `su`, the CPU governor is set to `performance` (old values saved in `/data/local/tmp/manta-gov-*`), fixed performance
  mode and game mode are switched on and the guest thread is reniced; Settings has a revert button.
ADB and root only keep clocks from dropping; the speed itself comes from the recompiled firmware.

## Speed
Live DTV is slower in 1.5.0 because of the coprocessor options. In the browser engine, which is the same code, it measured ~8 M instructions/s with them
and ~23 M/s without. No phone figure has been recorded.

## Verified (2026-12-12, first version)
- `libmanta.so` links for arm64-v8a with NDK 27.2; the APK builds with AGP 8.13 / Kotlin 2.2.
- Host build of the same embedding (x86_64, clang): resumes `site/live/state.snap`, ~54 M guest instructions/s at NO SIGNAL, and MENU opens
  the firmware's own Picture menu; cold boot from the reset vector reaches the NO SIGNAL screen within 1.2 G instructions (10 s, ~115 M/s).
- The home, remote and settings screens were rendered off-device (Robolectric native graphics) to check the layout.
- **Not verified on a phone** (no device or emulator with ARM available): speed on real hardware, audio, the inputs panel,
  root/ADB tweaks.
