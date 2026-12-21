#pragma once
// EXPLORATORY model of the MStar decoder (DEC) DSP playing MPEG audio or AAC (ADTS) from a file: the MUSIC tab, and the sound track of a movie
// (there the coprocessor's player feeds the same ring). Opt-in with --exploratory-file-audio.
//
// What is real: the ORIGINAL firmware opens the file, picks the codec, starts/pauses/stops the decoder and copies the file bytes into the
// decoder's input ring in guest DRAM whenever the decoder asks for them. This model only sees those bytes.
// What is NOT real: the DSP program does not run; minimp3 (MPEG audio) or FAAD2 (AAC) decodes in its place. The register protocol below was read from the firmware's
// MIPS driver and from its own MP3 DSP program (load code 7), not measured on a set. docs/file-audio-model.md has the evidence.
#include "audio/mpeg_audio.hpp"
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace manta {
class FileAudio {
public:
  // Register offsets from 0x1F225C00 (logical 2Exx = offset 2 * xx).
  static constexpr unsigned kTag = 0x58, kUnread = 0x54, kEsLevel = 0x80, kPcmLevel = 0x84, kWriteAt = 0x94, kBlock = 0x98, kInfo = 0xa0,
                            kSeconds = 0x8c, kFraction = 0x90, kFrames = 0xa8, kHeader = 0xac, kStatus = 0xb0, kReset = 0x1c0, kCommand = 0x1d8;
  // Input ring, in 8-byte lines from the decoder's DRAM base: the firmware's region setup (804FC284, region 3) with 1 KiB units.
  static constexpr uint32_t kRingStart = 0x1b8 * 128, kRingLines = 0x20 * 128, kBlockLines = 0x200;
  static constexpr uint32_t kDramBase = 0x00b10800;     // physical address the firmware adds to 2E4A * 8 (80405BA8)
  static constexpr size_t kPcmFrames = 0x70 * 1024 / 6; // decoded audio the DSP keeps ahead (region 4: 24-bit stereo)
  enum class State { Idle, Play, Browse, Pause };

  std::function<void(unsigned offset, uint16_t value)> publish;                      // decoder -> 16-bit register
  std::function<void()> interrupt;                                                   // decoder -> MIPS (hw 61)
  std::function<std::vector<uint8_t>(uint32_t address, size_t size)> readDram;       // the bytes the firmware copied

  MpegAudio out;                                                                     // output stage: resampler, gain, WAV tap, host ring

  void command(uint8_t value, uint64_t cycles);         // 2EEC bits 4:0
  void reset();
  void hardReset() { reset(); tag_ = 0; }               // 2EE0 bit 6. ASSUMPTION: the DSP forgets the last tag; the movie player starts at 1 every time
  void tag(uint8_t value, uint64_t cycles);             // 2E2C low byte: a new value hands over the requested block
  void unreadLines(uint16_t lines) { unread_ = lines; } // 2E2A: how much of the block about to be handed over the file could not fill
  void advance(uint64_t cycles);                        // decode ahead, publish status, release the PCM that is due (312 MHz timebase)
  // Decoder memory read through the IDMA port (bit 14 set = data memory). Only locations whose meaning is known are answered.
  std::optional<uint32_t> memory(uint16_t address) const;

  State state() const { return state_; }
  uint64_t playedMs() const { return playedMs_; }
  uint64_t frames() const { return frames_; }           // frames since the last start
  bool atEnd() const { return ended_; }
  size_t pcmBuffered() const { return pcm_.size() / 2; }
  std::string describe() const;
  struct Stats {
    uint64_t starts = 0, browses = 0, pauses = 0, resumes = 0, stops = 0, requests = 0, blocks = 0, shortBlocks = 0, bytes = 0, frames = 0, errors = 0,
             underruns = 0, unmodelledCommands = 0, strayTags = 0, unreadableBlocks = 0;
    uint8_t lastUnmodelled = 0;
  } stats;
private:
  void start(State s, uint64_t cycles);
  void request();
  bool decodeOne();
  bool decodeAac();
  void publishStatus();
  struct Decoder;
  struct Free { void operator()(Decoder*) const; };
  std::unique_ptr<Decoder, Free> dec_;
  State state_ = State::Idle;
  uint32_t writeLine_ = kRingStart;
  bool waiting_ = false, short_ = false, closed_ = false, ended_ = false, dry_ = false, decoded_ = false;
  uint16_t unread_ = 0;
  uint8_t tag_ = 0;
  std::vector<uint8_t> es_;
  size_t esPos_ = 0, lastFrame_ = 0;
  std::deque<int16_t> pcm_;                             // decoded stereo at rate_
  uint64_t frames_ = 0, playedMs_ = 0, playedRest_ = 0;  // sound released since the last start: whole ms and the rest in samples * 1000
  uint64_t clock_ = 0, credit_ = 0;        // credit_: cycles * rate not yet turned into whole samples
  enum class Codec { Unknown, Mpeg, Aac } codec_ = Codec::Unknown;
  unsigned channels_ = 0;
  unsigned rate_ = 0, layer_ = 0, bitrate_ = 0, bitrateIndex_ = 0, rateIndex_ = 0, mode_ = 0, version_ = 0;
  std::vector<int16_t> block_;
};
}  // namespace manta
