The MStar audio DSP (MAD) runs only as an EXPLORATORY opt-in (`--exploratory-audio-dsp`, SE DSP only, docs/audio-dsp-core.md); no PCM flows
through it, so no PCM is ever presented as *SoC output*. See ../../docs/STATUS.md and ../../docs/audio-avd-continuation.md.

What exists here:
- `idma.hpp`: the candidate IDMA upload/readback interface the original driver uses to load DSP code (`--candidate-audio-idma`).
- `mstar_dsp.*`: **EXPLORATORY** interpreter for the audio DSPs (ADSP-218x ISA, 24-bit, MStar extensions; docs/audio-dsp-core.md). The machine
  runs the firmware's uploaded SE program on it with `--exploratory-audio-dsp` (Riu::advanceAudioDsp); `tools/mstar_dsp_probe.cpp` runs dumps.
- `output_gain.hpp`: **EXPLORATORY** speaker gain stage (`--exploratory-output-gain`): the firmware's own speaker volume/mute writes
  (1F225B18 / 1F225B50) applied to `mpeg_audio` and `source_sound` output; dB law inferred from the firmware's volume curve.
- `mpeg_audio.*`: **EXPLORATORY** DTV audio output model (`--exploratory-dtv-audio`, needs `--exploratory-dtv-demod`). Only the transport
  packets of the PID the ORIGINAL firmware programs into a TSP PID filter with the audio destination (filter word bits 23:21 = `100`,
  observed: slot 29 = `a49f8101` for PID 0x101) are decoded, with minimp3 (third_party/minimp3) instead of the DSP. The firmware's volume and
  mute are applied only with `--exploratory-output-gain`; sound mode and AVL are NOT applied. PCM is released on the virtual 312 MHz clock like the MVD video model. Output 48 kHz stereo.
- `source_sound.*`: **EXPLORATORY** source sound (`--exploratory-source-sound`, remote function `source-sound=SRC[=FILE|tone]`): a user WAV/MP3 or a
  1 kHz tone per source (ATV, AV1, AV2, S-Video, SCART, YPbPr, VGA, HDMI1, HDMI2), played only while the ORIGINAL firmware routes that source to its audio
  input mux and has its speaker unmuted (docs/source-sound-model.md). Firmware volume is applied only with `--exploratory-output-gain`. Output 48 kHz stereo, mixed with DTV.
- `file_audio.*`: **EXPLORATORY** decoder DSP model for mp3 files in the MUSIC tab and for movie sound (`--exploratory-file-audio`,
  docs/file-audio-model.md): decodes the blocks the ORIGINAL firmware copies into the decoder ring with minimp3 (MPEG audio) or FAAD2 (AAC) and plays them through `mpeg_audio`'s output stage.
- `audio_out.*`: host presenter (Windows waveOut, Linux ALSA via dlopen) that plays what `mpeg_audio` produced next to the TV window.
  It paces the emulation thread to the sound card while sound flows (wall clock only; nothing is answered to the guest).
