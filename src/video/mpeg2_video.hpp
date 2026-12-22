#pragma once
// EXPLORATORY model of the MStar MPEG video decoder (MVD) output: the transport packets of the PID the original firmware routes to
// the video decoder are reassembled into PES, the MPEG-2 elementary stream is decoded with libmpeg2 (third_party/libmpeg2), and the
// newest displayed picture is kept for the presenter. The decoder's own RISC firmware is not emulated; pictures are shown at the
// stream's frame rate on the emulator's virtual clock (advance), not at its presentation time stamps.
#include "video/input_picture.hpp"
#include <cstdint>
#include <array>
#include <deque>
#include <span>
#include <vector>

namespace manta {
class Mpeg2Video {
public:
  Mpeg2Video();
  ~Mpeg2Video();
  Mpeg2Video(const Mpeg2Video&) = delete;
  Mpeg2Video& operator=(const Mpeg2Video&) = delete;
  void reset();                                   // new stream (retune, different PID)
  void feedPacket(std::span<const uint8_t> ts);   // queue one 188-byte transport packet of the video PID (decoded on demand)
  // Decode queued data until the picture due at virtual time `cycles` (312 MHz timebase) is shown: pictures follow the stream's
  // frame rate (sequence header), not the packet arrival rate. A queue overflow drops the oldest packets (the decoder resyncs).
  void advance(uint64_t cycles);
  // Player-controlled decoding (USB movie player, src/peripherals/mvd_copro.hpp); the DTV path leaves these alone.
  void setBuffer(size_t packets) { maxQueued_ = packets; }   // input buffer size
  size_t room() const { return maxQueued_ > queue_.size() ? maxQueued_ - queue_.size() : 0; }   // packets it can still take
  void hold(bool on, uint64_t cycles);                       // freeze / resume the picture clock (the next picture is due at the resume)
  bool step(uint64_t cycles);                                // while held: decode until one more picture is shown; false = needs more input
  void flush();                                              // drop everything not decoded yet, keep the shown picture; input restarts at the next PES packet
  uint64_t bytesIn() const { return bytesIn_; }              // payload bytes accepted
  uint64_t bytesOut() const { return bytesOut_; }            // payload bytes the decoder has taken
  uint32_t shownPts() const { return shownPts_; }            // 90 kHz presentation time of the shown picture (low 32 bits)
  unsigned pixelWidth() const { return pixelWidth_; }        // pixel aspect ratio, from the sequence header
  unsigned pixelHeight() const { return pixelHeight_; }
  bool progressive() const { return progressive_; }
  uint64_t droppedPackets() const { return dropped_; }
  size_t queued() const { return queue_.size(); }
  unsigned framePeriod() const { return framePeriod_; }   // 27 MHz units per picture, from the sequence header
  bool hasPicture() const { return serial_ != 0; }
  uint64_t serial() const { return serial_; }      // increments with every decoded displayed picture
  uint64_t pictures() const { return serial_; }
  uint64_t errors() const { return errors_; }
  unsigned width() const { return width_; }
  unsigned height() const { return height_; }
  InputPicture picture() const;                   // newest picture converted to BGRA (BT.601, limited range)
private:
  void decodePacket(std::span<const uint8_t> ts);
  void feedEs(const uint8_t* p, size_t n);
  static size_t payloadBytes(std::span<const uint8_t> ts);
  std::deque<std::array<uint8_t, 188>> queue_;
  size_t maxQueued_ = 2048;   // ~385 KB of transport packets: about 3 s at 1 Mbit/s, keeps the picture close to the input
  uint64_t bytesIn_ = 0, bytesOut_ = 0;
  uint32_t shownPts_ = 0;
  bool held_ = false, progressive_ = false;
  unsigned pixelWidth_ = 1, pixelHeight_ = 1;
  uint64_t dropped_ = 0, startCycles_ = 0, decodedSerial_ = 0;
  bool started_ = false, accepting_ = true, flushed_ = false;
  unsigned framePeriod_ = 1080000;   // 27 MHz units per picture (25 fps until a sequence header says otherwise)
  void takeDisplay();
  struct Decoder;
  Decoder* dec_ = nullptr;
  bool inPes_ = false;
  unsigned pesHeaderLeft_ = 0;
  std::vector<uint8_t> pesHeader_;
  uint64_t serial_ = 0, errors_ = 0;
  unsigned width_ = 0, height_ = 0, chromaWidth_ = 0, chromaHeight_ = 0, lumaStride_ = 0;
  std::vector<uint8_t> y_, u_, v_;
};
}
