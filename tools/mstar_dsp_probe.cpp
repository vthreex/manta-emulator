// DIAGNOSTIC: runs the original firmware's audio DSP program on the EXPLORATORY MstarDsp core, outside the machine.
//   mstar_dsp_probe IDMA-WORDS.bin DRAM.bin EXT-BASE [MAX-INSTRUCTIONS]
// IDMA-WORDS.bin: --diagnostic-audio-idma-dump output (addr16 + 3 bytes LE per word) = internal PM as the guest uploaded it.
// DRAM.bin: --diagnostic-dram-dump of physical DRAM from 0; EXT-BASE: the guest's external DSP window (SE: 0xa10800),
// 3 bytes per 24-bit word, filled by the original loader's MIU copies (segments 2/3 of each code table entry).
// Nothing here is answered to the guest; IO reads return 0 and are logged.
#include "audio/mstar_dsp.hpp"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

using manta::MstarDsp;

static std::vector<uint8_t> slurp(const char* p) {
  std::ifstream f(p, std::ios::binary);
  return std::vector<uint8_t>(std::istreambuf_iterator<char>(f), {});
}

int main(int argc, char** argv) {
  if (argc < 4) { std::fprintf(stderr, "usage: mstar_dsp_probe IDMA-WORDS.bin DRAM.bin EXT-BASE [MAX]\n"); return 2; }
  const auto idma = slurp(argv[1]);
  const auto dram = slurp(argv[2]);
  const uint32_t ext = uint32_t(std::stoul(argv[3], nullptr, 0));
  const uint64_t max = argc > 4 ? std::stoull(argv[4], nullptr, 0) : 2000000;
  MstarDsp d;
  d.reset();
  auto extWord = [&](uint32_t w) -> uint32_t {
    const size_t o = size_t(ext) + size_t(w) * 3;
    return o + 2 < dram.size() ? (dram[o] | dram[o + 1] << 8 | dram[o + 2] << 16) : 0;
  };
  for (uint32_t a = 0x4000; a < MstarDsp::kPmWords; ++a) d.pm[a] = extWord(a);   // HYPOTHESIS: PM >= 0x4000 is the external window
  for (size_t k = 0; k + 4 < idma.size(); k += 5) d.pm[idma[k] | idma[k + 1] << 8] = idma[k + 2] | idma[k + 3] << 8 | idma[k + 4] << 16;
  std::map<unsigned, unsigned> ioR, ioW;
  d.ioRead = [&](unsigned a) -> uint32_t { if (ioR[a]++ < 4) std::printf("IO read  %03x at pc %04x\n", a, d.pc()); return 0; };
  d.ioWrite = [&](unsigned a, uint32_t v) { if (ioW[a]++ < 8) std::printf("IO write %03x = %06x at pc %04x\n", a, v, d.pc()); };
  std::map<unsigned, unsigned> dmW;
  std::map<unsigned, unsigned> mmR;
  d.dmReadHook = [&](unsigned a, uint32_t& v) {
    if (a >= 0x6000 && a < 0x8000) { v = d.dm[a]; if (std::getenv("DSP_F3")) { if (a == 0x700c) v = 0x00f300; if (a == 0x700e) v = 0xf30000; } if (mmR[a]++ < 3) std::printf("MM read  %04x -> %06x at pc %04x\n", a, v, d.pc()); return true; }
    return false;
  };
  std::vector<uint8_t> extMem(dram);
  d.dmWriteHook = [&](unsigned a, uint32_t v) {
    if (std::getenv("DSP_DMA") && a >= 0x6076 && a < 0x6086 && ((a - 0x6076) & 3) == 0 && (v & 0x20)) {   // HYPOTHESIS: DMA channel start
      const uint32_t extw = (d.dm[a + 1] & 0xffff) * 8 / 3, in = d.dm[a + 2], cnt = d.dm[a + 3] & 0xffff;
      std::printf("DMA ch %04x ctl %06x ext word %05x int %06x count %x\n", a, v, extw, in, cnt);
      for (uint32_t k = 0; k < cnt; ++k) {
        const size_t o = size_t(ext) + size_t(extw + k) * 3;
        if (in & 0x8000) d.dm[(in + k) & 0x3fff] = extMem[o] | extMem[o + 1] << 8 | extMem[o + 2] << 16;
        else { const uint32_t w = d.dm[(in + k) & 0x3fff]; extMem[o] = w; extMem[o + 1] = w >> 8; extMem[o + 2] = w >> 16; }
      }
      d.dm[a] = v & ~0x20u;
      return true;
    }
    if (a >= 0x6000 && a < 0x8000 && dmW[a]++ < 6) std::printf("MM write %04x = %06x at pc %04x\n", a, v, d.pc());
    if ((v & 0xff) == 0xe3 || (a >= 0x2d00 && a < 0x2e00 && dmW[a]++ < 2)) std::printf("DM write %04x = %06x at pc %04x\n", a, v, d.pc());
    return false;
  };
  uint64_t total = 0;
  const bool trace = std::getenv("DSP_TRACE") != nullptr;   // tool only: one line per instruction
  while (total < max && !d.stopped) {
    if (trace) std::printf("T %04x %06x\n", d.pc(), d.pm[d.pc()]);
    const uint64_t n = d.run(trace ? 1 : std::min<uint64_t>(100000, max - total));
    total += n;
    if (d.idle()) { std::printf("IDLE at pc %04x after %llu instructions\n", d.pc(), (unsigned long long)total); break; }
  }
  if (d.stopped) std::printf("STOP at %04x op %06x: %s\n", d.stopPc, d.stopOp, d.stopReason.c_str());
  std::printf("%s\ninstructions=%llu prefixImm=%llu prefixPage=%llu stackExt=%llu ioR=%llu ioW=%llu\n", d.describe().c_str(),
              (unsigned long long)d.counters.instructions, (unsigned long long)d.counters.prefixImm, (unsigned long long)d.counters.prefixPage,
              (unsigned long long)d.counters.stackExtBits, (unsigned long long)d.counters.ioReads, (unsigned long long)d.counters.ioWrites);
  return 0;
}
