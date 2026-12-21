#pragma once
// EXPLORATORY model of the MStar H.264 decoder (HVD) as the ORIGINAL movie player in the coprocessor image (resource 61) uses it
// (--exploratory-copro-media, docs/usb-movie.md). The decoder's own firmware and hardware are NOT emulated: this model answers the driver's
// protocol (image 0xA0000..0xB1000) and a host decoder (OpenH264, src/video/h264_video.hpp) produces the pictures. Every register, mailbox and
// shared-memory field below is read from the driver code; values the driver never explains are assumptions and marked as such.
//
// Blocks owned here, offsets from RIU 0x1F200000: 0x3600..0x36FF HVD, 0x0600..0x07FF VPU (the CPU that runs decoder firmware, shared with the
// MPEG-2 decoder: storage plus the command mailbox), 0x30C8..0x30EB VPU clock/bus status.
#include "video/h264_video.hpp"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <queue>
#include <string>
#include <vector>
namespace manta {
class Hvd {
public:
  static constexpr uint32_t kMiu1 = 0x08000000;
  static constexpr uint64_t kClock = 312000000;   // virtual timebase, as in Mpeg2Video
  uint8_t* ram = nullptr;
  size_t ramSize = 0;
  std::function<void(uint32_t, size_t)> ramWritten;
  std::function<uint64_t()> now;                  // virtual cycles
  std::function<void(const std::string&)> note;
  uint64_t starts = 0, packets = 0, packetBytes = 0, decoded = 0, shown = 0, dropped = 0, flushes = 0, badPackets = 0;

  static bool owns(uint32_t off, unsigned n) {
    return (off >= 0x3600 && off + n <= 0x3700) || (off >= 0x0600 && off + n <= 0x0800) || (off >= 0x30c8 && off + n <= 0x30ec);
  }
  uint32_t read(uint32_t off, unsigned n) {
    if (running_ && off >= 0x3600) tick();
    uint32_t v = 0;
    for (unsigned i = 0; i < n; ++i) v |= uint32_t(readByte(off + i)) << (8 * i);
    return v;
  }
  void write(uint32_t off, unsigned n, uint32_t v) {
    const uint16_t oldCtl = reg(0x3604), oldVpu = reg(0x7e0), oldEs = reg(0x3618), oldBbu = reg(0x365c);
    for (unsigned i = 0; i < n; ++i) store_[off + i] = uint8_t(v >> (8 * i));
    auto touched = [&](uint32_t r) { return off <= r && off + n > r; };
    if (touched(0x3604)) {                                       // bit 0 = software reset, bit 2 = reset finished
      if ((reg(0x3604) & 1) && !(oldCtl & 1)) stopFirmware();
      if (!(reg(0x3604) & 1) && (oldCtl & 1)) released_ = true;  // 0xACB8C clears it just before it starts the VPU
    }
    if (touched(0x7e0)) {                                        // bits 0 and 1 = VPU CPU running
      if ((reg(0x7e0) & 3) == 3 && (oldVpu & 3) != 3 && released_) startFirmware();
      if (!(reg(0x7e0) & 3)) stopFirmware();
    }
    if (touched(0x77c)) {                                        // VPU mailbox: argument (bit 1) first, then the command (bit 0)
      if (reg(0x77c) & 1) command(reg(0x76c) | uint32_t(reg(0x770)) << 16, reg(0x774) | uint32_t(reg(0x778)) << 16);
      setReg(0x77c, 0);
    }
    if (touched(0x3618) && (reg(0x3618) & 1) && !(oldEs & 1)) {  // latch the stream read pointer
      const uint32_t q = esRead_ >> 3; setReg(0x3618, uint16_t(1 | (q & 0x1ff) << 7)); setReg(0x361c, uint16_t(q >> 9));
    }
    if (touched(0x365c) && (reg(0x365c) & 1) && !(oldBbu & 1)) { if (running_) tick(); setReg(0x3660, uint16_t(bbuRead_)); }
    if (touched(0x363c)) {                                       // host mailbox 0: step display
      // 1 = show one picture and hold it, 0 = normal display again (the driver writes 1 before "play" for a step, 0 for a real play)
      if ((reg(0x363c) & 1) && running_) { step_ = hold_ = (reg(0x362c) & 1) != 0; anchored_ = false; tick(); }
      setReg(0x363c, 0);
    }
    if (touched(0x3640)) {
      const uint16_t c = reg(0x3640);
      if (c & 1) setReg(0x3644, reg(0x3644) & ~1u);
      if (c & 2) setReg(0x3644, reg(0x3644) & ~0x10u);
      if (c & 8) { bbuWrite_ = reg(0x3664); if (running_) tick(); }
      setReg(0x3640, c & ~0xbu);
    }
  }
  bool running() const { return running_; }
  bool hasPicture() const { return !picture_.empty(); }
  uint64_t serial() const { return serial_; }
  const MoviePicture& picture() const { return picture_; }

  // Firmware work that is due: decode ahead, then show the picture whose time has come. Cheap when nothing is due.
  void tick() {
    if (!running_ || (state_ != kPlay && state_ != kPause)) return;
    const uint64_t t = now ? now() : 0;
    decodeAhead();
    if (step_ && !display_.empty()) { step_ = false; show(display_.front()); display_.pop_front(); anchored_ = false; }
    if (state_ == kPlay && !hold_ && !display_.empty()) {
      if (!anchored_) { anchored_ = true; anchorCycles_ = t; anchorTs_ = display_.front().timestamp; }
      const uint64_t due = anchorTs_ + elapsedUnits(t - anchorCycles_);
      size_t n = 0;
      while (n < display_.size() && display_[n].timestamp <= due) ++n;
      if (n > 1) { dropped += n - 1; put32(188, uint32_t(dropped)); display_.erase(display_.begin(), display_.begin() + ptrdiff_t(n - 1)); n = 1; }
      if (n) { show(display_.front()); display_.pop_front(); }
    }
    if (display_.empty() && packetsPending() == 0) { if (!idle_) { idle_ = true; put32(64, 0x2000); } }   // idle count above the driver's limit 0x1388
    else if (idle_) { idle_ = false; put32(64, 0); }
    put16(168, 0); put16(170, uint16_t(display_.size()));
  }

private:
  static constexpr uint32_t kInit = 0x1000, kPlay = 0x2000, kPause = 0x3000, kStop = 0x4000;
  static constexpr size_t kAhead = 6;             // pictures decoded ahead (ASSUMPTION: the real count depends on the frame buffer size)
  uint8_t store_[0x3800] = {};
  bool running_ = false, released_ = false, step_ = false, hold_ = false, idle_ = false, dataEnd_ = false, finished_ = false, anchored_ = false, infoSent_ = false;
  uint32_t shm_ = 0, fw_ = 0, esBase_ = 0, bbuBase_ = 0, esSize_ = 0, bbuCount_ = 0x200, frameBuffer_ = 0, frameBufferSize_ = 0, state_ = 0;
  uint32_t bbuRead_ = 0, bbuWrite_ = 0, ptsRead_ = 0, esRead_ = 0, unitsPerSecond_ = 90000;
  int speed_ = 1;
  uint64_t anchorCycles_ = 0, serial_ = 0, lastTs_ = 0;
  uint64_t anchorTs_ = 0;
  H264Video decoder_;
  H264StreamInfo sent_;
  std::deque<MoviePicture> display_;
  std::priority_queue<uint64_t, std::vector<uint64_t>, std::greater<>> stamps_;
  bool haveTs_ = false;
  MoviePicture picture_;
  std::map<uint32_t, uint32_t> written_;          // shared-memory words this model wrote last, so unchanged values cost nothing

  uint16_t reg(uint32_t r) const { return uint16_t(store_[r] | store_[r + 1] << 8); }
  void setReg(uint32_t r, unsigned v) { store_[r] = uint8_t(v); store_[r + 1] = uint8_t(v >> 8); }
  uint8_t readByte(uint32_t r) const {
    switch (r & ~1u) {
      case 0x3600: return (r & 1) ? 0x10 : 0x00;                                 // hardware id: bit 12 = H.264 (0xAAF74); AVS and RealVideo stay off
      case 0x3604: return uint8_t((reg(0x3604) | ((reg(0x3604) & 1) ? 4 : 0)) >> (8 * (r & 1)));
      case 0x3648: return 0;                                                     // host mailboxes are always free
      case 0x07a4: case 0x07a0: return 0;                                        // VPU host mailboxes free, no VPU reply pending
      case 0x30e0: case 0x30e8: return (r & 1) ? 0x02 : 0x00;                    // memory unit idle: (value & 0x3E00) == 0x200 (0xA30D8)
      default: return store_[r];
    }
  }
  uint32_t get32(uint32_t a) const { uint32_t v = 0; if (uint64_t(a) + 4 <= ramSize) std::memcpy(&v, ram + a, 4); return v; }
  void dram(uint32_t a, const void* p, unsigned n) {
    if (uint64_t(a) + n > ramSize) return;
    std::memcpy(ram + a, p, n); if (ramWritten) ramWritten(a, n);
  }
  void put32(uint32_t field, uint32_t v) {
    auto [it, fresh] = written_.try_emplace(field, v);
    if (!fresh && it->second == v) return;
    it->second = v; dram(shm_ + field, &v, 4);
  }
  void put16(uint32_t field, uint16_t v) {
    auto [it, fresh] = written_.try_emplace(field, v);
    if (!fresh && it->second == v) return;
    it->second = v; dram(shm_ + field, &v, 2);
  }
  void put8(uint32_t field, uint8_t v) { dram(shm_ + field, &v, 1); }
  void setState(uint32_t s) { state_ = s; setReg(0x364c, s); setReg(0x3650, 0); setReg(0x3644, reg(0x3644) | 1u); }
  uint32_t packetsPending() const { return (bbuWrite_ + bbuCount_ - bbuRead_) % bbuCount_; }
  uint32_t ptsWritePointer() const { return shm_ + 0x400; }   // two free words behind the shared structure (0x168 bytes); the driver only needs their addresses
  uint32_t ptsReadPointer() const { return shm_ + 0x404; }

  void startFirmware() {
    fw_ = (reg(0x7e8) | uint32_t(reg(0x7ec)) << 16) << 3;                        // 0xA23E0: physical address / 8
    if (fw_ >= ramSize || ramSize - fw_ < 0x80000) { say("HVD start refused: firmware address %08x outside DRAM", fw_); return; }
    shm_ = fw_ + 0x7d000;
    written_.clear();
    const uint32_t codec = get32(shm_);
    if (codec != 0) { say("HVD start refused: codec type %u is not H.264", codec); return; }
    const uint32_t bank = fw_ & kMiu1, table = (reg(0x3624) | uint32_t(reg(0x3628)) << 16) << 3, es = (reg(0x3608) | uint32_t(reg(0x360c)) << 16) << 3;
    // Buffer registers are relative to their DRAM bank. The driver keeps the packet table at firmware + 0x78000 when the stream buffer is in the
    // same bank as the firmware, else it copies the table next to the stream buffer (0xACBD8), which tells the bank.
    const uint32_t esBank = table == (fw_ - bank) + 0x78000 ? bank : bank ^ kMiu1;
    bbuBase_ = table + esBank; esBase_ = es + esBank; esSize_ = (reg(0x3610) | uint32_t(reg(0x3614)) << 16) << 3; bbuCount_ = uint32_t(reg(0x3680)) + 1;
    if (!esSize_ || esBase_ >= ramSize || ramSize - esBase_ < esSize_ || uint64_t(bbuBase_) + 8ull * bbuCount_ > ramSize) {
      say("HVD start refused: stream buffer %08x size %x table %08x", esBase_, esSize_, bbuBase_); return;
    }
    frameBuffer_ = get32(shm_ + 4); frameBufferSize_ = get32(shm_ + 8);
    say("HVD firmware start: fw %08x stream %08x+%x table %08x frames %08x+%x", fw_, esBase_, esSize_, bbuBase_, frameBuffer_, frameBufferSize_);
    ++starts; running_ = true; released_ = false;
    bbuRead_ = bbuWrite_ = ptsRead_ = esRead_ = 0; setReg(0x3664, 0); setReg(0x3660, 0);
    step_ = hold_ = dataEnd_ = finished_ = anchored_ = infoSent_ = idle_ = haveTs_ = false; speed_ = 1; unitsPerSecond_ = 90000; lastTs_ = 0;
    decoder_.reset(); display_.clear(); stamps_ = {}; picture_ = {};
    packets = packetBytes = decoded = shown = dropped = 0;
    const uint32_t zero = 0; dram(ptsWritePointer(), &zero, 4); dram(ptsReadPointer(), &zero, 4);
    put32(172, 0x80000000u | ptsWritePointer()); put32(176, 0x80000000u | ptsReadPointer()); put32(180, 0);
    put32(156, 0xc0);                              // firmware version: ASSUMPTION, only "release build, no debug messages" (bits 7 and 6)
    put32(160, 0x00130987);                        // interface version: the driver wants 0x13 in the upper half and prints 0x987 as its own
    setReg(0x3644, 0);
    setState(kInit);
    put8(148, 1);                                  // init done, last: the driver polls it
  }
  void stopFirmware() {
    if (running_) say("HVD firmware stop after %llu pictures decoded, %llu shown", (unsigned long long)decoded, (unsigned long long)shown);
    running_ = false; state_ = 0; display_.clear(); stamps_ = {};
    if (!picture_.empty()) { picture_ = {}; ++serial_; }
  }
  void command(uint32_t cmd, uint32_t arg) {
    if (!running_) { say("HVD command %x (%x) while stopped", cmd, arg); return; }
    say("HVD command %x (%x)", cmd, arg);
    switch (cmd) {
      case 0x20102: if (state_ != kPlay) anchored_ = false; setState(kPlay); tick(); break;
      case 0x20103: setState(kPause); break;
      case 0x20104: setState(kStop); break;
      case 0x20105: decodeOne(); break;
      case 0x20106: flush(); break;
      // Time unit of the picture times. The movie player sends 2 and then works in ms: it sets its clock to 90 x the time read here (0x64394..) and
      // compares sound time stamps in ms with that clock / 90 (0x10BD8). ASSUMPTION: 0 = 90 kHz and every other value = ms.
      case 0x20206: unitsPerSecond_ = arg ? 1000 : 90000; break;
      case 0x20302: speed_ = int(arg) == 0 ? 1 : int(arg); anchored_ = false; break;   // display speed: n = n times faster, -n = n times slower
      case 0x20308: dataEnd_ = arg != 0; tick(); break;                          // no more data will follow
      default: break;                              // accepted and logged; no visible effect in this model
    }
  }
  void flush() {
    ++flushes;
    std::vector<MoviePicture> held; decoder_.finish(held);
    display_.clear(); stamps_ = {}; bbuRead_ = bbuWrite_; anchored_ = haveTs_ = finished_ = false;
    const uint32_t w = get32(ptsWritePointer()); ptsRead_ = w; dram(ptsReadPointer(), &w, 4);
    put32(180, 0); put32(64, 0x2000); idle_ = true; put16(170, 0);
  }
  uint64_t elapsedUnits(uint64_t cycles) const {
    uint64_t u = cycles / kClock * unitsPerSecond_ + cycles % kClock * unitsPerSecond_ / kClock;
    return speed_ > 1 ? u * unsigned(speed_) : speed_ < -1 ? u / unsigned(-speed_) : u;
  }
  uint32_t period() const { const unsigned f = decoder_.info().milliFps; return uint32_t(uint64_t(unitsPerSecond_) * 1000 / (f ? f : 25000)); }
  void decodeAhead() {
    while (display_.size() < kAhead && packetsPending()) decodeOne();
    if (dataEnd_ && !finished_ && !packetsPending()) { finished_ = true; std::vector<MoviePicture> out; decoder_.finish(out); accept(out); }
  }
  void decodeOne() {
    if (!packetsPending()) return;
    uint8_t e[8] = {}; std::memcpy(e, ram + bbuBase_ + 8 * bbuRead_, 8);          // layout from 0xADD84
    const uint32_t size = e[0] | uint32_t(e[1]) << 8 | uint32_t(e[2] & 0x1f) << 16;
    const uint32_t at = uint32_t(e[2] >> 5) | uint32_t(e[3]) << 3 | uint32_t(e[4]) << 11 | uint32_t(e[5] & 0xf) << 19;
    const uint32_t stamp = get32(fw_ + 0x70000 + 16 * ptsRead_ + 4);
    bbuRead_ = (bbuRead_ + 1) % bbuCount_; ptsRead_ = (ptsRead_ + 1) & 0x7ff;
    dram(ptsReadPointer(), &ptsRead_, 4);
    if (!size || at >= esSize_ || size > esSize_ - at) { ++badPackets; if (size) say("HVD packet outside the stream buffer: %x+%x", at, size); return; }
    ++packets; packetBytes += size; esRead_ = at + size;
    const uint8_t* p = ram + esBase_ + at;
    if (packets <= 4) say("HVD packet %u: offset %x size %x time %d data %02x%02x%02x%02x%02x", unsigned(packets), at, size, int(stamp), p[0], p[1], p[2], p[3], p[4]);
    if (stamp != 0xffffffffu) stamps_.push(stamp);
    std::vector<MoviePicture> out;
    decoder_.feed({p, size}, stamp, out);
    accept(out);
  }
  // Pictures leave the decoder in display order. The player may give decode times instead of display times, so each picture takes the smallest
  // time stamp still unused, which is the same thing for display times.
  void accept(std::vector<MoviePicture>& out) {
    if (decoder_.haveInfo() && (!infoSent_ || !(decoder_.info() == sent_))) sendInfo();
    for (auto& p : out) {
      uint64_t ts = haveTs_ ? lastTs_ + period() : 0;
      if (!stamps_.empty()) { ts = stamps_.top(); stamps_.pop(); if (haveTs_ && ts <= lastTs_) ts = lastTs_ + 1; }
      haveTs_ = true; lastTs_ = p.timestamp = ts;
      ++decoded; frameInfo(0x78, p); display_.push_back(std::move(p));
    }
    put32(48, uint32_t(decoded)); put32(52, uint32_t(decoder_.errors()));
    if (decoded) put8(150, 1);
  }
  void sendInfo() {
    const auto& s = decoder_.info(); sent_ = s; infoSent_ = true;
    if (!s.frameMbsOnly) say("HVD stream is interlaced (field coding): not supported by the host decoder, no pictures (profile %u)", s.profile);
    uint8_t d[0x1c] = {};
    auto h = [&](unsigned o, unsigned v) { d[o] = uint8_t(v); d[o + 1] = uint8_t(v >> 8); };
    h(0, s.codedWidth); h(2, s.codedHeight);
    const uint32_t fps = s.milliFps; std::memcpy(d + 4, &fps, 4);
    d[9] = s.frameMbsOnly ? 0 : 1; h(12, s.sarWidth); h(14, s.sarHeight);
    h(16, s.cropRight); h(18, s.cropLeft); h(20, s.cropBottom); h(22, s.cropTop); h(24, s.codedWidth);
    dram(shm_ + 16, d, sizeof d);
    setReg(0x3644, reg(0x3644) | 0x10u);           // "display info changed" mailbox
    say("HVD stream: %ux%u profile %u level %u %u mfps", s.codedWidth, s.codedHeight, s.profile, s.level, s.milliFps);
  }
  // Frame description (0x1C bytes). The picture itself stays in the host: the real tile layout of the frame buffer is unknown, so nothing is
  // written there and the presenter takes picture() instead.
  void frameInfo(uint32_t field, const MoviePicture& p) {
    const auto& s = decoder_.info();
    const uint32_t luma = s.codedWidth * s.codedHeight, frame = luma * 3 / 2, slots = frame && frameBufferSize_ >= frame ? std::min(frameBufferSize_ / frame, 16u) : 1;
    const uint32_t base = frameBuffer_ + uint32_t(decoded % slots) * frame, ts = uint32_t(p.timestamp);
    uint8_t d[0x1c] = {};
    const uint32_t chroma = base + luma; std::memcpy(d, &base, 4); std::memcpy(d + 4, &chroma, 4); std::memcpy(d + 8, &ts, 4);
    d[22] = uint8_t(s.codedWidth); d[23] = uint8_t(s.codedWidth >> 8); d[24] = uint8_t(p.width); d[25] = uint8_t(p.width >> 8); d[26] = uint8_t(p.height); d[27] = uint8_t(p.height >> 8);
    dram(shm_ + field, d, sizeof d);
  }
  void show(MoviePicture& p) {
    frameInfo(0x5c, p); put32(100, uint32_t(p.timestamp)); put32(220, uint32_t(++shown));
    if (shown == 1) put8(149, 1);
    picture_ = std::move(p); ++serial_;
  }
  template <class... A> void say(const char* f, A... a) { if (!note) return; char b[200]; std::snprintf(b, sizeof b, f, a...); note(b); }
};
}  // namespace manta
