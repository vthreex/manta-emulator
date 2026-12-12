# LCD4214 preset image (`firmware/manta-lcd4214-preset.bin`)

A ready-to-watch image for the emulator: the **stock LCD4214 firmware code, unchanged**, with a settings/channel database that the stock
firmware itself wrote while it was driven through its own menus in the emulator. It is **not** the original dump (that stays in
`firmware/manta-lcd4214-original.bin`) and it is not a firmware patch: no host code wrote any byte of it.

| | |
|---|---|
| Size | 8,388,624 bytes (same layout as the original, incl. the 16-byte trailer) |
| SHA-256 | `fd626f93415578bb47015791973a62b82d26db30029ce9c651cabe525a6d7db3` |
| Differs from the original | only `0x7C0000..0x7FFFFF` (the firmware's database: 40 sectors in the overlay, 14 actually changed) |
| Saved channels | ATV programme 1 at **55.25 MHz** (PAL, the default station of the site, app and control centre), DTV programmes from the example multiplex at 682 MHz (2 found) |
| Settings | Blue Screen **Off**; last source **ATV**; everything else is the stock default (Poland, English OSD, Standard picture/sound, timers off) |

## Behaviour (verified 2026-12-12, native engine, cold boot from the reset vector, live profile)
* With the ATV station plugged (`atv-stations=55.25`): the set comes up on ATV programme 1 **with picture at ~1.2 G instructions**, no scan
  needed (`evidence/firmware-preset/2-preset-cold-boot-atv-picture.png`). The Option page shows Blue Screen Off (`3-...png`).
* No antenna: NO SIGNAL on black instead of blue (`4-preset-cold-boot-no-antenna-black.png`).
* Snapshots taken with the original image do **not** load with the preset (different flash image, the save-state check refuses it): boot it cold.

## How the emulator treats it
`Flash::loadOriginal` (src/storage/flash.cpp) accepts the stock image **or** an image whose bytes below `0x7C0000` plus the trailer equal the
stock image (hash `9bd7463a...`), and prints `firmware: stock code with its own settings database (...)`. `Flash::stockCode()` keeps the
stock-image-only guest RAM readers (the `--exploratory-video-plane setting` Blue Screen byte) working. The control centre
(`settings_image_of_original` in frontend/emulator_session.py) does not add `--unverified-firmware` for such an image. Any other change still
needs `--unverified-firmware`.

## How it was made (reproducible)
1. Host build of the step-wise embedding (docs/android-app.md): `python3 android/tools/prepare_gen.py`, `python3 android/tools/prepare_assets.py /tmp/a`,
   `cmake -S android/app/src/main/cpp -B /tmp/host -G Ninja -DCMAKE_BUILD_TYPE=Release && ninja -C /tmp/host manta_run`.
2. `/tmp/host/manta_run /tmp/a/manta configs/presets/lcd4214-preset.script --cold --max-instructions 60000000000` (about 2.5 min): cold boot of the
   stock image, SOURCE -> ATV, MENU -> Auto Tuning (DTV + ATV, Poland) -> the stock scan finds TV 1 / DTV 2, back to ATV, Option -> Blue Screen
   Off, EXIT; the `flash` step saves the overlay the firmware programmed (configs/presets/lcd4214-preset.nvram).
3. `python3 tools/make_firmware_preset.py configs/presets/lcd4214-preset.nvram firmware/manta-lcd4214-preset.bin` (refuses any sector outside the
   settings area). `tests/firmware_preset_regression.py` checks the result is reproducible and stock outside the database.

The scan relies on the same labelled EXPLORATORY inputs as the rest of the live profile (PLL tuner + ATV station model, DVB-T demodulator +
TS input); the stored data is whatever the original firmware decided to store from them.
