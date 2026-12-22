#pragma once
// EXPLORATORY MVD (MPEG-2 decoder) command interface as the coprocessor's movie player drives it (--exploratory-copro-media).
// The decoder has its own firmware, which is not emulated; this answers the mailbox the player's driver (image 0x93000..0xA3000) polls:
//   0x2201 bit 1  command accepted / reset done (0x9FB94, 0x9F1F0)
//   0x2204        command, written last (0x9FD84)
//   0x2208,09,0C,0D,10,11  six argument bytes in, six result bytes out (0x9FCEC..0x9FF0C)
// Buffer commands carry address/8. Which buffer is which comes from the driver's own messages (0xCE85F..): 0x57 VOL info, 0x58 frame info,
// 0x55 DivX info; 0x10/0x11 bitstream buffer start/end (0xCEAAB). The addresses are relative to the decoder's memory bank (MIU1).
// tick() moves the decoder model (video/mpeg2_video) and fills the buffers the way the driver's getters read them:
//   frame info +0x00 picture counter (0x95FBC), +0x48 step finished (0x98B58), +0x54 everything shown (0x9A49C), +0x6F first frame ready
//   (0x98728), +0x50 finished-command bits (0x9CCB4), +0x88 next PTS (0x98024); VOL info +4/+8 size, +0x10 frame rate code, +0x20/+0x21 pixel aspect ratio.
// ASSUMPTIONS (no decoder firmware evidence): pictures follow the stream's frame rate on the emulator's clock, not PTS/STC sync; the buffer level
// counts transport payload bytes (PES headers included).
#include "video/mpeg2_video.hpp"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>
namespace manta {
class MvdCopro {
public:
  using Args = uint8_t[6];
  std::function<uint64_t()> now;         // virtual 312 MHz clock
  std::function<void()> clockMoved;      // the picture clock was restarted (the sound output follows it)
  uint8_t* bank = nullptr;               // the decoder's memory bank
  size_t bankSize = 0;
  Mpeg2Video video;
  bool active = false;                   // the player owns the decoder
  bool held = false;                     // paused, or waiting after a single step
  uint64_t commands = 0;
  std::vector<std::string> log;          // first 400 commands, for the summary

  static bool owns(uint32_t off, unsigned n) { return off >= 0x2200 && off + n <= 0x2240; }
  uint32_t read(uint32_t off, unsigned n) const {
    uint32_t v = 0;
    for (unsigned i = 0; i < n; ++i) {
      const uint32_t r = off + i - 0x2200;
      v |= uint32_t(r == 1 ? regs_[1] | 2 : regs_[r]) << (8 * i);
    }
    return v;
  }
  void write(uint32_t off, unsigned n, uint32_t v) {
    for (unsigned i = 0; i < n; ++i) regs_[off + i - 0x2200] = uint8_t(v >> (8 * i));
    if (off <= 0x2204 && off + n > 0x2204) command(regs_[4]);
  }
  // The player started or resumed the decoder and it has not run dry.
  bool running() const { return active && !held && video.hasPicture(); }
  void release() { active = false; }     // the main CPU took the decoder back
  void tick() {
    if (!active) return;
    const uint64_t t = now();
    if (stepping_) {
      if (!video.step(t)) return;
      stepping_ = false; stepDone_ = true; hold(true);
    } else video.advance(t);
    if (video.serial() != seen_) { seen_ = video.serial(); publish(); }
    const bool finished = lastFrameShow_ && seen_ && video.queued() == 0;
    // Command state word, bit 3: all buffers empty (IsAllBufferEmpty, 0x9CFA4). The player waits for it after a flush.
    const uint8_t state = uint8_t((doneBits_ & ~8u) | (video.queued() ? 0 : 8));
    if (state != doneBits_) { doneBits_ = state; put8(frameInfo_ + 0x50, state); }
    if (finished != finished_) { finished_ = finished; put8(frameInfo_ + 0x54, finished); }
  }
private:
  uint8_t regs_[0x40] = {};
  uint32_t volInfo_ = 0, frameInfo_ = 0, streamStart_ = 0, streamEnd_ = 0, doneBits_ = 0;
  uint64_t seen_ = 0;
  bool stepping_ = false, stepDone_ = false, syncOn_ = false, lastFrameShow_ = false, finished_ = false;

  void put8(uint32_t a, uint8_t v) { if (a < bankSize) bank[a] = v; }
  void put32(uint32_t a, uint32_t v) { if (a + 4 <= bankSize) std::memcpy(bank + a, &v, 4); }
  // Decoder state as the original driver decodes it (table 0x129F30): 0 idle, 1 searching a sequence, 3 decoding, 5 waiting for the display,
  // 17 searching a start code. ASSUMPTION: which state the real firmware reports when; the player only tests for idle and 17.
  uint8_t status() const { return !active ? 0 : held ? 5 : video.queued() == 0 ? 17 : video.hasPicture() ? 3 : 1; }
  void hold(bool on) { if (held != on) { held = on; video.hold(on, now()); if (!on && clockMoved) clockMoved(); } }
  void publish() {
    if (volInfo_) {
      static constexpr unsigned period[9] = {0, 1126125, 1125000, 1080000, 900900, 900000, 540000, 450450, 450000};   // MPEG-2 frame_rate_code
      const auto* code = std::find(period + 1, period + 9, video.framePeriod());
      const uint32_t rate = code == period + 9 ? 3 : uint32_t(code - period);
      put32(volInfo_ + 4, video.width()); put32(volInfo_ + 8, video.height());
      put8(volInfo_ + 0x10, uint8_t(rate)); put8(volInfo_ + 0x11, video.progressive());
      put8(volInfo_ + 0x20, uint8_t(video.pixelWidth())); put8(volInfo_ + 0x21, uint8_t(video.pixelHeight()));   // printed as "Par(%dx%d)"
      put8(volInfo_ + 0x15, 1);                    // first picture shown (MDrv_MVD_Is1stFrmRdy, 0x98180)
      put32(volInfo_ + 0x28, rate);
    }
    if (!frameInfo_) return;
    put32(frameInfo_, uint32_t(seen_));
    put8(frameInfo_ + 0x48, stepDone_);
    put8(frameInfo_ + 0x6f, 1);
    put32(frameInfo_ + 0x88, video.shownPts() + video.framePeriod() / 300);
  }
  void command(uint8_t c) {
    static constexpr uint8_t at[6] = {0x08, 0x09, 0x0c, 0x0d, 0x10, 0x11};
    uint8_t a[6]; for (int i = 0; i < 6; ++i) a[i] = regs_[at[i]];
    ++commands;
    char b[96]; std::snprintf(b, sizeof b, "MVD %02x %02x %02x %02x %02x %02x %02x", c, a[0], a[1], a[2], a[3], a[4], a[5]);
    if (log.size() < 400 && c != last_) log.push_back(b);   // polls repeat
    last_ = c;
    const uint32_t arg = a[0] | a[1] << 8 | a[2] << 16 | uint32_t(a[3]) << 24;
    const auto reply = [&](uint32_t v) { for (int i = 0; i < 4; ++i) a[i] = uint8_t(v >> (8 * i)); a[4] = a[5] = 0; };
    switch (c) {
      case 0x74: reply(1); break;                  // interface version, compared with 1 (0xA01E0)
      case 0x5e:                                   // firmware version, compared with the header's (0xA0254): a freshly started decoder
        reply(0x11114237u);
        video.reset(); active = true; held = stepping_ = stepDone_ = syncOn_ = lastFrameShow_ = finished_ = false; seen_ = video.serial(); doneBits_ = 0;
        break;
      case 0x57: volInfo_ = arg << 3; put8(volInfo_ + 0x15, 0); break;
      case 0x58: frameInfo_ = arg << 3; break;
      case 0x10: streamStart_ = arg << 3; break;
      case 0x11: streamEnd_ = arg << 3; if (streamEnd_ > streamStart_) video.setBuffer((streamEnd_ - streamStart_) / 184); break;
      case 0x0a: syncOn_ = a[0]; break;            // time stamp sync on/off (0x979F8)
      case 0x0d: a[0] = syncOn_; a[1] = running(); break;   // sync on, sync reached (0x97E28)
      case 0x1b: stepping_ = true; stepDone_ = false; put8(frameInfo_ + 0x48, 0); break;    // show one picture, then wait (0x98BE4)
      case 0x1f: if (a[0]) { stepping_ = false; hold(true); } else if (!stepping_) hold(false); break;   // 1 pause (0x987B8), 0 resume (0xA13D8)
      case 0x32: reply(video.shownPts()); break;   // 90 kHz time of the shown picture (0x97F1C)
      case 0x3b: {                                 // bitstream buffer, in 8-byte units: 1 read position (0x99F14), 2 fill level (0x9A048)
        const uint32_t size = streamEnd_ - streamStart_;
        if (a[0] == 2) reply(uint32_t(std::min<uint64_t>(video.bytesIn() - video.bytesOut(), size)) >> 3);
        else if (a[0] == 1) reply((streamStart_ + (size ? uint32_t(video.bytesOut() % size) : 0)) >> 3);
        break;
      }
      case 0x34: a[1] = status(); break;           // 0x982DC
      case 0x7a: video.flush(); break;             // drop the buffered stream (0x98E0C, sent by the driver's flush 0x99770)
      case 0x88: lastFrameShow_ = a[0]; break;     // keep the last frame at the end of the file (0x9A2C4)
      default: break;
    }
    for (int i = 0; i < 6; ++i) regs_[at[i]] = a[i];
  }
  uint8_t last_ = 0;
};
}  // namespace manta
