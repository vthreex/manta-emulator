#pragma once
// EXPLORATORY media blocks the ORIGINAL movie player (coprocessor image, resource 61) drives through its RIU window (--exploratory-copro-media).
// Evidence for every register is the coprocessor's own driver code; see docs/usb-movie.md. Offsets are relative to RIU 0x1F200000.
//  * BDMA channel 1 (0x1240..0x127F): the player copies its embedded TSP firmware (image 0x1176FC, 0x4400 bytes) to DRAM 0x00820000 with it.
#include "peripherals/bdma_search.hpp"
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>
namespace manta {
class CoproMedia {
public:
  uint8_t* ram = nullptr;
  size_t ramSize = 0;
  std::function<void(uint32_t, size_t)> ramWritten;
  uint64_t bdmaCopies = 0, bdmaBytes = 0, bdmaSearches = 0, bdmaMatches = 0;
  std::vector<std::string> log;   // first 200 notable operations, for the summary
  void note(const std::string& m) { if (log.size() < 200) log.push_back(m); }

  bool owns(uint32_t off, unsigned n) const { return off >= 0x1240 && off + n <= 0x1280; }
  uint32_t read(uint32_t off, unsigned n) {
    uint32_t v = 0;
    for (unsigned i = 0; i < n; ++i) v |= uint32_t(bdma_[off + i - 0x1240]) << (8 * i);
    return v;
  }
  void write(uint32_t off, unsigned n, uint32_t v) {
    for (unsigned i = 0; i < n; ++i) {
      const uint32_t r = off + i - 0x1240; const uint8_t b = uint8_t(v >> (8 * i));
      if (r == 4) bdma_[4] &= uint8_t(~b);   // status: write 1 to clear (0xC4058 writes 0x1C before a transfer)
      else bdma_[r] = b;
    }
    if (off == 0x1240 && (v & 1)) { startBdma(); bdma_[0] &= 0xfe; }
  }
private:
  uint8_t bdma_[0x40] = {};
  uint32_t bdma32(unsigned r) const { return bdma_[r] | bdma_[r + 1] << 8 | bdma_[r + 4] << 16 | uint32_t(bdma_[r + 5]) << 24; }
  void setBdma32(unsigned r, uint32_t v) { bdma_[r] = uint8_t(v); bdma_[r + 1] = uint8_t(v >> 8); bdma_[r + 4] = uint8_t(v >> 16); bdma_[r + 5] = uint8_t(v >> 24); }
  // Same field layout as the MIPS channel (docs: 0x3035 flash copy): +8 source device, +9 destination device (0x30 = MIU0, 0x31 = MIU1 with an
  // address relative to that bank), +10/14 source, +18/1C destination, +20/24 length. The transfer completes at once: DONE (bit 3).
  void startBdma() {
    const uint32_t srcReg = bdma32(0x10), dstReg = bdma32(0x18), len = bdma32(0x20);
    char b[128]; std::snprintf(b, sizeof b, "BDMA mode %02x%02x misc %02x src %08x dst %08x len %x", bdma_[9], bdma_[8], bdma_[12], srcReg, dstReg, len); if (bdmaCopies + bdmaSearches < 16) note(b);
    if (bdma_[8] == 0x30 && bdma_[9] == 0x02 && !(bdma_[12] & 1)) {   // pattern search (0xC3214), see bdma_search.hpp
      const uint32_t from = srcReg & 0x1fffffffu;   // the player passes cached 0x8xxxxxxx addresses
      if (!len || from >= ramSize || len > ramSize - from) throw std::runtime_error(std::string("coprocessor BDMA search outside DRAM: ") + b);
      ++bdmaSearches;
      const auto hit = bdmaSearch({ram + from, len}, bdma32(0x28), bdma32(0x30));
      if (hit) { ++bdmaMatches; setBdma32(0x10, *hit + 1); }
      bdma_[4] |= hit ? 0x18 : 0x08;   // DONE, and bit 4 = pattern found
      return;
    }
    const uint32_t src = srcReg + (bdma_[8] == 0x31 ? 0x08000000u : 0u), dst = dstReg + (bdma_[9] == 0x31 ? 0x08000000u : 0u);
    if ((bdma_[8] & 0xfe) != 0x30 || (bdma_[9] & 0xfe) != 0x30 || !len || src >= ramSize || len > ramSize - src || dst >= ramSize || len > ramSize - dst || (bdma_[12] & 1))
      throw std::runtime_error(std::string("coprocessor BDMA command not modelled: ") + b);
    std::memmove(ram + dst, ram + src, len);
    if (ramWritten) ramWritten(dst, len);
    ++bdmaCopies; bdmaBytes += len;
    bdma_[4] |= 0x08;
  }
};
}  // namespace manta
