// EXPLORATORY MStar audio DSP interpreter: see mstar_dsp.hpp for what is established and what is a hypothesis.
// Instruction-form semantics follow the ADSP-2100 family (cross-checked against MAME's BSD-3-Clause adsp2100 core,
// Aaron Giles), widened to the hypothesised 24-bit data path.
#include "audio/mstar_dsp.hpp"
#include <cstdio>
#include <sstream>

namespace manta {
namespace {
constexpr uint32_t B(uint32_t v, unsigned at, unsigned n) { return (v >> at) & ((1u << n) - 1); }
constexpr int32_t sext(uint32_t v, unsigned bits) { return int32_t(v << (32 - bits)) >> (32 - bits); }
constexpr uint32_t SS = 0x80, MV = 0x40, AQ = 0x20, AS = 0x10, AC = 0x08, AV = 0x04, AN = 0x02, AZ = 0x01;
constexpr uint32_t M_BANK = 0x01, M_REVERSE = 0x02, M_SAT = 0x04, M_STICKYV = 0x08, M_INTEGER = 0x10;
constexpr uint64_t SR_MASK = (uint64_t(1) << 48) - 1;
inline int64_t sext64(uint64_t v, unsigned bits) { return int64_t(v << (64 - bits)) >> (64 - bits); }
}  // namespace

void MstarDsp::reset() {
  core = Core{}; alt = Core{};
  i.fill(0); m.fill(0); l.fill(0);
  astat = 0; mstat = 0; sstat = 0x55; imask = 0; icntl = 0; ifc = 0; cntr = 0; px = 0;
  pc_ = 0; loopEnd_ = 0xffffffff; loopCond_ = 0; idle_ = false;
  pcSp_ = cntrSp_ = loopSp_ = statSp_ = 0;
  irqLatch_.fill(false);
  hasImmPrefix_ = hasPagePrefix_ = false;
  stopped = false; stopReason.clear();
}

void MstarDsp::stop(uint32_t op, const char* why) {
  if (stopped) return;
  stopped = true; stopOp = op; stopReason = why;
}

std::string MstarDsp::describe() const {
  char b[512];
  std::snprintf(b, sizeof b,
                "pc=%04x ax0=%06x ax1=%06x ay0=%06x ay1=%06x ar=%06x af=%06x mx0=%06x mx1=%06x my0=%06x my1=%06x mr=%02x:%06x:%06x "
                "si=%06x se=%d sr=%06x:%06x astat=%02x mstat=%02x imask=%03x cntr=%x sp=%u/%u/%u/%u",
                pc_, core.ax0, core.ax1, core.ay0, core.ay1, core.ar, core.af, core.mx0, core.mx1, core.my0, core.my1, core.mr2, core.mr1,
                core.mr0, core.si, core.se, core.sr1, core.sr0, astat, mstat, imask, cntr, pcSp_, loopSp_, cntrSp_, statSp_);
  return b;
}

// ---------------------------------------------------------------- stacks
void MstarDsp::pcPush(uint32_t v) {
  if (pcSp_ < pcStack_.size()) { pcStack_[pcSp_++] = v; sstat &= ~0x01u; } else sstat |= 0x02;
}
uint32_t MstarDsp::pcPop() {
  if (pcSp_ > 0 && --pcSp_ == 0) sstat |= 0x01;
  return pcStack_[pcSp_];
}
void MstarDsp::cntrPush() {
  if (cntrSp_ < cntrStack_.size()) { cntrStack_[cntrSp_++] = cntr; sstat &= ~0x04u; } else sstat |= 0x08;
}
void MstarDsp::cntrPop() {
  if (cntrSp_ > 0 && --cntrSp_ == 0) sstat |= 0x04;
  cntr = cntrStack_[cntrSp_];
}
void MstarDsp::loopPush(uint32_t end, uint32_t cond) {
  if (loopSp_ < loopStack_.size()) {
    loopStack_[loopSp_] = end; loopCond2_[loopSp_] = cond; ++loopSp_;
    loopEnd_ = end; loopCond_ = cond; sstat &= ~0x40u;
  } else sstat |= 0x80;
}
void MstarDsp::loopPop() {
  if (loopSp_ == 0) return;
  if (--loopSp_ == 0) { loopEnd_ = 0xffffffff; loopCond_ = 0; sstat |= 0x40; }
  else { loopEnd_ = loopStack_[loopSp_ - 1]; loopCond_ = loopCond2_[loopSp_ - 1]; }
}
void MstarDsp::statPush() {
  if (statSp_ < statStack_.size()) { statStack_[statSp_++] = {mstat, imask, astat}; sstat &= ~0x10u; } else sstat |= 0x20;
}
void MstarDsp::statPop() {
  if (statSp_ > 0 && --statSp_ == 0) sstat |= 0x10;
  setMstat(statStack_[statSp_][0]);
  imask = statStack_[statSp_][1];
  astat = statStack_[statSp_][2];
}

void MstarDsp::setMstat(uint32_t v) {
  v &= 0x7f;
  if ((v ^ mstat) & M_BANK) std::swap(core, alt);
  mstat = v;
}

bool MstarDsp::condition(unsigned c) {
  const bool az = astat & AZ, an = astat & AN, av = astat & AV, ac = astat & AC, as = astat & AS, mv = astat & MV;
  switch (c) {
    case 0: return az;
    case 1: return !az;
    case 2: return !((an != av) || az);
    case 3: return (an != av) || az;
    case 4: return an != av;
    case 5: return !(an != av);
    case 6: return av;
    case 7: return !av;
    case 8: return ac;
    case 9: return !ac;
    case 10: return as;
    case 11: return !as;
    case 12: return mv;
    case 13: return !mv;
    case 14:   // NOT CE: decrement CNTR, true while it stays above zero
      if (int32_t(--cntr) > 0) return true;
      cntrPop();
      return false;
    default: return true;
  }
}

// ---------------------------------------------------------------- registers
uint32_t MstarDsp::readReg(unsigned grp, unsigned r) {
  switch (grp) {
    case 0:
      switch (r) {
        case 0: return core.ax0; case 1: return core.ax1; case 2: return core.mx0; case 3: return core.mx1;
        case 4: return core.ay0; case 5: return core.ay1; case 6: return core.my0; case 7: return core.my1;
        case 8: return core.si; case 9: return uint32_t(core.se) & kMask; case 10: return core.ar; case 11: return core.mr0;
        case 12: return core.mr1; case 13: return uint32_t(sext(core.mr2, 8)) & kMask; case 14: return core.sr0; default: return core.sr1;
      }
    case 1: case 2: {
      const unsigned idx = (grp == 2 ? 4 : 0) + (r & 3);
      switch (r >> 2) {
        case 0: return i[idx];
        case 1: return m[idx];
        case 2: return l[idx];
        default: stop(0, "read of unmodelled register group 1/2 code 12..15 (overlay registers)"); return 0;
      }
    }
    default:
      switch (r) {
        case 0: return astat; case 1: return mstat; case 2: return sstat; case 3: return imask; case 4: return icntl;
        case 5: return cntr; case 6: return uint32_t(core.sb) & kMask; case 7: return px; case 12: return ifc;
        case 15: return pcPop();
        default: stop(0, "read of unmodelled register group 3 (serial port / reserved)"); return 0;
      }
  }
}

void MstarDsp::writeReg(unsigned grp, unsigned r, uint32_t v) {
  v &= kMask;
  switch (grp) {
    case 0:
      switch (r) {
        case 0: core.ax0 = v; break; case 1: core.ax1 = v; break; case 2: core.mx0 = v; break; case 3: core.mx1 = v; break;
        case 4: core.ay0 = v; break; case 5: core.ay1 = v; break; case 6: core.my0 = v; break; case 7: core.my1 = v; break;
        case 8: core.si = v; break; case 9: core.se = sext(v, 8); break; case 10: core.ar = v; break; case 11: core.mr0 = v; break;
        case 12: core.mr1 = v; core.mr2 = (v & kSign) ? 0xff : 0; break;
        case 13: core.mr2 = v & 0xff; break; case 14: core.sr0 = v; break; default: core.sr1 = v; break;
      }
      return;
    case 1: case 2: {
      const unsigned idx = (grp == 2 ? 4 : 0) + (r & 3);
      switch (r >> 2) {
        case 0: i[idx] = v & 0xffff; return;
        case 1: m[idx] = uint32_t(sext(v & 0xffff, 16)); return;
        case 2: l[idx] = v & 0xffff; return;
        default: stop(0, "write of unmodelled register group 1/2 code 12..15 (overlay registers)"); return;
      }
    }
    default:
      switch (r) {
        case 0: astat = v & 0xff; return;
        case 1: setMstat(v); return;
        case 3: imask = v & 0x3ff; return;
        case 4: icntl = v & 0x1f; return;
        case 5: cntrPush(); cntr = v & 0xffff; return;
        case 6: core.sb = sext(v, 6); return;
        case 7: px = v & 0xff; return;
        case 12:
          ifc = v;
          for (unsigned k = 0; k < 7; ++k) {   // ADSP-2181 IFC: bits 1..7 clear, 9..15 force (timer bit 0/8 not modelled)
            static const unsigned idx[7] = {8, 7, 6, 5, 4, 3, 0};
            if (v & (2u << k)) irqLatch_[idx[k]] = false;
            if (v & (0x200u << k)) irqLatch_[idx[k]] = true;
          }
          return;
        case 13: cntr = v & 0xffff; return;
        case 15: pcPush(v & 0xffff); return;
        default: stop(0, "write of unmodelled register group 3 (serial port / reserved)"); return;
      }
  }
}

// ---------------------------------------------------------------- memory
uint32_t MstarDsp::takeImmPrefix(uint32_t field, unsigned fieldBits) {
  if (!hasImmPrefix_) return field & kMask;   // HYPOTHESIS: zero-extended (16-bit registers are MSB-aligned; see mailbox)
  hasImmPrefix_ = false; ++counters.prefixImm;
  return ((immPrefix_ << fieldBits) | field) & kMask;
}

uint32_t MstarDsp::dmAddr(uint32_t a) {
  if (hasPagePrefix_) {   // 0x07C000 in front of a DAG access: observed, effect unknown (group 0 = default)
    hasPagePrefix_ = false; ++counters.prefixPage;
    if (pagePrefix_) stop(0, "register-group prefix 1..3 in front of a DAG access");
  }
  return a & (kDmWords - 1);
}
uint32_t MstarDsp::dmRead(uint32_t a) {
  uint32_t v;
  if (dmReadHook && dmReadHook(a, v)) return v & kMask;
  return dm[a];
}
void MstarDsp::dmWrite(uint32_t a, uint32_t v) {
  if (dmWriteHook && dmWriteHook(a, v & kMask)) return;
  dm[a] = v & kMask;
}
uint32_t MstarDsp::dagAddr(unsigned ireg) {
  uint32_t a = i[ireg];
  if (ireg < 4 && (mstat & M_REVERSE)) {   // bit-reversed addressing (DAG1 only): 14 address bits reversed
    uint32_t r = 0;
    for (unsigned b = 0; b < 14; ++b) if (a & (1u << b)) r |= 1u << (13 - b);
    a = (a & ~0x3fffu) | r;
  }
  return dmAddr(a);
}
void MstarDsp::dagModify(unsigned ireg, unsigned mreg) {
  const uint32_t len = l[ireg];
  uint32_t v = (i[ireg] + m[mreg]) & 0xffff;
  if (len) {
    uint32_t p = 1; while (p < len) p <<= 1;
    const uint32_t base = i[ireg] & ~(p - 1);
    if (v < base) v += len; else if (v >= base + len) v -= len;
  }
  i[ireg] = v & 0xffff;
}
uint32_t MstarDsp::dag1Read(uint32_t op) {
  const unsigned ir = B(op, 2, 2), mr = B(op, 0, 2);
  const uint32_t v = dmRead(dagAddr(ir));
  dagModify(ir, mr);
  return v;
}
void MstarDsp::dag1Write(uint32_t op, uint32_t v) {
  const unsigned ir = B(op, 2, 2), mr = B(op, 0, 2);
  dmWrite(dagAddr(ir), v);
  dagModify(ir, mr);
}
uint32_t MstarDsp::dag2Read(uint32_t op) {
  const unsigned ir = 4 + B(op, 2, 2), mr = 4 + B(op, 0, 2);
  const uint32_t v = dmRead(dagAddr(ir));
  dagModify(ir, mr);
  return v;
}
void MstarDsp::dag2Write(uint32_t op, uint32_t v) {
  const unsigned ir = 4 + B(op, 2, 2), mr = 4 + B(op, 0, 2);
  dmWrite(dagAddr(ir), v);
  dagModify(ir, mr);
}
uint32_t MstarDsp::pmDataRead(uint32_t op) {
  const unsigned ir = 4 + B(op, 2, 2), mr = 4 + B(op, 0, 2);
  const uint32_t v = pm[i[ir] & (kPmWords - 1)] & kMask;
  px = v & 0xff;
  dagModify(ir, mr);
  return v;
}
void MstarDsp::pmDataWrite(uint32_t op, uint32_t v) {
  const unsigned ir = 4 + B(op, 2, 2), mr = 4 + B(op, 0, 2);
  pm[i[ir] & (kPmWords - 1)] = v & kMask;
  dagModify(ir, mr);
}

// ---------------------------------------------------------------- compute
uint32_t MstarDsp::aluX(unsigned x) {
  switch (x) { case 0: return core.ax0; case 1: return core.ax1; case 2: return core.ar; case 3: return core.mr0;
    case 4: return core.mr1; case 5: return uint32_t(sext(core.mr2, 8)) & kMask; case 6: return core.sr0; default: return core.sr1; }
}
uint32_t MstarDsp::aluY(unsigned y) {
  switch (y) { case 0: return core.ay0; case 1: return core.ay1; case 2: return core.af; default: return 0; }
}
uint32_t MstarDsp::macX(unsigned x) {
  switch (x) { case 0: return core.mx0; case 1: return core.mx1; case 2: return core.ar; case 3: return core.mr0;
    case 4: return core.mr1; case 5: return uint32_t(sext(core.mr2, 8)) & kMask; case 6: return core.sr0; default: return core.sr1; }
}
uint32_t MstarDsp::macY(unsigned y) {
  switch (y) { case 0: return core.my0; case 1: return core.my1; case 2: return core.mf; default: return 0; }
}
uint32_t MstarDsp::shiftX(unsigned x) {
  switch (x) { case 0: return core.si; case 2: return core.ar; case 3: return core.mr0; case 4: return core.mr1;
    case 5: return uint32_t(sext(core.mr2, 8)) & kMask; case 6: return core.sr0; case 7: return core.sr1; default: stop(0, "shifter xop 1 is reserved"); return 0; }
}

uint32_t MstarDsp::alu(uint32_t op, uint32_t x, uint32_t y, bool) {
  const uint32_t keep = (mstat & M_STICKYV) ? (astat & ~(AC | AN | AZ)) : (astat & ~(AC | AV | AN | AZ));
  uint32_t res = 0, fl = 0;
  auto nz = [&](uint32_t r) { r &= kMask; if (!r) fl |= AZ; if (r & kSign) fl |= AN; };
  auto add = [&](uint32_t a, uint32_t b, uint32_t cin) {   // a + b + cin with 24-bit flags
    const uint64_t s = uint64_t(a) + b + cin;
    const uint32_t r = uint32_t(s) & kMask;
    nz(r);
    if ((s >> kBits) & 1) fl |= AC;
    if ((a ^ r) & (b ^ r) & kSign) fl |= AV;
    return r;
  };
  const uint32_t c = (astat & AC) ? 1 : 0;
  switch (B(op, 13, 4)) {
    case 0x0: res = y; nz(res); break;                                          // PASS Y / CLEAR
    case 0x1: res = (y + 1) & kMask; nz(res); if (y == kSign - 1) fl |= AV; else if (y == kMask) fl |= AC; break;
    case 0x2: res = add(x, y, c); break;                                        // X + Y + C
    case 0x3: res = add(x, y, 0); break;                                        // X + Y
    case 0x4: res = ~y & kMask; nz(res); break;                                 // NOT Y
    case 0x5: res = (0 - y) & kMask; nz(res); if (y == kSign) fl |= AV; if (y == 0) fl |= AC; break;
    case 0x6: res = add(x, ~y & kMask, c); break;                               // X - Y + C - 1
    case 0x7: res = add(x, ~y & kMask, 1); break;                               // X - Y
    case 0x8: res = (y - 1) & kMask; nz(res); if (y == kSign) fl |= AV; else if (y == 0) fl |= AC; break;
    case 0x9: res = add(y, ~x & kMask, 1); break;                               // Y - X
    case 0xa: res = add(y, ~x & kMask, c); break;                               // Y - X + C - 1
    case 0xb: res = ~x & kMask; nz(res); break;                                 // NOT X
    case 0xc: res = x & y; nz(res); break;
    case 0xd: res = x | y; nz(res); break;
    case 0xe: res = x ^ y; nz(res); break;
    default: {                                                                   // ABS X
      res = (x & kSign) ? ((0 - x) & kMask) : x;
      astat = keep & ~AS;
      if (x == 0) fl |= AZ;
      if (x == kSign) fl |= AN | AV;
      if (x & kSign) fl |= AS;
      astat |= fl;
      return res;
    }
  }
  astat = keep | fl;
  return res;
}

void MstarDsp::aluOp(uint32_t op, int dest, bool constY) {
  const uint32_t x = aluX(B(op, 8, 3));
  uint32_t y;
  if (constY) {
    const unsigned k = B(op, 5, 3) | (B(op, 11, 2) << 3);
    const uint32_t bit = 1u << (k >> 1);
    y = (k & 1) ? (~bit & kMask) : bit;   // 2181 constant set {2^n, NOT 2^n}, widened to 24 bits (HYPOTHESIS)
  } else y = aluY(B(op, 11, 2));
  uint32_t r = alu(op, x, y, constY);
  if (dest == 0) {
    if ((mstat & M_SAT) && (astat & AV)) r = (astat & AC) ? kSign : (kSign - 1);
    core.ar = r;
  } else if (dest == 1) core.af = r;
}

int64_t MstarDsp::mrValue() const {
  return sext64((uint64_t(core.mr2 & 0xff) << 48) | (uint64_t(core.mr1) << 24) | core.mr0, 56);
}
void MstarDsp::setMr(int64_t v) {
  const uint64_t u = uint64_t(v);
  core.mr0 = uint32_t(u) & kMask; core.mr1 = uint32_t(u >> 24) & kMask; core.mr2 = uint32_t(u >> 48) & 0xff;
}

void MstarDsp::macOp(uint32_t op, int dest, bool squareX) {
  const unsigned fn = B(op, 13, 4);
  if (fn == 0) return;
  const unsigned shift = (mstat & M_INTEGER) ? 0 : 1;
  const uint32_t xr = macX(B(op, 8, 3)), yr = squareX ? xr : macY(B(op, 11, 2));
  const int64_t xs = sext(xr, kBits), ys = sext(yr, kBits), xu = xr, yu = yr;
  int64_t p;
  switch (fn) {
    case 0x1: case 0x2: case 0x3: case 0x4: case 0x8: case 0xc: p = xs * ys; break;
    case 0x5: case 0x9: case 0xd: p = xs * yu; break;
    case 0x6: case 0xa: case 0xe: p = xu * ys; break;
    default: p = xu * yu; break;
  }
  p = int64_t(uint64_t(p) << shift);
  int64_t res;
  const int64_t mr = mrValue();
  switch (fn) {
    case 0x2: case 0x8: case 0x9: case 0xa: case 0xb: res = mr + p; break;
    case 0x3: case 0xc: case 0xd: case 0xe: case 0xf: res = mr - p; break;
    default: res = p; break;
  }
  if (fn <= 3) {   // RND: add half an MR0 LSB-of-MR1, unbiased when MR0 was exactly 0x800000
    const bool tie = (uint64_t(res) & kMask) == kSign;
    res += kSign;
    if (tie) res &= ~(int64_t(1) << kBits);
  }
  res = sext64(uint64_t(res), 56);
  if (dest == 0) {
    setMr(res);
    const int64_t fits = sext64(uint64_t(res), 48);
    if (fits != res) astat |= MV; else astat &= ~MV;
  } else core.mf = uint32_t(uint64_t(res) >> 24) & kMask;
}

void MstarDsp::shiftOp(uint32_t op, int sc) {
  const uint32_t xr = shiftX(B(op, 8, 3));
  const int64_t xs = sext(xr, kBits);
  uint64_t sr = (uint64_t(core.sr1) << 24) | core.sr0;
  auto lsh = [](uint64_t v, int s) -> uint64_t { if (s >= 0) return s < 64 ? (v << s) : 0; return -s < 64 ? (v >> -s) : 0; };
  auto ash = [](int64_t v, int s) -> int64_t { if (s >= 0) return s < 64 ? int64_t(uint64_t(v) << s) : 0; return -s < 64 ? (v >> -s) : (v >> 63); };
  uint64_t res = 0;
  const unsigned fn = B(op, 11, 4);
  switch (fn) {
    case 0x0: case 0x1: res = lsh(uint64_t(xr) << 24, sc); break;                           // LSHIFT (HI)
    case 0x2: case 0x3: res = lsh(uint64_t(xr), sc); break;                                 // LSHIFT (LO)
    case 0x4: case 0x5: res = uint64_t(ash(int64_t(uint64_t(xs) << 24), sc)); break;        // ASHIFT (HI)
    case 0x6: case 0x7: res = uint64_t(ash(xs, sc)); break;                                 // ASHIFT (LO)
    case 0x8: case 0x9: {                                                                   // NORM (HI)
      int64_t v = int64_t(uint64_t(xs) << 24);
      if (sc > 0) {
        uint64_t u = ((uint64_t(v) & SR_MASK) >> 1) | ((astat & AC) ? (uint64_t(1) << 47) : 0);
        res = uint64_t(ash(sext64(u, 48), -(sc - 1)));
      } else res = lsh(uint64_t(v), -sc);
      break;
    }
    case 0xa: case 0xb: res = sc > 0 ? lsh(uint64_t(xr), -sc) : lsh(uint64_t(xr), -sc); break;  // NORM (LO)
    case 0xc: case 0xd: {                                                                   // EXP (HI / HIX)
      if (fn == 0xd && (astat & AV)) { core.se = 1; if (xs < 0) astat &= ~SS; else astat |= SS; return; }
      const uint32_t v = uint32_t(xs < 0 ? ~xs : xs) & kMask;
      int lz = 0; for (int b = kBits - 1; b >= 0 && !(v & (1u << b)); --b) ++lz;
      if (xs < 0) astat |= SS; else astat &= ~SS;
      core.se = -(lz - 1);
      return;
    }
    case 0xe: {                                                                             // EXP (LO)
      if (core.se == -int(kBits - 1)) {
        const uint32_t v = ((astat & SS) ? ~xr : xr) & kMask;
        int lz = 0; for (int b = kBits - 1; b >= 0 && !(v & (1u << b)); --b) ++lz;
        core.se = -int(kBits - 1 + lz);
      }
      return;
    }
    default: {                                                                              // EXPADJ
      const uint32_t v = uint32_t(xs < 0 ? ~xs : xs) & kMask;
      int lz = 0; for (int b = kBits - 1; b >= 0 && !(v & (1u << b)); --b) ++lz;
      const int r = lz - 1;
      if (r < -core.sb) core.sb = -r;
      return;
    }
  }
  res &= SR_MASK;
  if (fn & 1) sr |= res; else sr = res;
  core.sr0 = uint32_t(sr) & kMask; core.sr1 = uint32_t(sr >> 24) & kMask;
}

// ---------------------------------------------------------------- interrupts
void MstarDsp::raiseIrq(unsigned index) { if (index < irqLatch_.size()) irqLatch_[index] = true; }

void MstarDsp::checkIrqs() {
  for (unsigned k = 0; k < irqLatch_.size(); ++k) {
    if (!irqLatch_[k] || !(imask & (0x200u >> k))) continue;
    irqLatch_[k] = false;
    pcPush(pc_);
    statPush();
    pc_ = 4 + k * 4;
    idle_ = false;
    if (icntl & 0x10) imask &= ~(0x3ffu >> k); else imask &= ~0x3ffu;
    ++counters.irqs;
    return;
  }
}

// ---------------------------------------------------------------- execution
uint64_t MstarDsp::run(uint64_t n) {
  uint64_t done = 0;
  while (done < n && !stopped) {
    if (!hasImmPrefix_ && !hasPagePrefix_) checkIrqs();
    if (idle_) { ++counters.idles; break; }
    const uint32_t at = pc_;
    const uint32_t op = pm[at & (kPmWords - 1)] & kMask;
    if (at != loopEnd_) pc_ = (at + 1) & (kPmWords - 1);
    else if (condition(loopCond_)) pc_ = pcSp_ ? pcStack_[pcSp_ - 1] : pcStack_[0];
    else { loopPop(); pcPop(); pc_ = (at + 1) & (kPmWords - 1); }
    execute(op, at);
    if (stopped) { stopPc = at; break; }
    ++done; ++counters.instructions;
  }
  return done;
}

void MstarDsp::execute(uint32_t op, uint32_t at) {
  // A prefix applies to the next instruction only; an instruction that does not consume it is a stop condition.
  const bool hadImm = hasImmPrefix_, hadPage = hasPagePrefix_;
  // Short form: 14-bit signed offset from the instruction (established). With a 0x0780XX prefix the target is the
  // absolute address (P << 14) | field: 0x6B "CALL 0x0000" + P=2 -> 0x8000 and 0x3C/0x6D -> 0x8170/0x8750 all land
  // on the word after an RTS, the relative reading lands mid-function.
  auto rel = [&](uint32_t field) {
    if (hasImmPrefix_) { hasImmPrefix_ = false; ++counters.prefixImm; return ((immPrefix_ << 14) | field) & (kPmWords - 1); }
    return (at + uint32_t(sext(field, 14))) & (kPmWords - 1);
  };
  switch (B(op, 16, 8)) {
    case 0x00: if (op) stop(op, "nonzero word in the NOP row"); break;
    case 0x01: {
      const unsigned a = B(op, 4, 11);
      if (B(op, 15, 1)) { ++counters.ioWrites; if (ioWrite) ioWrite(a, readReg(0, B(op, 0, 4))); else stop(op, "IO write without a model"); }
      else { ++counters.ioReads; writeReg(0, B(op, 0, 4), ioRead ? ioRead(a) : 0); if (!ioRead) stop(op, "IO read without a model"); }
      break;
    }
    case 0x02:
      if (B(op, 15, 1)) idle_ = true;
      else if ((op & 0x7000) == 0) condition(B(op, 0, 4));   // flag-out pins: no modelled consumer
      else stop(op, "unknown 0x02 form");
      break;
    case 0x03: stop(op, "jump on FLAG_IN (pin not modelled)"); break;
    case 0x04:
      if (op & 0xfe00) { stop(op, "unknown 0x04 form"); break; }
      if (op & 0x1e0) ++counters.stackExtBits;   // HYPOTHESIS: MStar bits 5..8, effect unknown
      if (B(op, 4, 1)) pcPop();
      if (B(op, 3, 1)) loopPop();
      if (B(op, 2, 1)) cntrPop();
      if (B(op, 1, 1)) { if (B(op, 0, 1)) statPop(); else statPush(); }
      break;
    case 0x05:
      if (astat & MV) setMr((core.mr2 & 0x80) ? -(int64_t(1) << 47) : ((int64_t(1) << 47) - 1));
      break;
    case 0x06: {   // DIVS
      const uint32_t x = aluX(B(op, 8, 3)), y = aluY(B(op, 11, 2));
      const uint32_t t = x ^ y;
      astat = (astat & ~AQ) | (((t >> (kBits - 1)) & 1) ? AQ : 0);
      core.af = ((y << 1) | (core.ay0 >> (kBits - 1))) & kMask;
      core.ay0 = ((core.ay0 << 1) | ((t >> (kBits - 1)) & 1)) & kMask;
      break;
    }
    case 0x07:
      if ((op & 0xff00) == 0x8000) { hasImmPrefix_ = true; immPrefix_ = op & 0xff; return; }      // HYPOTHESIS
      if ((op & 0xf0ff) == 0xc000) { hasPagePrefix_ = true; pagePrefix_ = B(op, 10, 2); return; } // HYPOTHESIS
      if ((op & 0xf8ff) == 0x1000) {   // DIVQ
        const uint32_t x = aluX(B(op, 8, 3));
        const uint32_t r = ((astat & AQ) ? core.af + x : core.af - x) & kMask;
        const uint32_t t = r ^ x;
        astat = (astat & ~AQ) | (((t >> (kBits - 1)) & 1) ? AQ : 0);
        core.af = ((r << 1) | (core.ay0 >> (kBits - 1))) & kMask;
        core.ay0 = ((core.ay0 << 1) | ((~t >> (kBits - 1)) & 1)) & kMask;
        break;
      }
      stop(op, "unknown 0x07 extension word");
      break;
    case 0x09: { const unsigned t = B(op, 2, 3); dagModify(t, (t & 4) | (op & 3)); break; }
    case 0x0a: if (condition(B(op, 0, 4))) { pc_ = pcPop(); if (B(op, 4, 1)) statPop(); } break;
    case 0x0b:
      if (condition(B(op, 0, 4))) { if (B(op, 4, 1)) pcPush(pc_); pc_ = i[4 + B(op, 6, 2)] & (kPmWords - 1); }
      break;
    case 0x0c: {
      uint32_t v = mstat;
      auto bit = [&](unsigned sel, unsigned val, uint32_t mask) { if (B(op, sel, 1)) v = B(op, val, 1) ? (v | mask) : (v & ~mask); };
      bit(3, 2, 0x40); bit(13, 12, M_INTEGER); bit(15, 14, 0x20); bit(5, 4, M_BANK); bit(7, 6, M_REVERSE); bit(9, 8, M_STICKYV); bit(11, 10, M_SAT);
      setMstat(v);
      break;
    }
    case 0x0d: writeReg(B(op, 10, 2), B(op, 4, 4), readReg(B(op, 8, 2), B(op, 0, 4))); break;
    case 0x0e: if (condition(B(op, 0, 4))) shiftOp(op, core.se); break;
    case 0x0f: shiftOp(op, int8_t(op & 0xff)); break;
    case 0x10: { const uint32_t t = readReg(0, B(op, 0, 4)); shiftOp(op, core.se); writeReg(0, B(op, 4, 4), t); break; }
    case 0x11:
      if (B(op, 15, 1)) { pmDataWrite(op, readReg(0, B(op, 4, 4))); shiftOp(op, core.se); }
      else { const uint32_t v = pmDataRead(op); shiftOp(op, core.se); writeReg(0, B(op, 4, 4), v); }
      break;
    case 0x12:
      if (B(op, 15, 1)) { dag1Write(op, readReg(0, B(op, 4, 4))); shiftOp(op, core.se); }
      else { const uint32_t v = dag1Read(op); shiftOp(op, core.se); writeReg(0, B(op, 4, 4), v); }
      break;
    case 0x13:
      if (B(op, 15, 1)) { dag2Write(op, readReg(0, B(op, 4, 4))); shiftOp(op, core.se); }
      else { const uint32_t v = dag2Read(op); shiftOp(op, core.se); writeReg(0, B(op, 4, 4), v); }
      break;
    case 0x14: case 0x15: case 0x16: case 0x17:   // DO UNTIL (end relative to the DO instruction: established)
      loopPush(rel(B(op, 4, 14)), B(op, 0, 4));
      pcPush(pc_);
      break;
    case 0x18: case 0x19: case 0x1a: case 0x1b: {   // JUMP (relative: established)
      const uint32_t t = rel(B(op, 4, 14));
      if (condition(B(op, 0, 4))) pc_ = t;
      break;
    }
    case 0x1c: case 0x1d: case 0x1e: case 0x1f: {   // CALL (relative: established)
      const uint32_t t = rel(B(op, 4, 14));
      if (condition(B(op, 0, 4))) { pcPush(pc_); pc_ = t; }
      break;
    }
    case 0x20: case 0x21: if (condition(B(op, 0, 4))) macOp(op, 0, (op & 0x0018f0) == 0x10); break;
    case 0x22: case 0x23: if (condition(B(op, 0, 4))) aluOp(op, 0, B(op, 4, 1)); break;
    case 0x24: case 0x25: if (condition(B(op, 0, 4))) macOp(op, 1, (op & 0x0018f0) == 0x10); break;
    case 0x26: case 0x27: if (condition(B(op, 0, 4))) aluOp(op, 1, B(op, 4, 1)); break;
    case 0x28: case 0x29: { const uint32_t t = readReg(0, B(op, 0, 4)); macOp(op, 0); writeReg(0, B(op, 4, 4), t); break; }
    case 0x2a: case 0x2b:
      if ((op & 0xff) == 0xaa) aluOp(op, 2);
      else { const uint32_t t = readReg(0, B(op, 0, 4)); aluOp(op, 0); writeReg(0, B(op, 4, 4), t); }
      break;
    case 0x2c: case 0x2d: { const uint32_t t = readReg(0, B(op, 0, 4)); macOp(op, 1); writeReg(0, B(op, 4, 4), t); break; }
    case 0x2e: case 0x2f: { const uint32_t t = readReg(0, B(op, 0, 4)); aluOp(op, 1); writeReg(0, B(op, 4, 4), t); break; }
    case 0x30: case 0x31: case 0x32: case 0x33: case 0x34: case 0x35: case 0x36: case 0x37:
    case 0x38: case 0x39: case 0x3a: case 0x3b: case 0x3c: case 0x3d: case 0x3e: case 0x3f:
      // MStar: I register <-> DM direct, 16-bit address (bits 19:4), bit 3 = write, bits 2:0 = I0..I7 (HYPOTHESIS:
      // "I5 = DM(0x2DF7); CALL (I5)" then calls the function pointer the init code stored at DM 0x2DF7, and
      // "I5 = DM(p); DM(I5,M5) = x; MODIFY(I5,M5); DM(p) = I5" is a pointer bump).
      if (B(op, 3, 1)) dmWrite(B(op, 4, 16), i[op & 7]);
      else i[op & 7] = dmRead(B(op, 4, 16)) & 0xffff;
      break;
    case 0x40: case 0x41: case 0x42: case 0x43: case 0x44: case 0x45: case 0x46: case 0x47:
    case 0x48: case 0x49: case 0x4a: case 0x4b: case 0x4c: case 0x4d: case 0x4e: case 0x4f:
      writeReg(0, B(op, 0, 4), takeImmPrefix(B(op, 4, 16), 16));
      break;
    default: {
      const unsigned top = B(op, 16, 8);
      if (top >= 0x50 && top < 0x80) {
        const unsigned kind = (top - 0x50) >> 1;   // 0..23
        const unsigned mem = kind >> 2;            // 0 PM read, 1 PM write, 2 DAG1 read, 3 DAG1 write, 4 DAG2 read, 5 DAG2 write
        const unsigned unit = kind & 3;            // 0 MAC->MR, 1 ALU->AR, 2 MAC->MF, 3 ALU->AF
        const unsigned dreg = B(op, 4, 4);
        auto compute = [&] { if (unit == 0) macOp(op, 0); else if (unit == 1) aluOp(op, 0); else if (unit == 2) macOp(op, 1); else aluOp(op, 1); };
        if (mem & 1) {
          const uint32_t v = readReg(0, dreg);
          if (mem == 1) pmDataWrite(op, v); else if (mem == 3) dag1Write(op, v); else dag2Write(op, v);
          compute();
        } else {
          const uint32_t v = mem == 0 ? pmDataRead(op) : mem == 2 ? dag1Read(op) : dag2Read(op);
          compute();
          writeReg(0, dreg, v);
        }
      } else if (top >= 0x80 && top < 0xa0) {   // DM direct: 16-bit address (HYPOTHESIS), register group from prefix 0x07CG00
        const uint32_t a = B(op, 4, 16);
        unsigned grp = 0;
        if (hasPagePrefix_) { hasPagePrefix_ = false; ++counters.prefixPage; grp = pagePrefix_; }
        if (top < 0x90) writeReg(grp, B(op, 0, 4), dmRead(a)); else dmWrite(a, readReg(grp, B(op, 0, 4)));
      } else if (top >= 0xa0 && top < 0xc0) {   // DM write immediate via DAG
        const uint32_t v = takeImmPrefix(B(op, 4, 16), 16);
        if (top < 0xb0) dag1Write(op, v); else dag2Write(op, v);
      } else if (top >= 0xc0) {                 // compute with DM (DAG1) read to X and PM (DAG2) read to Y
        static const unsigned xd[4] = {0, 1, 2, 3};   // AX0 AX1 MX0 MX1 (group 0 codes)
        static const unsigned yd[4] = {4, 5, 6, 7};   // AY0 AY1 MY0 MY1
        if (B(op, 17, 1)) aluOp(op, 0); else macOp(op, 0);
        const uint32_t dv = dag1Read(op), pv = pmDataRead(op >> 4);
        writeReg(0, xd[B(op, 18, 2)], dv);
        writeReg(0, yd[B(op, 20, 2)], pv);
      } else stop(op, "reserved opcode row");
      break;
    }
  }
  if ((hadImm && hasImmPrefix_) || (hadPage && hasPagePrefix_)) stop(op, "prefix not consumed by the following instruction");
}

}  // namespace manta
