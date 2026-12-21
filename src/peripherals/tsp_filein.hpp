// EXPLORATORY TSP file input ("TS DMA"): splits the memory blocks a playback driver submits into 188-byte transport packets.
// Packet stride: 188, or the original driver's "packet mode" register value + 1 (0xBF -> 192, 0xCB -> 204; image 0x830F0/0x8A124).
// ASSUMPTIONS (not hardware evidence): sync is taken at the first byte 0x47 that repeats at the packet stride; once locked, the phase carries over
// from block to block; a lost sync byte starts a new search. In 192-byte units the four bytes in front of a packet are skipped: the original USB
// player never turns timestamp pacing on, it throttles on the decoder's buffer levels instead.
#pragma once
#include <cstdint>
#include <functional>
#include <span>
#include <vector>
namespace manta {
class TspFileIn {
public:
  uint32_t address = 0, size = 0;   // block submitted and not yet consumed (address 0: none)
  unsigned stride = 188;
  uint64_t blocks = 0, bytes = 0, packets = 0, resyncs = 0, skipped = 0;
  void reset() { address = 0; resync(); }
  void block(std::span<const uint8_t> data, unsigned packetStride, const std::function<void(std::span<const uint8_t>)>& packet) {
    ++blocks; bytes += data.size();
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
  bool locked_ = false;
};
}  // namespace manta
