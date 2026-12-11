# minimp3 (vendored)

`minimp3.h`: MPEG-1/2 audio Layer I/II/III decoder by lieff, <https://github.com/lieff/minimp3>, CC0-1.0 (public domain dedication,
see the header). Unmodified copy taken from the `lib/` folder of the npm package `minimp3@2.0.0` (which bundles upstream minimp3);
SHA-256 `57e437c5c1f0e8b243885d3929c8973b5e6c778451e0100ab4251d19915cb3ad`.

Used only by the EXPLORATORY DTV audio output model (`src/audio/mpeg_audio.cpp`, `--exploratory-dtv-audio`): it decodes the MPEG audio
(DVB MP2) elementary stream of the PID the original firmware routes to its audio decoder. The MStar audio DSP itself is not emulated.
