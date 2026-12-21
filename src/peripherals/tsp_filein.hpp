// EXPLORATORY TSP file input ("TS DMA"): splits the memory blocks a playback driver submits into 188-byte transport packets.
// Packet stride: 188, or the original driver's "packet mode" register value + 1 (0xBF -> 192, 0xCB -> 204; image 0x830F0/0x8A124).
// ASSUMPTIONS (not hardware evidence): sync is taken at the first byte 0x47 that repeats at the packet stride; once locked, the phase carries over
// from block to block; a lost sync byte starts a new search. In 192-byte units the four bytes in front of a packet are skipped: the original USB
// player never turns timestamp pacing on, it throttles on the decoder's buffer levels instead.
#pragma once
#include "peripherals/tsp.hpp"
#include <cstdint>
#include <deque>
#include <functional>
#include <span>
#include <vector>
namespace manta {
class TspFileIn {
public:
  struct Block { uint32_t address, size; unsigned stride; };
  std::deque<Block> queue;   // submitted, not yet consumed
  uint16_t status() const {  // command queue status: count, bit 6 full, bit 7 empty (same layout as TspQueue::status)
    return uint16_t(queue.size() | (queue.size() >= TspQueue::capacity ? 0x40 : 0) | (queue.empty() ? 0x80 : 0));
  }
  // ASSUMPTION: one byte per 27 MHz clock (216 Mbit/s). The original driver programs a file-in timer of 4 (0x2BC0) whose unit is not known.
  static constexpr uint64_t cyclesPerKByte = 1024ull * 312 / 27;
  bool due(uint64_t cycles) {   // the front block has been on the bus long enough (virtual 312 MHz clock)
    if (queue.empty()) return false;
    if (!busy_) { busy_ = true; start_ = cycles; }
    return cycles - start_ >= queue.front().size * cyclesPerKByte / 1024;
  }
  uint64_t refused = 0;     // blocks submitted to a full command queue
  uint64_t blocks = 0, bytes = 0, packets = 0, resyncs = 0, skipped = 0;
  void reset() { queue.clear(); busy_ = false; resync(); }
  void block(std::span<const uint8_t> data, unsigned packetStride, const std::function<void(std::span<const uint8_t>)>& packet) {
    ++blocks; bytes += data.size(); busy_ = false;
    if (packetStride != stride_) { resync(); stride_ = packetStride; }
    carry_.insert(carry_.end(), data.begin(), data.end());
    size_t p = skip_;
    const auto syncAt = [&](size_t at) {   // up to four further packets must agree where the data reaches that far
      for (unsigned k = 0; k < 5; ++k) { const size_t q = at + size_t(k) * stride_; if (q >= carry_.size()) return k > 0; if (carry_[q] != 0x47) return false; }
      return true;
    };
    while (p + 188 <= carry_.size()) {
      if (locked_ ? carry_[p] != 0x47 : !syncAt(p)) { if (locked_) { locked_ = false; ++resyncs; continue; } ++p; ++skipped; continue; }
      locked_ = true;
      packet(std::span<const uint8_t>(carry_).subspan(p, 188));
      ++packets; p += stride_;
    }
    if (p >= carry_.size()) { skip_ = p - carry_.size(); carry_.clear(); }
    else { carry_.erase(carry_.begin(), carry_.begin() + std::ptrdiff_t(p)); skip_ = 0; }
  }
private:
  void resync() { carry_.clear(); skip_ = 0; locked_ = false; }
  std::vector<uint8_t> carry_;
  size_t skip_ = 0;
  unsigned stride_ = 188;
  bool locked_ = false, busy_ = false;
  uint64_t start_ = 0;
};
}  // namespace manta
