#pragma once
// Host audio output for the desktop builds: plays 48 kHz 16-bit stereo PCM pulled from the emulator on the default sound device.
// Windows: waveOut (winmm). Linux: ALSA, loaded at run time (libasound.so.2), so the program builds and runs without it.
// This is a host presenter, like the TV window; it plays only what an emulator model produced (today the EXPLORATORY DTV audio model,
// src/audio/mpeg_audio.hpp) and fills underruns with silence.
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace manta {
class AudioOut {
public:
  using Pull = std::function<size_t(int16_t* stereo, size_t frames)>;   // returns frames written; the rest of the block becomes silence
  AudioOut();
  ~AudioOut();
  AudioOut(const AudioOut&) = delete;
  AudioOut& operator=(const AudioOut&) = delete;
  // Opens the default device at `rate` Hz stereo and starts a playback thread. False (and `why`) when no device could be opened.
  bool start(Pull pull, unsigned rate, std::string& why);
  void stop();
  struct Impl;
private:
  std::unique_ptr<Impl> impl_;
};
}  // namespace manta
