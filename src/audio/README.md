Guest audio DSP execution is unsupported: the MStar audio DSP (MAD) is not emulated, so no PCM is ever presented as *SoC output*.
DSP/controller transactions and PCM timing must still be recovered; see ../../docs/STATUS.md and ../../docs/audio-avd-continuation.md.

What exists here:
- `idma.hpp`: the candidate IDMA upload/readback interface the original driver uses to load DSP code (`--candidate-audio-idma`).
- `mpeg_audio.*`: **EXPLORATORY** DTV audio output model (`--exploratory-dtv-audio`, needs `--exploratory-dtv-demod`). Only the transport
  packets of the PID the ORIGINAL firmware programs into a TSP PID filter with the audio destination (filter word bits 23:21 = `100`,
  observed: slot 29 = `a49f8101` for PID 0x101) are decoded, with minimp3 (third_party/minimp3) instead of the DSP. The firmware's volume,
  mute, sound mode and AVL are NOT applied. PCM is released on the virtual 312 MHz clock like the MVD video model. Output 48 kHz stereo.
- `audio_out.*`: host presenter (Windows waveOut, Linux ALSA via dlopen) that plays what `mpeg_audio` produced next to the TV window.
  It paces the emulation thread to the sound card while sound flows (wall clock only; nothing is answered to the guest).
