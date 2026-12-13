#pragma once
// EXPLORATORY analog sound of the signal plugged into a source (ATV station, AV/S-Video/SCART/YPbPr/VGA line-in, and for other threads
// any further source such as HDMI), opt-in with --exploratory-source-sound and set at run time with the remote function
// "source-sound=SRC[=FILE|tone]" / "source-sound=SRC=off" (docs/source-sound-model.md).
//
// What is real: WHEN it is heard. The machine asks the ORIGINAL firmware's own registers every 16 K instructions which source it has
// routed to the audio input mux (1F2258D0) and the video path, and whether it has its speaker output unmuted (1F225B18 bit 7, set by the
// firmware's MUTE key and by every NO SIGNAL source). Only the sound set for that source plays, and only while the firmware unmutes it.
// What is NOT real: the audio DSP is not emulated, so the PCM is the user's file (WAV or MP3, looped) or a built-in 1 kHz tone, not the
// SoC's demodulated / sampled sound; firmware volume, balance, sound mode and AVL are NOT applied (only its mute decision is). PCM is
// released on the emulator's virtual 312 MHz clock like the DTV audio model. Output: 48 kHz 16-bit stereo, the same as MpegAudio.
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include "audio/output_gain.hpp"

namespace manta {
class SourceSound {
public:
  static constexpr unsigned kOutRate = 48000;
  // One source's sound: interleaved stereo int16 at kOutRate, played in a loop.
  struct Clip { std::string name; std::vector<int16_t> pcm; };
  // "FILE" (.wav PCM 8/16/24/32-bit or float, any rate, mono/stereo; .mp3 MPEG-1/2 Layer I/II/III), "tone" (built-in 1 kHz, -12 dBFS) or
  // "" (= tone). Throws std::runtime_error with the reason on a bad file.
  static std::shared_ptr<const Clip> load(const std::string& spec);
  void set(const std::string& source, std::shared_ptr<const Clip> clip);   // nullptr: unplug (that source is silent again)
  bool has(const std::string& source) const { return clips_.count(source) != 0; }
  bool empty() const { return clips_.empty(); }
  // Emulation thread: `source` is what the firmware has selected and unmuted right now ("" = nothing audible). Produces the PCM due at
  // virtual time `cycles` (312 MHz timebase) from that source's clip; nothing is produced while silent (the host hears silence).
  void advance(uint64_t cycles, const std::string& source);
  // Host side (any thread): take up to `frames` stereo frames. Returns the number written; the rest is the caller's silence.
  size_t read(int16_t* stereo, size_t frames);
  size_t buffered() const;
  std::function<void(const int16_t* stereo, size_t frames)> tap;   // every produced block, on the emulation thread (WAV dump)
  std::function<float()> outputGain;   // EXPLORATORY output gain stage (src/audio/output_gain.hpp), see MpegAudio::outputGain
  bool hostOutput = true;   // false: nothing is kept for read()
  bool paceToHost = false;  // desktop host thread: the producer waits while the host is more than ~0.3 s behind (wall clock only)
  // statistics for the run summary
  const std::string& playing() const { return playing_; }
  uint64_t samplesOut() const { return samplesOut_; }
  uint64_t starts() const { return starts_; }          // times a source became audible
  uint64_t hostOverruns() const { return overruns_; }
  std::string describe() const;                        // "atv=tone, av1=music.wav (12.0 s)"
private:
  void emit(const int16_t* stereo, size_t frames);
  std::map<std::string, std::shared_ptr<const Clip>> clips_;
  std::map<std::string, size_t> pos_;                  // loop position per source (frames), kept while another source plays
  std::string playing_;
  bool started_ = false;
  uint64_t startCycles_ = 0, produced_ = 0;
  mutable std::mutex mu_;
  std::condition_variable drained_;
  std::deque<int16_t> ring_;
  uint64_t samplesOut_ = 0, starts_ = 0, overruns_ = 0;
  OutputGain gainStage_;
  std::vector<int16_t> gained_;
};
}  // namespace manta
