// EXPLORATORY BDMA pattern search (path source MIU, destination SEARCH = 2), as the multimedia coprocessor's own BDMA driver uses it.
// Evidence (original coprocessor image, resource 0x61): the search call at 0xC3214 programs a 32-bit pattern (+0x28/+0x2C) and a mask of bits
// to IGNORE (+0x30/+0x34), starts the channel, tests status bit 4 (match) and computes the result as
//     start address + source register - 1        (0xC3E24)
// and its callers then test for the TS sync byte 0x47 AT that address. So after a match the source address register must read back
// (offset of the match + 1). That read-back value is inferred from the driver, not measured on hardware.
#pragma once
#include <cstdint>
#include <optional>
#include <span>
namespace manta {
// Byte offset of the first (lowest) little-endian 32-bit word at any byte alignment that equals `pattern` outside the `ignore` bits.
inline std::optional<uint32_t> bdmaSearch(std::span<const uint8_t> data, uint32_t pattern, uint32_t ignore) {
  const uint32_t care = ~ignore, want = pattern & care;
  for (size_t i = 0; i + 4 <= data.size(); ++i) {
    const uint32_t w = uint32_t(data[i]) | uint32_t(data[i + 1]) << 8 | uint32_t(data[i + 2]) << 16 | uint32_t(data[i + 3]) << 24;
    if ((w & care) == want) return uint32_t(i);
  }
  return std::nullopt;
}
}  // namespace manta
