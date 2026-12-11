// Sunplus SPHE8600 (MIPS32r2 LE, eCos) runner for Cultraview CV9202 firmware (Manta LED4202 / Shivaki STV-24LED14). EXPLORATORY.
// Supports:
//   --gpu                  SUNPLUS GPU command FIFO (LUT8 + 16bpp + 32bpp + auto OSD surface detection)
//   --frontend-shm NAME    Windows shared memory live display + stdin KEY/PAUSE/RESUME/QUIT protocol (Manta Control Centre)
//   --nvram FILE           Persistent SPI NOR flash overlay (4KB sector erase + page program saved on exit)
//   --clut-addr HEX        Optional CLUT address override (auto-scanned if omitted)
//   --key-fn HEX           Event post function address (Manta LED4202: 0x80cee834, Shivaki: 0x80d42c34)
#include "cpu/engine.hpp"
#include "sunplus_gpu.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#endif
using namespace manta;

static constexpr uint32_t REG_BASE = 0x1FFE0000, REG_SIZE = 0x20000, UART_DATA = REG_BASE + 0x900, UART_STAT = REG_BASE + 0x904;

struct Hyp { uint32_t value, mask; std::string note; };
struct Stop { std::string why; };
struct HostCall { uint32_t fn, a0, a1; uint64_t at; bool done = false; };

#ifdef _WIN32
static constexpr uint32_t kShmMagic = 0x4154'4e4d;   // "MNTA"
static constexpr size_t kShmHeader = 1024;
static constexpr size_t kShmMaxPixels = 1920 * 1080;
struct ShmHeader {
  uint32_t magic, version;
  volatile uint32_t seqBegin;
  volatile uint32_t seqEnd;
  uint32_t width, height;
  volatile uint32_t flags;
  uint32_t reserved;
  uint64_t checksum;
  char label[256];
  char description[480];
  char status[64];
};
static_assert(sizeof(ShmHeader) <= kShmHeader);
#endif

static uint32_t lookupSunplusKey(const std::string& fn) {
  if (fn.rfind("0x", 0) == 0 || fn.rfind("0X", 0) == 0)
    return uint32_t(std::strtoul(fn.c_str(), nullptr, 16));
  static const std::map<std::string, uint32_t> kMap = {
    {"POWER", 0x1017}, {"UP", 0x1018}, {"DOWN", 0x1019}, {"LEFT", 0x101a}, {"RIGHT", 0x101b},
    {"OK", 0x101c}, {"ENTER", 0x101c}, {"VOL_UP", 0x101f}, {"VOL+", 0x101f}, {"VOLUP", 0x101f},
    {"VOL_DOWN", 0x1020}, {"VOL-", 0x1020}, {"VOLDOWN", 0x1020}, {"MENU", 0x1021},
    {"EXIT", 0x1043}, {"SOURCE", 0x1047}, {"INPUT", 0x1047},
    {"CH_UP", 0x101d}, {"CH+", 0x101d}, {"CH_DOWN", 0x101e}, {"CH-", 0x101e},
    {"MUTE", 0x1022}, {"INFO", 0x1023}, {"EPG", 0x103f},
    {"DIGIT_0", 0x100c}, {"DIGIT_1", 0x100d}, {"DIGIT_2", 0x100e}, {"DIGIT_3", 0x100f}, {"DIGIT_4", 0x1010},
    {"DIGIT_5", 0x1011}, {"DIGIT_6", 0x1012}, {"DIGIT_7", 0x1013}, {"DIGIT_8", 0x1014}, {"DIGIT_9", 0x1015},
    {"SMART_P", 0x1055}, {"SMART_S", 0x1056}, {"SLEEP", 0x1057}, {"TTX", 0x1044},
  };
  auto it = kMap.find(fn);
  return it != kMap.end() ? it->second : 0;
}

struct M {
  Engine eng;
  std::vector<uint8_t> ram;
  std::string uart, uartLine;
  bool liveUart = false;
  std::map<uint32_t, uint32_t> written;
  std::map<std::pair<uint32_t, uint32_t>, std::pair<uint32_t, uint64_t>> writes;
  std::vector<uint32_t> writeOrder;
  bool traceWrites = false;
  std::map<uint32_t, Hyp> hyp; std::map<uint32_t, Hyp> orHyp; std::map<uint32_t, Hyp> clrHyp; std::map<uint32_t, uint64_t> hypUsed; uint64_t readbackUsed = 0;
  std::map<uint32_t, std::pair<uint32_t, uint64_t>> zeroReads; std::vector<uint32_t> zeroOrder;
  bool readback = false, unknownZero = false; uint64_t pollLimit = 300000, maxBlocks = 0, blocks = 0; uint32_t cpi = 1;
  uint32_t ring[64] = {}; unsigned ringPos = 0; bool ringFilled = false;
  std::string stop; std::map<uint32_t, int> watch; std::vector<std::string> watchLog;
  std::vector<uint8_t> flash;
  std::set<uint32_t> dirtySectors;
  bool flashWriteEnable = false, nvramEnabled = false;
  uint32_t cachedClut = 0;
  uint32_t spiId9f = 0x001740EF, spiId90 = 0x000017EF;
  // SPHE8600 HW_HUFF_JR (0xBFFE3800) hardware DEFLATE decompressor + 16-bit rotate-XOR descrambler
  uint16_t huffSram[512] = {};
  uint32_t huffPtr = 0, huffLitCnt = 0, huffDistCnt = 0, huffStatus = 0;
  int lastVec = -1; uint32_t pendReg = 0, pendBit = 0; int pendLeft = 0;
  uint64_t lastKickBlocks = 0, lastKeyBlocks = 0;
  std::deque<uint32_t> pendingKeys;
  std::deque<char> rxq; std::vector<std::pair<uint64_t, std::string>> uartIn;
  std::vector<uint8_t> bestScreen; uint64_t bestNz = 0, bestKick = 0;
  std::map<uint32_t, std::pair<uint32_t, uint64_t>> thr;
  SunplusGpu gpu; bool gpuOn = false; uint32_t gpuLastWp = 0; uint64_t gpuKicks = 0;
  int uartPcLog = 0; bool irqClearReq = false; uint64_t irqInjected = 0;
  std::string trigText; std::vector<uint32_t> snap;
  uint32_t spLo = 0, spHi = 0; std::deque<uint32_t> spRing;
  size_t hotN = 0; std::map<uint32_t, uint64_t> hot;
  uint32_t sfDefault = 4; uint64_t sfLast = 0; uint32_t sfFn = 0, sfReg = 0; uint32_t sfExpect[4] = {0,0,0,0}; uint64_t sfUses = 0; int sfReadsLeft = 0;
  uint32_t bgFn = 0; uint8_t bgR = 16, bgG = 20, bgB = 28;
  std::vector<uint32_t> udelayFns; uint32_t udelayTicksPerUs = 216;
  uint32_t factoryFn = 0;   // firmware's "set current page" (Manta 0x8004fab0); enables the SOURCE,2,5,8,0 factory-menu shortcut
  uint32_t consecAddr = 0xFFFFFFFF; uint64_t consecCount = 0; std::map<uint32_t, uint64_t> rbReads;
  uint64_t idleWakes = 0; uint64_t appBlocks = 0; uint32_t appFirst = 0, appLast = 0; uint32_t appBase = 0x809e2400, appEnd = 0x83000000;
  uint64_t spiReads = 0, spiIds = 0, spiWrites = 0, spiErases = 0, spiOther = 0; std::map<uint32_t, uint64_t> spiOps;
  uint32_t clutAddr = 0;
  uint32_t osdAddrOverride = 0; int osdWOverride = 1216, osdHOverride = 660;
  uint32_t lastBlock() const { return ring[(ringPos + 63) & 63]; }
};

static uint32_t autoDetectClut(M& m) {
  if (m.clutAddr) return m.clutAddr & 0x1fffffffu;
  if (m.cachedClut) return m.cachedClut;
  // Scan RAM for the SPHE8600 DirectFB LUT8 palette (256 x ARGB8888, entry 0 = transparent magenta 0x00ff00ff, followed by opaque grey/UI entries)
  const uint8_t* r = m.ram.data();
  const size_t sz = m.ram.size();
  for (size_t off = 0x04000000; off + 1024 <= sz; off += 4) {
    if (r[off] == 0x00 && r[off + 1] == 0xff && r[off + 2] == 0x00 && r[off + 3] == 0xff) {
      int opaque = 0;
      for (int i = 1; i < 64; ++i) if (r[off + i * 4] >= 0x80) ++opaque;
      if (opaque >= 48) { m.cachedClut = uint32_t(off); return m.cachedClut; }
    }
  }
  return 0;
}

static void loadNvramOverlay(M& m, const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return;
  char magic[8] = {};
  f.read(magic, 8);
  if (std::memcmp(magic, "SPNV0001", 8) != 0) return;
  uint32_t count = 0;
  f.read(reinterpret_cast<char*>(&count), 4);
  for (uint32_t i = 0; i < count && f; ++i) {
    uint32_t sec = 0;
    f.read(reinterpret_cast<char*>(&sec), 4);
    uint8_t buf[4096];
    f.read(reinterpret_cast<char*>(buf), 4096);
    if (f && size_t(sec) * 4096 + 4096 <= m.flash.size()) {
      std::memcpy(m.flash.data() + size_t(sec) * 4096, buf, 4096);
      m.dirtySectors.insert(sec);
    }
  }
}

static void saveNvramOverlay(const M& m, const std::string& path) {
  if (path.empty() || m.dirtySectors.empty()) return;
  std::ofstream f(path, std::ios::binary);
  if (!f) return;
  f.write("SPNV0001", 8);
  uint32_t count = uint32_t(m.dirtySectors.size());
  f.write(reinterpret_cast<const char*>(&count), 4);
  for (uint32_t sec : m.dirtySectors) {
    if (size_t(sec) * 4096 + 4096 > m.flash.size()) continue;
    f.write(reinterpret_cast<const char*>(&sec), 4);
    f.write(reinterpret_cast<const char*>(m.flash.data() + size_t(sec) * 4096), 4096);
  }
}

static void runHwHuff(M& m) {
  const uint32_t srcPhys = (((m.written[0x3804] & 0xffffu) << 16) | (m.written[0x3808] & 0xffffu)) & 0x1fffffffu;
  const uint32_t endPhys = (((m.written[0x380c] & 0xffffu) << 16) | (m.written[0x3810] & 0xffffu)) & 0x1fffffffu;
  const uint32_t dstPhys = (((m.written[0x386c] & 0xffffu) << 16) | (m.written[0x3870] & 0xffffu)) & 0x1fffffffu;
  const uint32_t startBit = m.written[0x3818] & 0x7fffu;
  const uint32_t blkSize = m.written[0x3828] & 0xffffu;
  const uint32_t blkCnt = m.written[0x382c] & 0xffffu;
  const uint32_t startByte = startBit >> 3;
  if (srcPhys + startByte >= m.ram.size() || endPhys > m.ram.size() || endPhys <= srcPhys + startByte || dstPhys >= m.ram.size()) {
    m.huffStatus = 0x0020; m.written[0x3824] = 0; return;
  }
  const size_t payBytes = endPhys - (srcPhys + startByte);
  std::vector<uint8_t> plain(payBytes + 4, 0);
  auto rol16 = [](uint16_t v, unsigned r) -> uint16_t { return uint16_t((v << r) | (v >> (16 - r))); };
  uint16_t prevHw = 0;
  for (size_t i = 0; i + 1 < payBytes; i += 2) {
    uint16_t hw = uint16_t(m.ram[srcPhys + startByte + i]) | (uint16_t(m.ram[srcPhys + startByte + i + 1]) << 8);
    uint16_t p = (i == 0) ? hw : uint16_t(hw ^ ((prevHw & 0x0100u) ? rol16(prevHw, 1) : rol16(prevHw, 15)));
    plain[i] = uint8_t(p & 0xff); plain[i + 1] = uint8_t(p >> 8);
    prevHw = hw;
  }
  if (payBytes & 1) plain[payBytes - 1] = m.ram[srcPhys + startByte + payBytes - 1];

  size_t bitPos = startBit & 7u;
  const size_t maxBits = payBytes * 8;
  auto readBit = [&]() -> uint32_t {
    if (bitPos >= maxBits) return 0;
    uint32_t b = (plain[bitPos >> 3] >> (bitPos & 7)) & 1u;
    ++bitPos;
    return b;
  };
  auto readBits = [&](int n) -> uint32_t {
    uint32_t v = 0;
    for (int i = 0; i < n; ++i) v |= readBit() << i;
    return v;
  };
  auto decodeSym = [&](uint32_t valBase, uint32_t minBase, uint32_t vpBase, uint32_t totalSyms) -> int {
    uint32_t code = 0;
    for (int len = 1; len <= 15; ++len) {
      code = (code << 1) | readBit();
      uint32_t vp = m.huffSram[vpBase + len - 1];
      uint32_t vpNext = (len < 15) ? m.huffSram[vpBase + len] : totalSyms;
      if (vpNext > vp) {
        uint32_t mc = m.huffSram[minBase + len - 1];
        uint32_t cnt = vpNext - vp;
        if (code >= mc && code < mc + cnt) return int(m.huffSram[valBase + vp + (code - mc)]);
      }
    }
    return -1;
  };

  static const uint16_t kLenBase[29] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
  static const uint8_t  kLenExt[29]  = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
  static const uint16_t kDistBase[30]= {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
  static const uint8_t  kDistExt[30] = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};

  const size_t maxOut = std::min<size_t>(size_t(blkSize ? blkSize : 1024) * (blkCnt ? blkCnt : 1024), m.ram.size() - dstPhys);
  size_t outPos = 0;
  while (outPos < maxOut && bitPos < maxBits) {
    int sym = decodeSym(0x000, 0x180, 0x190, m.huffLitCnt);
    if (sym < 0 || sym == 256) break;
    if (sym < 256) {
      m.ram[dstPhys + outPos++] = uint8_t(sym);
    } else if (sym <= 285) {
      int idx = sym - 257;
      uint32_t ln = kLenBase[idx] + readBits(kLenExt[idx]);
      int ds = decodeSym(0x1c0, 0x1a0, 0x1b0, m.huffDistCnt);
      if (ds < 0 || ds >= 30) break;
      uint32_t dist = kDistBase[ds] + readBits(kDistExt[ds]);
      for (uint32_t k = 0; k < ln && outPos < maxOut; ++k) {
        uint8_t b = (dist > 0 && dist <= outPos) ? m.ram[dstPhys + outPos - dist] : 0;
        m.ram[dstPhys + outPos++] = b;
      }
    } else break;
  }
  const uint32_t consumedBytes = uint32_t(startByte + ((bitPos + 7) >> 3));
  m.written[0x381c] = consumedBytes >> 10;
  m.written[0x3820] = ((consumedBytes & 0x3ffu) << 3);
  m.written[0x3824] = 0;
  m.huffStatus = 0x0020; // bit 5 = block decode complete
  std::printf("[HW_HUFF] src=%08x(+%uB) -> dst=%08x out=%zu B (consumed=%u B)\n", srcPhys, startByte, dstPhys | 0x80000000u, outPos, consumedBytes);
  std::fflush(stdout);
}

static uint32_t regValue(M& m, uint32_t off, unsigned size) {
  const uint32_t base = off & ~3u, addr = REG_BASE + base;
  uint32_t val;
  const uint64_t consec = (base == m.consecAddr) ? ++m.consecCount : (m.consecAddr = base, m.consecCount = 1);
  if (m.sfFn && addr == m.sfReg) {
    if (m.sfReadsLeft > 0 || (m.blocks && m.blocks - m.sfLast < 3000)) { if (m.sfReadsLeft > 0) --m.sfReadsLeft; val = m.sfExpect[0] | (m.sfExpect[1] << 4) | (m.sfExpect[2] << 8) | (m.sfExpect[3] << 12); }
    else val = m.sfDefault * 0x1111u;
  }
  else if (m.pendLeft > 0 && base == m.pendReg) { val = m.pendBit; m.pendLeft = 0; m.eng.setIrqLines(0); }
  else if (base == 0x384C) { val = m.huffStatus; }
  else if (base == 0x3824) { val = 0; }
  else if (!m.flash.empty() && base >= 0xB00 && base < 0xB40) { val = m.written.count(base) ? m.written[base] : 0; if (base == 0xB08) val &= ~0x80u; }
  else if (addr == UART_DATA && !m.rxq.empty()) { val = uint8_t(m.rxq.front()); m.rxq.pop_front(); }
  else if (addr == UART_STAT) val = 0x41 | (m.rxq.empty() ? 0u : 2u);
  else if (auto h = m.hyp.find(addr); h != m.hyp.end()) { val = h->second.value & h->second.mask; ++m.hypUsed[addr]; }
  else if (m.readback && m.written.count(base)) {
    val = m.written[base]; ++m.readbackUsed;
    uint64_t& rc = m.rbReads[base]; ++rc;
    if (consec >= m.pollLimit) {
      char t[200]; std::snprintf(t, sizeof t, "stuck polling %08x (%llu reads) block %08x", addr | 0xA0000000u, (unsigned long long)rc, m.lastBlock());
      m.stop = t; throw Stop{t};
    }
  }
  else if (m.unknownZero) {
    auto it = m.zeroReads.find(base);
    if (it == m.zeroReads.end()) { it = m.zeroReads.emplace(base, std::make_pair(m.lastBlock(), uint64_t(0))).first; m.zeroOrder.push_back(base); }
    val = 0;
    ++it->second.second;
    if (consec >= m.pollLimit) {
      char b[200]; std::snprintf(b, sizeof b, "stuck polling %08x (%llu reads of unknown-zero) first %08x now %08x", addr | 0xA0000000u, (unsigned long long)it->second.second, it->second.first, m.lastBlock());
      m.stop = b; throw Stop{b};
    }
  } else {
    char b[160]; std::snprintf(b, sizeof b, "unmodelled register READ %08x (size %u) near block %08x", addr | 0xA0000000u, size, m.lastBlock());
    m.stop = b; throw Stop{b};
  }
  if (auto c = m.clrHyp.find(addr); c != m.clrHyp.end()) { val &= ~c->second.value; ++m.hypUsed[addr | 2]; }
  if (auto o = m.orHyp.find(addr); o != m.orHyp.end()) { val |= o->second.value; ++m.hypUsed[addr | 1]; }
  return (val >> ((off & 3) * 8)) & (size >= 4 ? 0xFFFFFFFFu : ((1u << (8 * size)) - 1));
}

static uint64_t mmioRead(uc_engine*, uint64_t off, unsigned size, void* user) {
  M& m = *static_cast<M*>(user);
  try { return regValue(m, uint32_t(off), size); }
  catch (const Stop&) { uc_emu_stop(m.eng.handle); return 0; }
}

static void mmioWrite(uc_engine*, uint64_t off, unsigned size, uint64_t value, void* user) {
  M& m = *static_cast<M*>(user);
  const uint32_t addr = REG_BASE + uint32_t(off);
  if (addr == UART_DATA) {
    char ch = char(value & 0xff);
    m.uart.push_back(ch);
    if (m.uart.size() > 65536) m.uart.erase(0, 32768);
    if (m.liveUart) {
      if (ch == '\n') {
        if (!m.uartLine.empty()) { std::printf("%s\n", m.uartLine.c_str()); std::fflush(stdout); m.uartLine.clear(); }
      } else if (ch != '\r' && ch >= 0x20 && ch < 0x7f && m.uartLine.size() < 240) {
        m.uartLine.push_back(ch);
      }
    }
    return;
  }
  const uint32_t mask = size >= 4 ? 0xFFFFFFFFu : ((1u << (8 * size)) - 1), v = uint32_t(value) & mask, base = uint32_t(off) & ~3u;
  m.rbReads[base] = 0; m.consecAddr = 0xFFFFFFFF;
  if (size == 4) m.written[base] = v;
  else { const unsigned sh = (off & 3) * 8; m.written[base] = (m.written[base] & ~(mask << sh)) | (v << sh); }
  if (base == 0x3844) {
    m.huffPtr = v & 0xffffu;
  } else if (base == 0x3848) {
    if (m.huffPtr >= 0xc000u && m.huffPtr < 0xc200u) {
      const uint32_t idx = m.huffPtr - 0xc000u;
      m.huffSram[idx] = uint16_t(v & 0xffffu);
      if (idx < 0x180u) m.huffLitCnt = idx + 1;
      else if (idx >= 0x1c0u) m.huffDistCnt = (idx - 0x1c0u) + 1;
      ++m.huffPtr;
    }
  } else if (base == 0x384C) {
    m.huffStatus &= ~((v >> 8) & 0xffu);
  } else if (base == 0x3824 && (v & 1u)) {
    runHwHuff(m);
  }
  if (uint32_t(off) == 0x3590 && m.gpuOn) {
    const uint32_t gbase = m.written.count(0x358C) ? m.written[0x358C] << 10 : 0, wp = uint32_t(v) & 0xffff; ++m.gpuKicks;
    for (uint32_t a = m.gpuLastWp; a != wp && gbase; a = (a + 4) & 0xffff) {
      uint32_t w = 0; m.eng.read(gbase + (a & 0x7fff), &w, 4);
      m.gpu.push(w);
      if (((a - m.gpuLastWp) & 0xffff) > 0x1000) break;
    }
    m.gpuLastWp = wp; m.lastKickBlocks = m.blocks;
    if (const char* bs = std::getenv("SUNPLUS_BEST_SCREEN")) {
      unsigned long ba = 0, bw = 0, bh = 0;
      if (std::sscanf(bs, "%lx,%lu,%lu", &ba, &bw, &bh) == 3 && ba + bw * bh <= m.ram.size()) {
        uint64_t nz = 0; for (size_t q = 0; q < bw * bh; ++q) nz += m.ram[ba + q] != 0;
        if (nz >= m.bestNz) { m.bestNz = nz; m.bestKick = m.gpuKicks; m.bestScreen.assign(m.ram.begin() + ba, m.ram.begin() + ba + bw * bh); }
      }
    }
  }
  if (!m.flash.empty() && uint32_t(off) == 0xB08) {
    const uint32_t op = (v >> 8) & 0xff; ++m.spiOps[op];
    auto setData = [&](uint32_t w) { m.written[0xB14] = w & 0xffff; m.written[0xB18] = w >> 16; };
    const uint32_t fa = ((m.written[0xB10] & 0xff) << 16) | (m.written[0xB0C] & 0xffff);
    if (op == 0x9f) { setData(m.spiId9f); ++m.spiIds; }
    else if (op == 0x90) { setData(m.spiId90); ++m.spiIds; }
    else if (op == 0x06) { m.flashWriteEnable = true; }
    else if (op == 0x04) { m.flashWriteEnable = false; }
    else if (op == 0x03) {
      uint32_t w = 0xFFFFFFFFu; if (fa + 4 <= m.flash.size()) std::memcpy(&w, m.flash.data() + fa, 4);
      setData(w); ++m.spiReads;
    } else if (op == 0x05) {
      setData(0);
    } else if (m.nvramEnabled && op == 0x20 && m.flashWriteEnable && fa >= 0x3c0000u) {   // 4KB Sector Erase (NVRAM region only)
      const uint32_t secBase = fa & ~0xfffu;
      if (secBase + 4096 <= m.flash.size()) {
        std::memset(m.flash.data() + secBase, 0xff, 4096);
        m.dirtySectors.insert(secBase >> 12);
        ++m.spiErases;
      }
      m.flashWriteEnable = false;
    } else if (m.nvramEnabled && op == 0x02 && m.flashWriteEnable && fa >= 0x3c0000u) {   // Word/Page Program (NVRAM region only)
      const uint32_t w = (m.written[0xB18] << 16) | (m.written[0xB14] & 0xffff);
      const unsigned nbytes = (v & 0x03) == 0 ? 1u : ((v & 0x03) == 1 ? 2u : 4u);
      for (unsigned k = 0; k < nbytes && fa + k < m.flash.size(); ++k) {
        m.flash[fa + k] &= uint8_t((w >> (8 * k)) & 0xff);
        m.dirtySectors.insert((fa + k) >> 12);
      }
      ++m.spiWrites;
    } else {
      ++m.spiOther;
    }
  }
  if (m.traceWrites) {
    auto key = std::make_pair(addr, v);
    auto it = m.writes.find(key);
    if (it == m.writes.end()) { m.writes[key] = {m.lastBlock(), 1}; m.writeOrder.push_back(addr); m.writeOrder.push_back(v); }
    else ++it->second.second;
  }
}

static void onBlock(uc_engine*, uint64_t addr, uint32_t size, void* user) {
  M& m = *static_cast<M*>(user);
  m.ring[m.ringPos] = uint32_t(addr);
  m.ringPos = (m.ringPos + 1) & 63;
  ++m.blocks;
  if (!m.uartIn.empty() && m.blocks >= m.uartIn.front().first) { for (char c : m.uartIn.front().second) m.rxq.push_back(c); m.uartIn.erase(m.uartIn.begin()); }
  if (m.irqClearReq) { m.irqClearReq = false; m.eng.setIrqLines(0); }
  if (m.sfFn && uint32_t(addr) == m.sfFn) { m.sfExpect[m.eng.reg(UC_MIPS_REG_A0) & 3] = m.eng.reg(UC_MIPS_REG_A1) & 0xf; ++m.sfUses; m.sfLast = m.blocks; }
  if (m.bgFn && uint32_t(addr) == m.bgFn) {
    uint8_t r = uint8_t(m.eng.reg(UC_MIPS_REG_A0) & 0xff), g = uint8_t(m.eng.reg(UC_MIPS_REG_A1) & 0xff), b = uint8_t(m.eng.reg(UC_MIPS_REG_A2) & 0xff);
    if (r != m.bgR || g != m.bgG || b != m.bgB) { m.bgR = r; m.bgG = g; m.bgB = b; m.gpu.dirty = true; }
  }
  if (addr >= m.appBase && addr < m.appEnd) { if (!m.appBlocks++) m.appFirst = uint32_t(addr); m.appLast = uint32_t(addr); }
  if (!m.watch.empty()) { auto it = m.watch.find(uint32_t(addr)); if (it != m.watch.end()) ++it->second; }
  if (m.cpi) m.eng.tickCount((size / 4) * m.cpi);
  if (m.maxBlocks && m.blocks >= m.maxBlocks) { m.stop = "block budget"; uc_emu_stop(m.eng.handle); }
  if (addr < 0x400 && m.blocks > 10) { char b[64]; std::snprintf(b, sizeof b, "execution at low address %08x", uint32_t(addr)); m.stop = b; uc_emu_stop(m.eng.handle); }
}

static void onIntr(uc_engine*, uint32_t intno, void* user) {
  M& m = *static_cast<M*>(user);
  char b[240];
  std::snprintf(b, sizeof b, "CPU exception %u at pc %08x last=%08x ra=%08x a0=%08x t9=%08x sp=%08x status %08x",
                intno, m.eng.reg(UC_MIPS_REG_PC), m.lastBlock(), m.eng.reg(UC_MIPS_REG_RA),
                m.eng.reg(UC_MIPS_REG_A0), m.eng.reg(UC_MIPS_REG_T9), m.eng.reg(UC_MIPS_REG_SP), m.eng.reg(UC_MIPS_REG_CP0_STATUS));
  m.stop = b; uc_emu_stop(m.eng.handle);
}

static std::vector<uint8_t> load(const char* p) {
  std::ifstream f(p, std::ios::binary);
  if (!f) { std::fprintf(stderr, "cannot read %s\n", p); std::exit(2); }
  return {std::istreambuf_iterator<char>(f), {}};
}

static M* gCrashM = nullptr;
#ifdef _WIN32
static LONG WINAPI crashFilter(EXCEPTION_POINTERS*) {
  if (gCrashM) {
    std::printf("HOST CRASH after %llu blocks; last guest blocks:", (unsigned long long)gCrashM->blocks);
    for (unsigned k = 0; k < 16; ++k) std::printf(" %08x", gCrashM->ring[(gCrashM->ringPos + 48 + k) & 63]);
    std::printf("\n"); std::fflush(stdout);
  }
  return EXCEPTION_EXECUTE_HANDLER;
}
#endif

int main(int argc, char** argv) {
  if (argc < 2) { std::fprintf(stderr, "usage: sunplus_run KERNEL.bin [--flash FILE] [--gpu] [--frontend-shm NAME] [--nvram FILE] [--hyp FILE] ...\n"); return 2; }
  for (int i = 2; i < argc; ++i) if (std::string(argv[i]) == "--cpu-fmt") Engine::cpuModel = UC_CPU_MIPS32_M14K;
  for (int i = 2; i + 1 < argc; ++i) if (std::string(argv[i]) == "--cpu") {
    std::string n = argv[i + 1];
    if (n == "24kec") Engine::cpuModel = UC_CPU_MIPS32_24KEC; else if (n == "74kf") Engine::cpuModel = UC_CPU_MIPS32_74KF; else if (n == "34kf") Engine::cpuModel = UC_CPU_MIPS32_34KF; else if (n == "24kc") Engine::cpuModel = UC_CPU_MIPS32_24KC;
  }
  std::vector<std::pair<uint32_t, uint32_t>> iopSets;
  std::vector<HostCall> calls; std::set<int> irqExcl; bool irqAuto = false; std::vector<int> irqVecs; int irqVec = -1; uint32_t irqMask = 0;
  M m; gCrashM = &m;
#ifdef _WIN32
  SetUnhandledExceptionFilter(crashFilter);
#endif
  std::string cmdFile, shmName, nvramPath, uartOut, saveRam, saveOsd;
  uint32_t keyFn = 0x80cee834; uint64_t rtAfter = 0, cmdLinesDone = 0; uint64_t maxIdle = 2000000;
  uint32_t xip = 0, ramMb = 128, loadAt = 0x400; bool mapIop = false, coldBoot = false;
  for (int i = 2; i < argc; ++i) {
    std::string a = argv[i];
    if (a == "--readback") m.readback = true;
    else if (a == "--cold-boot") coldBoot = true;
    else if (a == "--unknown-zero") m.unknownZero = true;
    else if (a == "--map-iop") mapIop = true;
    else if (a == "--uart-out") uartOut = argv[++i];
    else if (a == "--flash") m.flash = load(argv[++i]);
    else if (a == "--nvram") nvramPath = argv[++i];
    else if (a == "--frontend-shm") { shmName = argv[++i]; m.liveUart = true; }
    else if (a == "--clut-addr") m.clutAddr = uint32_t(std::strtoul(argv[++i], nullptr, 0));
    else if (a == "--osd-addr") m.osdAddrOverride = uint32_t(std::strtoul(argv[++i], nullptr, 0));
    else if (a == "--cpu-fmt") {}
    else if (a == "--cpu") ++i;
    else if (a == "--irq-auto") irqAuto = true;
    else if (a == "--irq-exclude") { std::string s = argv[++i]; size_t p0 = 0; while (p0 <= s.size()) { size_t p1 = s.find(',', p0); if (p1 == std::string::npos) p1 = s.size(); irqExcl.insert(int(std::strtol(s.substr(p0, p1 - p0).c_str(), nullptr, 0))); p0 = p1 + 1; } }
    else if (a == "--state-default") m.sfDefault = uint32_t(std::strtoul(argv[++i], nullptr, 0)) & 0xf;
    else if (a == "--state-follow") { std::string s = argv[++i]; auto c = s.find(':'); m.sfFn = uint32_t(std::strtoul(s.c_str(), nullptr, 0)); m.sfReg = uint32_t(std::strtoul(s.c_str() + c + 1, nullptr, 0)) & 0x1FFFFFFF; }
    else if (a == "--save-ram") saveRam = argv[++i];
    else if (a == "--save-osd") saveOsd = argv[++i];
    else if (a == "--watch") { std::string s = argv[++i]; size_t p0 = 0; while (p0 <= s.size()) { size_t p1 = s.find(',', p0); if (p1 == std::string::npos) p1 = s.size(); m.watch[uint32_t(std::strtoul(s.substr(p0, p1 - p0).c_str(), nullptr, 0))] = 0; p0 = p1 + 1; } }
    else if (a == "--uart-in") { std::string t = argv[++i]; size_t at = t.rfind('@'); uint64_t blk = at == std::string::npos ? 0 : std::strtoull(t.c_str() + at + 1, nullptr, 0); std::string txt = at == std::string::npos ? t : t.substr(0, at); for (char& c : txt) if (c == '|') c = '\r'; m.uartIn.push_back({blk, txt}); }
    else if (a == "--cmd-file") cmdFile = argv[++i];
    else if (a == "--key-fn") keyFn = uint32_t(std::strtoul(argv[++i], nullptr, 0));
    else if (a == "--bg-fn") m.bgFn = uint32_t(std::strtoul(argv[++i], nullptr, 0));
    else if (a == "--hle-udelay") m.udelayFns.push_back(uint32_t(std::strtoul(argv[++i], nullptr, 0)));
    else if (a == "--factory-fn") m.factoryFn = uint32_t(std::strtoul(argv[++i], nullptr, 0));
    else if (a == "--realtime-after") rtAfter = std::strtoull(argv[++i], nullptr, 0);
    else if (a == "--gpu") m.gpuOn = true;
    else if (a == "--call") { std::string s = argv[++i]; HostCall c{}; auto p1 = s.find(':'), p2 = s.find(':', p1 + 1), at = s.find('@'); c.fn = uint32_t(std::strtoul(s.c_str(), nullptr, 0)); c.a0 = uint32_t(std::strtoul(s.c_str() + p1 + 1, nullptr, 0)); c.a1 = uint32_t(std::strtoul(s.c_str() + p2 + 1, nullptr, 0)); c.at = std::strtoull(s.c_str() + at + 1, nullptr, 0); calls.push_back(c); }
    else if (a == "--irq-vec") { std::string s = argv[++i]; size_t p0 = 0; while (p0 <= s.size()) { size_t p1 = s.find(',', p0); if (p1 == std::string::npos) p1 = s.size(); irqVecs.push_back(int(std::strtol(s.substr(p0, p1 - p0).c_str(), nullptr, 0))); p0 = p1 + 1; } irqVec = irqVecs[0]; }
    else if (a == "--irq-mask") irqMask = uint32_t(std::strtoul(argv[++i], nullptr, 0));
    else if (a == "--app-base") m.appBase = uint32_t(std::strtoul(argv[++i], nullptr, 0));
    else if (a == "--app-end") m.appEnd = uint32_t(std::strtoul(argv[++i], nullptr, 0));
    else if (a == "--iop-set") { std::string s = argv[++i]; auto eq = s.find('='); iopSets.push_back({uint32_t(std::strtoul(s.c_str(), nullptr, 0)), uint32_t(std::strtoul(s.c_str() + eq + 1, nullptr, 0))}); }
    else if (a == "--max-idle") maxIdle = std::strtoull(argv[++i], nullptr, 0);
    else if (a == "--flash-xip") xip = uint32_t(std::strtoul(argv[++i], nullptr, 0));
    else if (a == "--spi-id9f") m.spiId9f = uint32_t(std::strtoul(argv[++i], nullptr, 0));
    else if (a == "--spi-id90") m.spiId90 = uint32_t(std::strtoul(argv[++i], nullptr, 0));
    else if (a == "--max-blocks") m.maxBlocks = std::strtoull(argv[++i], nullptr, 0);
    else if (a == "--poll-limit") m.pollLimit = std::strtoull(argv[++i], nullptr, 0);
    else if (a == "--cpi") m.cpi = uint32_t(std::strtoul(argv[++i], nullptr, 0));
    else if (a == "--ram-mb") ramMb = uint32_t(std::strtoul(argv[++i], nullptr, 0));
    else if (a == "--writes") { ++i; m.traceWrites = true; }
    else if (a == "--hyp") {
      std::ifstream f(argv[++i]); std::string line;
      while (std::getline(f, line)) {
        std::string note; auto h = line.find('#'); if (h != std::string::npos) { note = line.substr(h + 1); line = line.substr(0, h); }
        std::istringstream ss(line); std::string A, V, K; if (!(ss >> A >> V)) continue; ss >> K;
        if (V == "clear") { m.clrHyp[uint32_t(std::strtoul(A.c_str(), nullptr, 0)) & 0x1FFFFFFF] = Hyp{uint32_t(std::strtoul(K.c_str(), nullptr, 0)), 0, note}; continue; }
        if (V == "or") { m.orHyp[uint32_t(std::strtoul(A.c_str(), nullptr, 0)) & 0x1FFFFFFF] = Hyp{uint32_t(std::strtoul(K.c_str(), nullptr, 0)), 0, note}; continue; }
        Hyp y{uint32_t(std::strtoul(V.c_str(), nullptr, 0)), K.empty() ? 0xFFFFFFFFu : uint32_t(std::strtoul(K.c_str(), nullptr, 0)), note};
        m.hyp[uint32_t(std::strtoul(A.c_str(), nullptr, 0)) & 0x1FFFFFFF] = y;
      }
    }
  }
  if (!nvramPath.empty() && !m.flash.empty()) { m.nvramEnabled = true; loadNvramOverlay(m, nvramPath); }
  const size_t ramBytes = size_t(ramMb) << 20;
  m.ram.assign(ramBytes, 0);
  uint32_t entryPc = 0x80000400;
  if (coldBoot) {
    if (m.flash.empty()) m.flash = load(argv[1]);
    auto rd32 = [&](size_t o) -> uint32_t { uint32_t v = 0; if (o + 4 <= m.flash.size()) std::memcpy(&v, m.flash.data() + o, 4); return v; };
    const uint32_t stage1Load = rd32(0x1214) & 0x1fffffffu;   // 0x02000000
    const uint32_t stage1Size = rd32(0x1220);                 // 0x496C
    const uint32_t regCount = rd32(0x1228);                   // 0xA3
    // Find stage-1 stub in flash (starts with b +0x5c -> lui s6, 0xbffe)
    size_t stage1Off = 0x2f6c;
    for (size_t o = 0x2000; o + 0x20 < 0x8000 && o + 0x20 < m.flash.size(); o += 4) {
      if (rd32(o) == 0x3c16bffe && rd32(o + 4) == 0x36d68000 && rd32(o + 8) == 0x0000000f) { stage1Off = o - 0x04; break; }
    }
    // Apply boot ROM register init table from 0x122C
    for (uint32_t r = 0; r < regCount && 0x122C + (r + 1) * 12 <= m.flash.size(); ++r) {
      uint32_t ra = rd32(0x122C + r * 12), rv = rd32(0x122C + r * 12 + 4);
      if ((ra & 0x1ffe0000u) == 0x1ffe0000u) m.written[ra & 0x1ffffu] = rv;
    }
    if (stage1Off + stage1Size <= m.flash.size() && stage1Load + stage1Size <= ramBytes) {
      std::memcpy(m.ram.data() + stage1Load, m.flash.data() + stage1Off, stage1Size);
      entryPc = 0x80000000u | (stage1Load + 0x04);
      std::printf("[COLD] SPHE8600 stage-1 flash %04zx (%u B) -> %08x entry %08x (%u init regs)\n", stage1Off, stage1Size, 0x80000000u | stage1Load, entryPc, regCount);
      std::fflush(stdout);
    }
  } else {
    const auto kernel = load(argv[1]);
    std::memcpy(m.ram.data() + loadAt, kernel.data(), std::min(kernel.size(), ramBytes - loadAt));
  }
  m.eng.mapShared(0, ramBytes, m.ram.data());
  m.eng.setBacking(m.ram.data(), ramBytes);
  m.gpu.ram = m.ram.data(); m.gpu.ramSize = ramBytes;
  if (xip && !m.flash.empty()) { size_t sz = (m.flash.size() + 0xfff) & ~size_t(0xfff); m.flash.resize(sz, 0xFF); m.eng.mapShared(xip, sz, m.flash.data(), UC_PROT_READ | UC_PROT_EXEC); }
  if (mapIop) { m.eng.map(0x1FF80000, 0x40000); m.eng.map(0x1FFC0000, 0x20000); }
  if (mapIop) for (auto& [off, val] : iopSets) m.eng.write(0x1FFC0000 + off, &val, 4);
  check(uc_mmio_map(m.eng.handle, REG_BASE, REG_SIZE, mmioRead, &m, mmioWrite, &m));
  uc_hook h1 = 0, h2 = 0, h3 = 0, hBg = 0, hSf = 0;
  const bool fastMode = m.watch.empty() && m.uartIn.empty() && !m.traceWrites && (!m.maxBlocks || m.maxBlocks >= 100000000000ull);
  if (!fastMode) {
    check(uc_hook_add(m.eng.handle, &h1, UC_HOOK_BLOCK, reinterpret_cast<void*>(onBlock), &m, 1, 0));
  } else {
    if (m.bgFn) {
      auto onBg = +[](uc_engine*, uint64_t, uint32_t, void* user) {
        M& m = *static_cast<M*>(user);
        uint8_t r = uint8_t(m.eng.reg(UC_MIPS_REG_A0) & 0xff), g = uint8_t(m.eng.reg(UC_MIPS_REG_A1) & 0xff), b = uint8_t(m.eng.reg(UC_MIPS_REG_A2) & 0xff);
        if (r != m.bgR || g != m.bgG || b != m.bgB) { m.bgR = r; m.bgG = g; m.bgB = b; m.gpu.dirty = true; }
      };
      check(uc_hook_add(m.eng.handle, &hBg, UC_HOOK_CODE, reinterpret_cast<void*>(onBg), &m, m.bgFn, m.bgFn));
    }
    // Debug tracer: SUNPLUS_TRACE="0xADDR,0xADDR" prints a0..a3, ra and gp-relative state at each entry.
    if (const char* tr = std::getenv("SUNPLUS_TRACE")) {
      std::string s(tr); size_t p = 0;
      while (p < s.size()) {
        size_t q = s.find(',', p); if (q == std::string::npos) q = s.size();
        const uint32_t fn = uint32_t(std::strtoul(s.substr(p, q - p).c_str(), nullptr, 0)); p = q + 1;
        auto onTr = +[](uc_engine*, uint64_t addr, uint32_t, void* user) {
          M& m = *static_cast<M*>(user);
          const uint32_t a0 = m.eng.reg(UC_MIPS_REG_A0); uint32_t w0 = 0, w1 = 0;
          { const uint32_t p = a0 & 0x1fffffffu; if (a0 >= 0x80000000u && p + 8 <= m.ram.size()) { m.eng.read(p, &w0, 4); m.eng.read(p + 4, &w1, 4); } }
          const uint32_t a1 = m.eng.reg(UC_MIPS_REG_A1); uint32_t x0 = 0;
          { const uint32_t p = a1 & 0x1fffffffu; if (a1 >= 0x80000000u && p + 4 <= m.ram.size()) m.eng.read(p, &x0, 4); }
          std::fprintf(stderr, "[trace %08x] a0=%08x [a0]=%08x,%08x a1=%08x [a1]=%08x a2=%08x a3=%08x ra=%08x\n", uint32_t(addr), a0, w0, w1, a1, x0, m.eng.reg(UC_MIPS_REG_A2), m.eng.reg(UC_MIPS_REG_A3), m.eng.reg(UC_MIPS_REG_RA));
        };
        uc_hook ht = 0;
        check(uc_hook_add(m.eng.handle, &ht, UC_HOOK_CODE, reinterpret_cast<void*>(onTr), &m, fn, fn));
      }
    }
    // HLE of the guest's udelay(us): it busy-waits on CP0 Count, which only advances when we tick it, so
    // executing it wastes whole slices. Skip the spin, advance Count by the requested time, return.
    for (uint32_t fn : m.udelayFns) {
      auto onUd = +[](uc_engine*, uint64_t, uint32_t, void* user) {
        M& m = *static_cast<M*>(user);
        const uint32_t us = m.eng.reg(UC_MIPS_REG_A0);
        m.eng.tickCount(std::min<uint32_t>(us, 10000u) * m.udelayTicksPerUs);
        m.eng.reg(UC_MIPS_REG_V0, 0);
        m.eng.reg(UC_MIPS_REG_PC, m.eng.reg(UC_MIPS_REG_RA));
      };
      uc_hook hu = 0;
      check(uc_hook_add(m.eng.handle, &hu, UC_HOOK_CODE, reinterpret_cast<void*>(onUd), &m, fn, fn));
    }
    if (m.sfFn) {
      auto onSf = +[](uc_engine*, uint64_t, uint32_t, void* user) {
        M& m = *static_cast<M*>(user);
        m.sfExpect[m.eng.reg(UC_MIPS_REG_A0) & 3] = m.eng.reg(UC_MIPS_REG_A1) & 0xf;
        ++m.sfUses; m.sfReadsLeft = 8;
      };
      check(uc_hook_add(m.eng.handle, &hSf, UC_HOOK_CODE, reinterpret_cast<void*>(onSf), &m, m.sfFn, m.sfFn));
    }
  }
  check(uc_hook_add(m.eng.handle, &h2, UC_HOOK_INTR, reinterpret_cast<void*>(onIntr), &m, 1, 0));
  auto onUnmapped = +[](uc_engine* uc, uc_mem_type t, uint64_t a, int n, int64_t v, void* user) -> bool {
    uint32_t pc = 0; uc_reg_read(uc, UC_MIPS_REG_PC, &pc);
    std::printf("[UNMAPPED] type=%d addr=%08llx size=%d val=%llx pc=%08x blocks=%llu\n", int(t), (unsigned long long)a, n, (long long)v, pc, (unsigned long long)static_cast<M*>(user)->blocks);
    std::fflush(stdout);
    return false;
  };
  check(uc_hook_add(m.eng.handle, &h3, UC_HOOK_MEM_UNMAPPED, reinterpret_cast<void*>(onUnmapped), &m, 1, 0));
  m.eng.reg(UC_MIPS_REG_CP0_STATUS, coldBoot ? 0x01400004u : 0x01000000u);
  m.eng.reg(UC_MIPS_REG_S6, 0xBFFE8000);
  if (coldBoot) m.eng.reg(UC_MIPS_REG_SP, 0x81F00000);

  // Optional Windows Shared Memory + stdin remote control (Manta Control Centre protocol)
  std::atomic<bool> quitReq{false}, pausedReq{false};
  std::mutex keyMtx;
  std::deque<uint32_t> stdinKeys;
  std::thread stdinThread;
#ifdef _WIN32
  HANDLE shmMap = nullptr;
  uint8_t* shmBase = nullptr;
  ShmHeader* shmHdr = nullptr;
  uint32_t shmSeq = 0;
  uint64_t lastFrameHash = 0;
  auto lastPublish = std::chrono::steady_clock::now();
  if (!shmName.empty()) {
    shmMap = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, DWORD(kShmHeader + kShmMaxPixels * 4), shmName.c_str());
    if (!shmMap) { std::fprintf(stderr, "CreateFileMapping failed: %lu\n", GetLastError()); return 2; }
    shmBase = static_cast<uint8_t*>(MapViewOfFile(shmMap, FILE_MAP_ALL_ACCESS, 0, 0, 0));
    if (!shmBase) { std::fprintf(stderr, "MapViewOfFile failed\n"); return 2; }
    shmHdr = reinterpret_cast<ShmHeader*>(shmBase);
    std::memset(shmHdr, 0, kShmHeader);
    shmHdr->magic = kShmMagic; shmHdr->version = 1;
    std::cout << "FRONTEND_READY shm=" << shmName << std::endl;
    stdinThread = std::thread([&] {
      std::string line;
      while (std::getline(std::cin, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        std::istringstream in(line);
        std::string cmd, arg;
        in >> cmd;
        std::getline(in >> std::ws, arg);
        if (cmd == "KEY" && !arg.empty()) {
          uint32_t ev = lookupSunplusKey(arg);
          if (ev) { std::lock_guard<std::mutex> lk(keyMtx); stdinKeys.push_back(ev); }
        } else if (cmd == "RAW" && !arg.empty()) {
          uint32_t ev = uint32_t(std::strtoul(arg.c_str(), nullptr, 0));
          if (ev) { std::lock_guard<std::mutex> lk(keyMtx); stdinKeys.push_back(ev); }
        } else if (cmd == "PAUSE") pausedReq = true;
        else if (cmd == "RESUME") pausedReq = false;
        else if (cmd == "QUIT") { quitReq = true; break; }
      }
      quitReq = true;
    });
  }
  auto publishShm = [&](bool force) {
    if (!shmHdr) return;
    auto now = std::chrono::steady_clock::now();
    if (!force && std::chrono::duration_cast<std::chrono::milliseconds>(now - lastPublish).count() < 33) return;
    lastPublish = now;
    std::snprintf(shmHdr->status, sizeof shmHdr->status, "MIPS dispatches %llu", (unsigned long long)(m.blocks * 6));
    shmHdr->flags = (pausedReq.load() ? 4u : 0u);
    const uint32_t osdBase = m.osdAddrOverride ? (m.osdAddrOverride & 0x1fffffffu) : m.gpu.osdBase;
    const int w = m.osdAddrOverride ? m.osdWOverride : m.gpu.osdW;
    const int h = m.osdAddrOverride ? m.osdHOverride : m.gpu.osdH;
    const int bpp = m.osdAddrOverride ? 1 : m.gpu.osdBpp;
    if (!osdBase || w <= 0 || h <= 0 || size_t(w) * h > kShmMaxPixels || uint64_t(osdBase) + uint64_t(w) * h * bpp > m.ram.size()) return;
    if (!m.gpu.dirty && !force) return;
    m.gpu.dirty = false;
    const uint8_t* src = m.ram.data() + osdBase;
    uint32_t* dst = reinterpret_cast<uint32_t*>(shmBase + kShmHeader);
    uint64_t hsh = 1469598103934665603ull;
    const size_t npix = size_t(w) * h;
    if (bpp == 1) {
      uint32_t clutOff = autoDetectClut(m);
      uint32_t lut[256];
      if (clutOff && clutOff + 1024 <= m.ram.size()) {
        const uint8_t* p = m.ram.data() + clutOff;
        for (int i = 0; i < 256; ++i) {
          uint32_t a = p[4 * i], r = p[4 * i + 1], g = p[4 * i + 2], b = p[4 * i + 3];
          if (i == 0 && a == 0) lut[i] = 0xff000000u | (uint32_t(m.bgR) << 16) | (uint32_t(m.bgG) << 8) | uint32_t(m.bgB);
          else {
            uint32_t rr = (r * a + uint32_t(m.bgR) * (255 - a)) / 255;
            uint32_t gg = (g * a + uint32_t(m.bgG) * (255 - a)) / 255;
            uint32_t bb = (b * a + uint32_t(m.bgB) * (255 - a)) / 255;
            lut[i] = 0xff000000u | (rr << 16) | (gg << 8) | bb;
          }
        }
      } else {
        const uint32_t bg = 0xff000000u | (uint32_t(m.bgR) << 16) | (uint32_t(m.bgG) << 8) | uint32_t(m.bgB);
        for (int i = 0; i < 256; ++i) lut[i] = i == 0 ? bg : (0xff000000u | (uint32_t(i) << 16) | (uint32_t(i) << 8) | uint32_t(i));
      }
      hsh = (hsh ^ (uint64_t(m.bgR) << 16) ^ (uint64_t(m.bgG) << 8) ^ m.bgB) * 1099511628211ull;
      for (size_t i = 0; i < npix; i += 64) hsh = (hsh ^ src[i]) * 1099511628211ull;
      if (hsh == lastFrameHash && !force) return;
      lastFrameHash = hsh;
      shmHdr->seqBegin = ++shmSeq;
      MemoryBarrier();
      for (size_t i = 0; i < npix; ++i) dst[i] = lut[src[i]];
    } else if (bpp == 2) {
      const auto* s16 = reinterpret_cast<const uint16_t*>(src);
      for (size_t i = 0; i < npix; i += 64) hsh = (hsh ^ s16[i]) * 1099511628211ull;
      if (hsh == lastFrameHash && !force) return;
      lastFrameHash = hsh;
      shmHdr->seqBegin = ++shmSeq;
      MemoryBarrier();
      for (size_t i = 0; i < npix; ++i) {
        uint16_t v = s16[i];
        uint32_t r = ((v >> 11) & 0x1f) * 255 / 31;
        uint32_t g = ((v >> 5) & 0x3f) * 255 / 63;
        uint32_t b = (v & 0x1f) * 255 / 31;
        dst[i] = 0xff000000u | (r << 16) | (g << 8) | b;
      }
    } else {
      const auto* s32 = reinterpret_cast<const uint32_t*>(src);
      for (size_t i = 0; i < npix; i += 64) hsh = (hsh ^ s32[i]) * 1099511628211ull;
      if (hsh == lastFrameHash && !force) return;
      lastFrameHash = hsh;
      shmHdr->seqBegin = ++shmSeq;
      MemoryBarrier();
      for (size_t i = 0; i < npix; ++i) dst[i] = s32[i] | 0xff000000u;
    }
    shmHdr->width = uint32_t(w); shmHdr->height = uint32_t(h); shmHdr->checksum = hsh;
    std::snprintf(shmHdr->label, sizeof shmHdr->label, "SUNPLUS SPHE8600 OSD %dx%d (%dbpp, kicks=%llu)", w, h, bpp * 8, (unsigned long long)m.gpuKicks);
    std::snprintf(shmHdr->description, sizeof shmHdr->description, "osd=0x%08x fmt=0x%02x clut=0x%08x", osdBase, m.gpu.osdFmt, autoDetectClut(m));
    MemoryBarrier();
    shmHdr->seqEnd = shmSeq;
  };
#endif

  const uint64_t sliceInsns = fastMode ? 10000000ull : 0ull;
  auto isAtWait = [&]() -> bool {
    const uint32_t p = m.eng.reg(UC_MIPS_REG_PC) & 0x1fffffffu;
    uint32_t i0 = 0, i1 = 0;
    if (p + 4 <= m.ram.size()) m.eng.read(p, &i0, 4);
    if (p >= 4 && p <= m.ram.size()) m.eng.read(p - 4, &i1, 4);
    return i0 == 0x42000020u || i1 == 0x42000020u;
  };
  uc_err e = m.eng.run(entryPc, sliceInsns);
  uint64_t idles = 0, lastKeyIdle = 0;
  uint32_t lastSlicePc = 0, spinRun = 0;
  bool rtStarted = false;
  auto rtClock = std::chrono::steady_clock::now();
  while (e == UC_ERR_OK && m.stop.empty() && idles < maxIdle && !quitReq.load()) {
    while (pausedReq.load() && !quitReq.load()) std::this_thread::sleep_for(std::chrono::milliseconds(8));
    if (quitReq.load()) break;
    if (fastMode && !isAtWait()) {
      static const bool prog = std::getenv("SUNPLUS_PROGRESS") != nullptr;
      if (prog) { static auto t0 = std::chrono::steady_clock::now(); static uint64_t n = 0; std::fprintf(stderr, "[slice %llu] t=%.1fs pc=%08x ra=%08x a0=%08x a1=%08x a2=%08x ssp=%08x s1=%08x s3=%08x s6=%08x idles=%llu\n", (unsigned long long)++n, std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(), m.eng.reg(UC_MIPS_REG_PC), m.eng.reg(UC_MIPS_REG_RA), m.eng.reg(UC_MIPS_REG_A0), m.eng.reg(UC_MIPS_REG_A1), m.eng.reg(UC_MIPS_REG_A2), [&]{uint32_t v=0,sp=m.eng.reg(UC_MIPS_REG_SP)&0x1fffffff; if(sp+0x20<=m.ram.size()) m.eng.read(sp+0x1c,&v,4); return v;}(), m.eng.reg(UC_MIPS_REG_S1), m.eng.reg(UC_MIPS_REG_S3), m.eng.reg(UC_MIPS_REG_S6), (unsigned long long)idles); }
      // Busy-wait (udelay on CP0 Count): Count only moves between slices, so a full slice would be wasted
      // spinning. Detect a PC stuck in a tiny loop across slices and switch to short slices + big Count warp.
      const uint32_t curPc = m.eng.reg(UC_MIPS_REG_PC);
      const bool spin = (curPc - lastSlicePc) <= 8u || (lastSlicePc - curPc) <= 8u;
      lastSlicePc = curPc;
      spinRun = spin ? spinRun + 1 : 0;
      const uint32_t tick = spin ? 100000u << std::min<uint32_t>(spinRun / 3, 8u) : 2000000u;
      m.eng.tickCount(tick);
      m.blocks += tick;
#ifdef _WIN32
      if (shmHdr && !spin) publishShm(false);
#endif
      e = m.eng.run(curPc, spin ? 2000ull : sliceInsns);
      continue;
    }
    const uint32_t cmp = m.eng.reg(UC_MIPS_REG_CP0_COMPARE), cnt = m.eng.reg(UC_MIPS_REG_CP0_COUNT);
    uint32_t dist = cmp - cnt; if (!dist) dist = 1;
    m.eng.tickCount(dist); ++idles;
    if (fastMode) m.blocks += 1000;
    if (rtAfter && idles >= rtAfter && m.pendingKeys.empty()) {
      auto now = std::chrono::steady_clock::now();
      if (!rtStarted) { rtStarted = true; rtClock = now; }
      auto target = rtClock + std::chrono::microseconds((idles - rtAfter) * 1000ull);
      if (now + std::chrono::milliseconds(16) < target) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
      } else if (now > target + std::chrono::milliseconds(200)) {
        rtClock = now - std::chrono::microseconds((idles - rtAfter) * 1000ull);
      }
    }
    {
      std::lock_guard<std::mutex> lk(keyMtx);
      while (!stdinKeys.empty()) { m.pendingKeys.push_back(stdinKeys.front()); stdinKeys.pop_front(); }
    }
    if (!cmdFile.empty() && idles % 4 == 0) {
      std::ifstream cf(cmdFile); std::string line; uint64_t ln = 0;
      while (std::getline(cf, line)) {
        if (ln++ < cmdLinesDone) continue; cmdLinesDone = ln;
        while (!line.empty() && (line.back() == 13 || line.back() == 32)) line.pop_back();
        if (line.rfind("key ", 0) == 0) m.pendingKeys.push_back(uint32_t(std::strtoul(line.c_str() + 4, nullptr, 0)));
        else if (line.rfind("wait ", 0) == 0) m.pendingKeys.push_back(0xFFFF0000u | uint32_t(std::strtoul(line.c_str() + 5, nullptr, 0) & 0xFFFFu));
      }
    }
    static const uint64_t keyQuiet = std::getenv("SUNPLUS_KEY_QUIET") ? std::strtoull(std::getenv("SUNPLUS_KEY_QUIET"), nullptr, 0) : 250000;
    static const uint64_t keyGap = std::getenv("SUNPLUS_KEY_IDLES") ? std::strtoull(std::getenv("SUNPLUS_KEY_IDLES"), nullptr, 0) : 4;
    const bool keyReady = fastMode ? (m.gpuKicks > 0 && idles >= lastKeyIdle + keyGap) : (m.blocks - m.lastKickBlocks > keyQuiet && m.blocks - m.lastKeyBlocks > keyQuiet);
    if (!m.pendingKeys.empty() && keyReady && (m.pendingKeys.front() >> 16) == 0xFFFFu) {
      lastKeyIdle = idles + (m.pendingKeys.front() & 0xFFFFu) - keyGap; m.pendingKeys.pop_front();
    } else if (!m.pendingKeys.empty() && keyReady && m.pendingKeys.front() == 0xFFFE0001u) {
      // Factory-menu macro = what the firmware does after matching 2580: set the page to 0x105b, then post the page-change message 0x905b.
      HostCall h1{}; h1.fn = m.factoryFn; h1.a0 = 0x105b; h1.at = idles;
      HostCall h2{}; h2.fn = keyFn; h2.a0 = 0x905b; h2.at = idles + 3;
      calls.push_back(h1); calls.push_back(h2); m.pendingKeys.pop_front(); lastKeyIdle = idles + 3;
    } else if (!m.pendingKeys.empty() && keyReady) {
      HostCall hc{}; hc.fn = keyFn; hc.a0 = m.pendingKeys.front(); hc.a1 = 0; hc.at = idles;
      if (m.factoryFn) {   // SOURCE then 2,5,8,0 (events 100e,1011,1014,100c: the firmware's own table at 0x80f84d64)
        static std::vector<uint32_t> facSeq;
        static const uint32_t want[] = {0x1047, 0x100e, 0x1011, 0x1014, 0x100c};
        const uint32_t ev = hc.a0;
        if (ev == 0x1047) facSeq.assign(1, ev);
        else if (!facSeq.empty() && ev == want[facSeq.size()]) {
          facSeq.push_back(ev);
          if (facSeq.size() == 5) { facSeq.clear(); m.pendingKeys.insert(m.pendingKeys.begin() + 1, {0xFFFF0000u | 1200u, 0xFFFE0001u}); }
        } else facSeq.clear();
      }
      calls.push_back(hc); m.pendingKeys.pop_front(); m.lastKeyBlocks = m.blocks; lastKeyIdle = idles;
    }
    for (auto& c : calls) if (!c.done && idles == c.at) {
      c.done = true;
      uint32_t saved[40];
      const int ids[] = {UC_MIPS_REG_A0, UC_MIPS_REG_A1, UC_MIPS_REG_A2, UC_MIPS_REG_A3, UC_MIPS_REG_V0, UC_MIPS_REG_V1, UC_MIPS_REG_RA, UC_MIPS_REG_SP, UC_MIPS_REG_PC, UC_MIPS_REG_CP0_STATUS, UC_MIPS_REG_S0, UC_MIPS_REG_S1, UC_MIPS_REG_S2, UC_MIPS_REG_S3, UC_MIPS_REG_S4, UC_MIPS_REG_S5, UC_MIPS_REG_S6, UC_MIPS_REG_S7, UC_MIPS_REG_FP, UC_MIPS_REG_T0, UC_MIPS_REG_T1, UC_MIPS_REG_T2, UC_MIPS_REG_T3, UC_MIPS_REG_T4, UC_MIPS_REG_T5, UC_MIPS_REG_T6, UC_MIPS_REG_T7, UC_MIPS_REG_T8, UC_MIPS_REG_T9, UC_MIPS_REG_GP};
      const int nids = int(sizeof ids / sizeof ids[0]);
      for (int k = 0; k < nids; ++k) saved[k] = m.eng.reg(ids[k]);
      const uint32_t pc = saved[8], status = saved[9];
      m.eng.reg(UC_MIPS_REG_A0, c.a0); m.eng.reg(UC_MIPS_REG_A1, c.a1);
      m.eng.reg(UC_MIPS_REG_RA, pc); m.eng.reg(UC_MIPS_REG_SP, 0x87F80000);
      m.eng.reg(UC_MIPS_REG_CP0_STATUS, status & ~1u);
      const uint64_t b0 = m.blocks;
      uc_err ce = uc_emu_start(m.eng.handle, c.fn, pc, 0, 5000000);
      std::printf("host call %08x(%08x,%08x) at idle %llu: %s, %llu blocks\n", c.fn, c.a0, c.a1, (unsigned long long)idles, ce == UC_ERR_OK ? "ok" : uc_strerror(ce), (unsigned long long)(m.blocks - b0));
      std::fflush(stdout);
      for (int k = 0; k < nids; ++k) m.eng.reg(ids[k], saved[k]);
      if (!m.stop.empty()) break;
    }
    if (irqMask) m.eng.setIrqLines(irqMask);
    if (irqAuto) {
      auto maskOf = [&](int v, uint32_t& reg, uint32_t& bit) { if (v >= 0x40 && v <= 0x47) { reg = 0x49c; bit = v - 0x40; return true; } if (v >= 0x48 && v <= 0x5b) { reg = 0x4a0; bit = v - 0x40; return true; } if (v >= 0x5c && v <= 0x5f) { reg = 0x4a4; bit = v - 0x40; return true; } if (v >= 0x21 && v <= 0x30) { reg = 0x4a8; bit = v - 0x20; return true; } if (v >= 0x31 && v <= 0x3f) { reg = 0x4ac; bit = v - 0x20; return true; } return false; };
      irqVecs.clear();
      for (int v = 0x21; v <= 0x5f; ++v) { uint32_t r, bt; if (!irqExcl.count(v) && maskOf(v, r, bt) && m.written.count(r) && ((m.written[r] >> bt) & 1)) irqVecs.push_back(v); }
      irqVec = irqVecs.empty() ? -1 : 0;
    }
    if (irqVec >= 0 && !irqVecs.empty()) {
      irqVec = irqVecs[idles % irqVecs.size()];
      int line; uint32_t reg, bit;
      if (irqVec >= 0x40 && irqVec <= 0x47) { line = 0; reg = 0x4cc; bit = irqVec - 0x40; }
      else if (irqVec >= 0x48 && irqVec <= 0x5b) { line = 1; reg = 0x4d0; bit = irqVec - 0x40; }
      else if (irqVec >= 0x5c && irqVec <= 0x5f) { line = 2; reg = 0x4d4; bit = irqVec - 0x40; }
      else if (irqVec >= 0x21 && irqVec <= 0x30) { line = 3; reg = 0x4d8; bit = irqVec - 0x20; }
      else { line = 4; reg = 0x4dc; bit = irqVec - 0x20; }
      m.lastVec = irqVec; m.pendReg = reg; m.pendBit = 1u << bit; m.pendLeft = 4; ++m.irqInjected;
      m.eng.setIrqLines(1u << line);
    }
#ifdef _WIN32
    if (shmHdr) publishShm(false);
#endif
    e = m.eng.run(m.eng.reg(UC_MIPS_REG_PC), sliceInsns);
  }
  if (!nvramPath.empty()) saveNvramOverlay(m, nvramPath);
#ifdef _WIN32
  if (shmHdr) {
    publishShm(true);
    shmHdr->flags |= 1u;
    UnmapViewOfFile(shmBase);
    CloseHandle(shmMap);
  }
  if (stdinThread.joinable()) stdinThread.detach();
#endif
  if (!uartOut.empty()) { std::ofstream f(uartOut, std::ios::binary); f << m.uart; }
  if (!saveRam.empty()) { std::ofstream rf(saveRam, std::ios::binary); rf.write(reinterpret_cast<const char*>(m.ram.data()), std::streamsize(m.ram.size())); }
  if (!saveOsd.empty()) {
    const uint32_t ob = m.osdAddrOverride ? (m.osdAddrOverride & 0x1fffffffu) : m.gpu.osdBase;
    const int ow = m.osdAddrOverride ? m.osdWOverride : m.gpu.osdW, oh = m.osdAddrOverride ? m.osdHOverride : m.gpu.osdH;
    if (ob && ow > 0 && oh > 0 && size_t(ob) + size_t(ow) * oh <= m.ram.size()) {
      uint32_t co = autoDetectClut(m);
      std::ofstream pf(saveOsd, std::ios::binary);
      pf << "P6\n" << ow << " " << oh << "\n255\n";
      std::vector<uint8_t> rgb(size_t(ow) * oh * 3);
      for (size_t i = 0; i < size_t(ow) * oh; ++i) {
        uint8_t idx = m.ram[ob + i];
        if (co && co + 1024 <= m.ram.size()) {
          const uint8_t* p = m.ram.data() + co + 4 * idx;
          uint32_t a = p[0], r = p[1], g = p[2], b = p[3];
          rgb[3 * i] = uint8_t((r * a + m.bgR * (255 - a)) / 255);
          rgb[3 * i + 1] = uint8_t((g * a + m.bgG * (255 - a)) / 255);
          rgb[3 * i + 2] = uint8_t((b * a + m.bgB * (255 - a)) / 255);
        } else { rgb[3 * i] = rgb[3 * i + 1] = rgb[3 * i + 2] = idx; }
      }
      pf.write(reinterpret_cast<const char*>(rgb.data()), rgb.size());
    }
  }
  std::printf("stop: %s (uc=%s)\npc=%08x last=%08x blocks=%llu gpuKicks=%llu osd=%08x (%dx%d) clut=%08x bg=(%u,%u,%u) spiRd=%llu spiWr=%llu spiEr=%llu\n",
              m.stop.empty() ? "quit" : m.stop.c_str(), uc_strerror(e), m.eng.reg(UC_MIPS_REG_PC), m.lastBlock(),
              (unsigned long long)m.blocks, (unsigned long long)m.gpuKicks, m.gpu.osdBase, m.gpu.osdW, m.gpu.osdH,
              autoDetectClut(m), (unsigned)m.bgR, (unsigned)m.bgG, (unsigned)m.bgB,
              (unsigned long long)m.spiReads, (unsigned long long)m.spiWrites, (unsigned long long)m.spiErases);
  for (auto& [wa, wc] : m.watch) std::printf("  watch %08x: %d hits\n", wa, wc);
  if (m.traceWrites) {
    for (size_t i = 0; i + 1 < m.writeOrder.size() && i < 160; i += 2) {
      auto& w = m.writes[{m.writeOrder[i], m.writeOrder[i + 1]}];
      std::printf("  wr %08x <= %08x (near %08x x%llu)\n", m.writeOrder[i] | 0xA0000000u, m.writeOrder[i + 1], w.first, (unsigned long long)w.second);
    }
  }
  return 0;
}
