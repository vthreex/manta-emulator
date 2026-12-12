# Original Manta LCD4214 firmware image

`manta-lcd4214-original.bin` is the unmodified SPI flash dump of the Manta LCD4214 TV
(MStar MSD309-T2B / Titania4) that this emulator boots. It is included only so the
emulator can be run and checked (interoperability / preservation).

- Size: 8,388,624 bytes
- SHA-256: `d60645b549a456d4193e7b8bf16fc892118cba9489dcabf74848336f6f1030e9`

The firmware is **not** covered by this repository's licence. The copyright in it belongs to
its owners (the TV's maker and the vendors of the code inside it). If you are a rights holder
and want it removed, open an issue and it will be taken down.

## Preset image: `manta-lcd4214-preset.bin`
The same stock firmware with a different saved settings/channel database only (ATV programme 1 at 55.25 MHz and the example DTV
programmes already tuned, Blue Screen Off), written by the stock firmware itself in the emulator. SHA-256
`fd626f93415578bb47015791973a62b82d26db30029ce9c651cabe525a6d7db3`. Not the original dump: see `docs/firmware-preset.md`.

Other firmware images (other boards' dumps) are not included: supply your own and see `docs/other-board-bringup.md`.

## Where these images ship
Besides this folder, the images in it are distributed inside: the Windows installer `MantaEmulator-Setup-v<version>.exe`
(`<install folder>\firmware\`, with the preset image as the default LCD4214 image `<install folder>\work\firmware-original.bin`, and
`manta_native_full.exe`, which is this firmware statically recompiled), the Android APK (recompiled firmware + live save state) and the
GitHub Pages live build (`site/live/`). The same rights notice applies to all of them; on a takedown request they are removed from releases too.

## Sunplus SPHE8600 images (Cultraview CV9202 boards)
Used by `tools/sunplus_run.cpp` and documented in `docs/sunplus-sphe8600-architecture.md`. Same rights notice as above.

| file | what | size | SHA-256 |
|---|---|---|---|
| `sunplus-shivaki-stv-24led14.bin` | Shivaki STV-24LED14, CV9202L-T, 8 MB SPI flash, software of 2014-11 | 8,388,608 | `7827b52a8ef7eed4d5955f42f2263c9295bfee20efd7ba6155b5767be3a9fa2e` |
| `sunplus-manta-led4202-cv9202h.bin` | Manta LED4202, CV9202H-A39, 4 MB SPI flash (25Q32FV), software of 2016-03 | 4,194,304 | `add6fbbbaaba6f0881c9d9dd7deb853afbf51d3ae585ad7ecefbf950c312ad06` |
