#pragma once
// EXPLORATORY model of the MStar audio decoder (MAD) OUTPUT, opt-in with --exploratory-dtv-audio (needs --exploratory-dtv-demod).
//
// What is real: which PID is decoded. Only transport packets whose PID the ORIGINAL firmware has programmed into a TSP PID filter
// slot with the audio destination (filter word bits 23:22 = 10, bit 21 = 0; see docs/dtv-demod-model.md) reach this model, so the
// firmware's own service selection, channel changes and source switches decide what is heard.
// What is NOT real: the MStar audio DSP is not emulated (docs/audio-avd-continuation.md). Its decode is replaced by minimp3
// (third_party/minimp3, MPEG-1/2 Layer I/II/III, i.e. DVB MP2), the firmware's volume / mute / sound-mode / AVL settings are NOT
// applied (their DSP registers are unknown), and PCM is released on the emulator's virtual 312 MHz clock (like the MVD video model),
// not at the stream's PTS. Output: 16-bit stereo, resampled (linear) to 48 kHz, for a host audio backend or a WAV file.
#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <condition_variable>
#include <mutex>
#include <span>
#include <string>
#include <vector>
#include "audio/output_gain.hpp"

namespace manta {
class MpegAudio {
public:
  static constexpr unsigned kOutRate = 48000;     // host-facing sample rate (stereo, interleaved int16)
  MpegAudio();
  ~MpegAudio();
  MpegAudio(const MpegAudio&) = delete;
  MpegAudio& operator=(const MpegAudio&) = delete;
  void reset();                                   // new stream (retune, different PID): queued input and decoder state dropped
  void feedPacket(std::span<const uint8_t> ts);   // one 188-byte transport packet of the firmware-selected audio PID (decoded on demand)
  void setBuffer(size_t packets) { maxQueued_ = packets; }   // input buffer size (USB movie player: a whole buffer ahead)
  void restartClock() { started_ = false; }        // the next input or advance() starts a new timeline (after a pause)
  // Decode queued data until the PCM due at virtual time `cycles` (312 MHz timebase) has been produced.
  void advance(uint64_t cycles);
  // Decoded PCM from another decoder model (src/audio/file_audio.hpp), through the same resampler, gain stage, tap and host ring.
  void play(const int16_t* pcm, size_t samples, unsigned channels, unsigned rate) { emit(pcm, samples, channels, rate); }
  // Host side (any thread): take up to `frames` stereo frames of produced PCM. Returns the number written; the rest is the caller's silence.
  size_t read(int16_t* stereo, size_t frames);
  size_t buffered() const;                        // stereo frames waiting for the host
  // Every produced block (stereo int16 at kOutRate) is also passed to the tap, on the emulation thread (WAV dump).
  std::function<void(const int16_t* stereo, size_t frames)> tap;
  // EXPLORATORY output gain stage (src/audio/output_gain.hpp): when set, returns the linear gain the output hardware applies now
  // (from the firmware's own speaker volume/mute registers); applied before the tap and the host ring.
  std::function<float()> outputGain;
  bool hostOutput = true;                         // false: nothing is kept for read() (headless runs with only a WAV tap)
  // Desktop host with its own playback thread: while the host is more than ~0.3 s behind, the producing (emulation) thread waits for it,
  // so a guest that runs faster than real time is held to the sound card's pace instead of overrunning the buffer. Wall-clock only.
  bool paceToHost = false;
  // statistics for the run summary
  uint64_t frames() const { return frames_; }     // decoded MPEG audio frames
  uint64_t errors() const { return errors_; }
  uint64_t droppedPackets() const { return dropped_; }
  uint64_t samplesOut() const { return samplesOut_; }
  uint64_t gaps() const { return gaps_; }         // times the input ran dry while PCM was due (silence inserted)
  uint64_t hostOverruns() const { return overruns_; }
  unsigned inputRate() const { return rate_; }
  unsigned channels() const { return channels_; }
  unsigned layer() const { return layer_; }
  unsigned bitrateKbps() const { return bitrate_; }
  size_t queued() const { return queue_.size(); }
  std::string describe() const;                   // "MPEG-1 Layer II, 48000 Hz, stereo, 192 kbit/s"
private:
  void takePacket(std::span<const uint8_t> ts);
  bool decodeOne();
  void emit(const int16_t* pcm, size_t samples, unsigned channels, unsigned rate);
  struct Decoder;
  Decoder* dec_ = nullptr;
  std::deque<std::array<uint8_t, 188>> queue_;
  size_t maxQueued_ = 384;                        // ~70 KB of transport packets: about 3 s of 192 kbit/s MP2
  std::vector<uint8_t> es_;                       // elementary stream bytes not yet decoded
  size_t esPos_ = 0, lastFrameBytes_ = 0;
  bool inPes_ = false;
  unsigned pesHeaderLeft_ = 0;
  std::vector<uint8_t> pesHeader_;
  bool started_ = false, pendingResync_ = false;
  uint64_t startCycles_ = 0, produced_ = 0;       // produced_ = output frames released since startCycles_ (incl. inserted silence)
  // linear resampler state (input rate -> kOutRate)
  double phase_ = 0.0;
  float prevL_ = 0.f, prevR_ = 0.f;
  bool havePrev_ = false;
  std::vector<int16_t> outBlock_;
  OutputGain gainStage_;
  // host ring (stereo frames, interleaved)
  mutable std::mutex mu_;
  std::condition_variable drained_;
  std::deque<int16_t> ring_;
  uint64_t frames_ = 0, errors_ = 0, dropped_ = 0, samplesOut_ = 0, gaps_ = 0, overruns_ = 0;
  unsigned rate_ = 0, channels_ = 0, layer_ = 0, bitrate_ = 0, mpegVersion_ = 0;
};
}  // namespace manta
