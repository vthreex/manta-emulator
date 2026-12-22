# Manta TV firmware emulator

Booting the **real, unmodified firmware** of Manta televisions in software and watching its own OSD come to life: no UI re-created in host code, no patched firmware, no invented hardware answers. Two very different platforms are covered:

| platform | sets | status |
|---|---|---|
| **MStar MSD309** (Titania4, MIPS) | Manta LCD4214 | boots from the reset vector to its own NO SIGNAL screen; menus, remote, USB photos, music, movies and software update, DTV recording to USB, HDMI (with 3D), YPbPr, VGA, AV, S-Video and SCART inputs, analogue tuner with stations and teletext, DTV scan / channel names / programme guide / MPEG-2 video, sound with the firmware's own volume and mute, standby and wake. The USB player needs the desktop app for photos, movies and recordings (the browser build leaves them out, the Android app has no USB stick yet). Details and what is real vs exploratory: [docs/STATUS.md](docs/STATUS.md) |
| **Sunplus SPHE8600** (MIPS + DSP ASE, eCos + DirectFB) | Manta LED4202, Shivaki STV-24LED14 | kernel boot, SPI-flash model, application starts, DirectFB 1.1.0 initialises; real OSD menu renders and is navigable (exploratory GPU model) |

**[Showcase and live firmware](https://vthreex.github.io/manta-emulator/)** (the original MStar firmware running in your browser, with USB / HDMI / antenna / DTV inputs; recorded menu explorations of both sets; boot walkthrough; gallery) | **[Releases](../../releases)** | [Architecture notes](docs/sunplus-sphe8600-architecture.md) | [Firmware images and hashes](firmware/README.md)

## Gallery (real frames from the emulator)

| | | |
|---|---|---|
| ![Option menu](evidence/ui-states-session10/5_menu_setup_blue_on.png) | ![Input sources](evidence/ui-states-session10/9_input_source_list.png) | ![USB player](evidence/ui-states-session10/10_usb_player_no_device.png) |
| Option menu (MENU key) | Input source list | USB player, no device |
| ![Factory menu](evidence/ui-states-session10/12_factory_setting_root.png) | ![White balance](evidence/ui-states-session10/14_factory_wb_adjust.png) | ![Hotel menu](evidence/ui-states-session10/15_hotel_menu.png) |
| Factory menu | Factory white balance | Hotel menu |
| ![DTV banner](evidence/ui-states-session10/17_dtv_channel_banner.png) | ![Lock dialog](evidence/ui-states-session10/16_lock_password_dialog.png) | ![NO SIGNAL](evidence/no-signal-dialog-moved-s13.png) |
| Digital TV banner | Lock password dialog | NO SIGNAL dialog drawn by the original ZUI |

| ![Sunplus main menu](evidence/sunplus/manta-led4202-main-menu-english.png) | ![Sunplus tabs](evidence/sunplus/manta-menu-tabs-sound-feature-setup.png) | ![Sunplus CI message](evidence/sunplus/dtv-source-ci-module-message.png) |
|---|---|---|
| Sunplus LED4202: main menu | Sound / Feature / Setup tabs | "CI Module is initializing" after selecting DTV |

Sunplus boot logos (recovered from the flash images), the 632-bitmap OSD atlas and the recorded menu session are on the showcase page.

## Highlights

- **Strict by default.** Unknown hardware stays unknown; every hypothesis is opt-in, labelled and listed in the run report. Diagnostic results are kept separate from connected-boot progress and from displayed pixels.
- **Fast.** A statically recompiled native engine (cold boot to NO SIGNAL in ~50 s, ~23 M instructions/s on a DTV channel), exact idle-loop skipping for the side cores, and full-machine save states (a checkpoint loads in about a second).
- **Runs in the browser.** The same engine compiled to WebAssembly is the live page's "Live firmware" tab.
- **Qt control centre** (`frontend/manta_control.py`): board switch, remote (keys and mouse), inputs, USB stick from a folder, sound per source, machine settings, live preview, frame sharing over shared memory.
- **Reverse-engineering notes** for both platforms: register maps, boot flow, flash layouts, interrupt controller, GE/GOP/OSD formats. Start at [docs/README.md](docs/README.md), which says which pages are current and which are dated logs.

## Quick start

- **Browser:** open the showcase page, choose **Live firmware**, press Start.
- **Android:** the app in `android/` (Material 3, arm64, no root needed): the same recompiled firmware and live profile as the browser, as native code. Build with `cd android && ./gradlew assembleRelease`, or grab `manta-tv-v<version>-android-arm64.apk` from [Releases](../../releases) (also the APK artifact of the *Android app* workflow). See [docs/android-app.md](docs/android-app.md).
- **Windows app:** download `MantaEmulator-Setup-v<version>.exe` from [Releases](../../releases) and run it (installs per user, no admin). It updates itself from GitHub Releases when a new version is out (Help > Check for updates does it by hand). It ships the LCD4214 firmware (the preset image with ATV programme 1 already tuned and Blue Screen off, see [docs/firmware-preset.md](docs/firmware-preset.md)) and the fast native engine, so it boots the Manta LCD4214 out of the box.
- **Desktop GUI from source:** `python frontend/manta_control.py` (Qt control centre: remote, inputs, machine settings, live preview). See [docs/frontend.md](docs/frontend.md).
- **Command line** (native engine from a save state, headless):

```powershell
.\manta_native_full.exe --firmware firmware\manta-lcd4214-original.bin --native-cpu --load-state STATE.snap --headless --max-instructions 2000000000 --summary out.json
```

`--native-cpu --native-cold-boot` without `--load-state` boots from the reset vector. Every hypothesis flag is listed in the run summary; the
DTV, ATV, HDMI and USB models and their flags are described in the docs linked from [docs/STATUS.md](docs/STATUS.md).

## Build and test

Windows, MinGW-w64 (g++/gcc), CMake + Ninja, Unicorn 2.1.4 with the patches in `third_party/`. `tools/bootstrap.ps1` sets this up, and CI runs
it for every code change. On Linux, `tools/linux-build.sh` does the same. Targets: `manta` (interpreter), `manta_native_full` (recompiled engine, needs `native/gen` from
`native/tools/gen_boot.py`), `core_tests`. The web build is `python native/web/build.py` (Emscripten); the output goes to `site/live/`.

```powershell
ninja core_tests; .\core_tests.exe     # 4,573 checks (1.5.0, Linux), no firmware needed
```

The Python regression drivers in `tests/` need the original firmware image. No CI job runs them yet.

## Layout

`src/` emulator core | `native/` recompiled-engine runtime | `frontend/` Qt control centre | `tools/` analysis and test drivers | `docs/` findings and register maps | `evidence/` validation logs and captured frames | `configs/` policies and key maps | `firmware/` test images | `site/` GitHub Pages showcase | `android/` Android app

## Authorship and credits

This project was directed, tested and published by **v3x**, and built together with AI coding assistants, credited as they were used:

- **OpenAI Codex** did the first reverse-engineering phase (2026-10-11 to 2026-10-18).
- **Claude** (Anthropic, via Claude Code) did the work after that hand-off: the emulator extensions, the Qt control centre, the Blaupunkt/Sunplus bring-up and this site. Those commits carry a `Co-Authored-By: Claude` trailer, so Claude appears as a contributor in the history.

## Licence

GPL-2.0 (see `LICENSE`), matching the bundled Unicorn engine and libmpeg2 0.5.1 (`third_party/libmpeg2`, GPL-2.0-or-later, used for DTV and `.ts` video). Also bundled: FAAD2 (`third_party/faad2`, GPL-2.0-or-later, AAC), OpenH264's decoder (`third_party/openh264`, BSD-2-Clause, H.264) and minimp3 (`third_party/minimp3`, CC0, MPEG audio). Firmware images and extracted artwork belong to their owners and are included for interoperability and preservation research only.

---

History: the former development log and run/build notes are in [docs/history/](docs/history/).
