#pragma once
#include <cstdint>
#include <cstring>
#include <array>

namespace manta {
// EN 300 706 table 18, bytes 6..12: designation 0, page 00, subcode 0000,
// magazine bit M1 in byte 10 bit 4. The MRAG/prefix is not included here.
inline constexpr std::array<uint8_t,7> teletextInitialPage100{0x15,0x15,0x15,0x15,0xd0,0x15,0x15};
inline constexpr uint8_t teletextReverseByte(uint8_t b) {
  uint8_t r=0;for(unsigned i=0;i<8;++i){r=uint8_t((r<<1)|(b&1));b>>=1;}return r;
}
inline constexpr std::array<uint8_t,2> teletextNetworkId(uint16_t id) {
  return {teletextReverseByte(uint8_t(id>>8)),teletextReverseByte(uint8_t(id))};
}
// VBI slicer slot layout as consumed by the original driver: 805277B8 returns
// slot = base + (index-1)*48, 80455070 requires slot[5] == 0x27 and copies the
// 44 bytes slot[4..47] into the teletext core ring; the core then reads MRAG at
// ring offsets 2/3 (805C10E0), i.e. the 42-byte packet starts at slot[6].
// Bytes 0..3 are not copied; byte 4 is copied but the packet decoder 805C31E4
// never reads it. The model leaves all five zero.
inline constexpr unsigned vbiSlotBytes = 48, vbiPacketOffset = 6;
inline void writeVbiSlot(uint8_t* slot, const uint8_t* line) {
  std::memset(slot, 0, vbiSlotBytes);
  slot[5] = 0x27;
  std::memcpy(slot + vbiPacketOffset, line, 42);
}
// Hardware write index (0x1F206E79 | 0x6E7C<<8). The driver's empty test 805276B0
// consumes slots 1..W-1 (W==1 after a wrap means 1..slots), resets R=0 on W==0 and
// 80527C1C sets R=W on reset. Whether real hardware reports the slot in progress
// or the last finished one is unknown; the model reports the last slot it wrote
// (1-based), so the newest packet of a batch is consumed with the next batch.
// The register is the producer's only position state, so it survives snapshots.
inline constexpr uint32_t vbiNextSlot(uint32_t writeIndex, uint32_t slots) {
  return slots ? writeIndex % slots : 0;
}
inline constexpr uint32_t vbiWriteIndex(uint32_t nextSlot, uint32_t slots) {
  return nextSlot ? nextSlot : slots;
}
}
