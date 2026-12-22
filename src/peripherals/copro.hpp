// EXPLORATORY multimedia coprocessor (AEON / OpenRISC) running the ORIGINAL image that the original MIPS firmware loaded into DRAM
// (resource 61 for multimedia, resource 51 for DTV). The host does not select or replace the guest program.
// Nothing is supplied for hardware whose behaviour is unknown: an access outside the modelled set stops the coprocessor (strict) unless the
// labelled `zeroUnknownReads` hypothesis is on, in which case unknown reads return 0 and are listed in the summary.
//
// Modelled, with the evidence for each in docs/multimedia-copro-or1k.md:
//  * DRAM: CP physical address == MIPS physical address (MIU0 at 0, MIU1 at 0x08000000), shared with the MIPS engine.
//  * 16550-style UART at 0x90000000 (THR text captured; LSR reports ready).
//  * RIU window at 0xA0200000+off == MIPS RIU 0x1F200000+off. The mailbox bytes 0x6700..0x677F are the SAME storage the MIPS firmware uses.
//  * Interrupt controller words 0x3290..0x32FF: mask words are plain storage (a cleared bit enables, as the firmware's own unmask code does);
//    the default source is the MIPS->AEON mailbox113. Candidate TS input also connects TSP2AEON47 to its ORIGINAL producer FIRE bit.
//    Outputs use PIC line2 and the guest's own mask words; no ISR or mailbox response is supplied by the host.
#pragma once
#include "cpu/or1k.hpp"
#include "cpu/or1k_observations.hpp"
#include "peripherals/jpd.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>
namespace manta {
class Copro {
public:
  static constexpr uint32_t kWindow = 0xA0200000u, kWindowSize = 0x100000u;
  static constexpr uint32_t kMailBase = 0x6700u, kMailEnd = 0x6800u;
  static constexpr uint32_t kIntcBase = 0x3290u, kIntcEnd = 0x3300u;
  uint8_t* ram = nullptr;
  size_t ramSize = 0;
  bool realtime = false;   // EXPLORATORY --exploratory-copro-realtime (see slice())
  bool uartPace = false;   // EXPLORATORY --exploratory-copro-uart-pace: a THR write keeps LSR THRE/TEMT clear for one character time (see uartWrite)
  bool zeroUnknownReads = false;                                          // LABELLED HYPOTHESIS: unknown registers read as 0
  std::function<std::optional<uint32_t>()> geStatusRead;                    // GE command-queue status register (RIU+0x501C) as the shared GE model reports it; unset = plain latch/zero behaviour
  std::function<bool(uint32_t, uint8_t&)> mailRead;                        // shared RIU byte storage (known bytes only)
  std::function<void(uint32_t, uint8_t)> mailWrite;
  // EXPLORATORY --exploratory-copro-media: hardware interrupt 61 (audio decoder DSP, OS vector 0x3D), index 0x20 + bit 29: status 0x32B5 and mask 0x3295,
  // bit 5. Latched; the dispatcher clears it by writing the status word back (0xC58B8).
  bool audioIrqPending = false;
  void raiseAudioIrq() { if (started && !stopped) { audioIrqPending = true; updateIrq(); } }
  std::function<bool()> tspFiqPending; // candidate source47, derived only from original TSP's AEON notification FIRE bit
  // Coherent connection to the board's existing RIU devices. No value is
  // supplied unless their known-bit mask covers the complete read.
  std::function<std::optional<uint32_t>(uint32_t,unsigned)> peripheralRead;
  std::function<uint32_t(uint32_t,unsigned)> peripheralKnown;
  std::function<void(uint32_t,unsigned,uint32_t)> peripheralWrite;
  std::function<void(uint32_t,unsigned,uint32_t,uint32_t)> peripheralWriteKnown;
  // EXPLORATORY --exploratory-copro-media: register blocks the original movie player on the coprocessor drives, answered by the board's
  // existing models (TSP) or by a media model. Return false = not owned, fall through to the default behaviour.
  std::function<bool(uint32_t,unsigned,uint32_t&)> mediaRead;
  std::function<bool(uint32_t,unsigned,uint32_t)> mediaWrite;
  bool deferIdentityCache=false;
  std::function<uint32_t(uint32_t,unsigned)> identityObservation;
  std::function<bool(uint32_t,unsigned)> ramKnown;
  std::function<void(uint32_t,unsigned,uint32_t)> ramUnknown;
  uint64_t deferredIdentityReads=0;
  bool trackUnknown=false;
  void knownSnapshot(snap::Ar& a){a.tag("cpknown");observations_.serialize(a);a(intcBitKnown_,ramMasks_,ramOrigins_,deferredIdentityReads);}
  std::function<void(uint32_t, size_t)> ramWritten;                        // bookkeeping hook for CP stores into DRAM
  std::function<void(const std::string&, uint32_t, unsigned, uint32_t, const std::string&)> event;
  std::string uart, stopReason;
  std::map<uint32_t, uint64_t> unknownReads;                               // address -> count (zeroUnknownReads only)
  std::function<void()> onReply;   // the coprocessor fired its reply mailbox (mailbox 1 control bit 0 set)
  struct IoStat { uint64_t reads = 0, writes = 0; uint32_t last = 0, firstPc = 0; };
  std::map<uint32_t, IoStat> ioLog;   // every other peripheral-window / 0xB0000000 access by address (capped at 600 distinct addresses)
  void ioNote(uint32_t a, bool write, uint32_t v) {
    seqNote(a, write, v);
    if (ioLog.size() >= 600 && !ioLog.count(a)) return;
    auto& s = ioLog[a];
    if (!s.reads && !s.writes) s.firstPc = cpu_.pc();
    (write ? s.writes : s.reads)++;
    s.last = v;
  }
  bool jpdEnabled = false;            // EXPLORATORY JPEG decoder block model (peripherals/jpd.hpp)
  Jpd jpd;
  uint32_t captureAddr = 0;           // diagnostic: record the sequence of values the coprocessor writes to this peripheral address (first 16384)
  std::vector<uint32_t> captured;
  uint32_t seqLo = 0, seqHi = 0;      // diagnostic: ordered access sequence (kind, address, value, pc) for peripheral addresses in [seqLo, seqHi), first 6000
  std::vector<std::array<uint32_t, 4>> seq;
  void seqNote(uint32_t a, bool write, uint32_t v) { if (seqHi && a >= seqLo && a < seqHi && seq.size() < 6000) seq.push_back({write ? 1u : 0u, a, v, cpu_.pc()}); }
  std::vector<uint32_t> pcWatch;           // diagnostic (--diagnostic-copro-watch-pc): READ-ONLY, log r1..r8/r11/r13/r15 whenever one of these PCs executes
  std::vector<std::string> pcWatchLog;     // first 4000 hits
  void pcWatchHit(uint32_t pc) {
    if (pcWatchLog.size() >= 4000) return;
    for (uint32_t p : pcWatch) if (p == pc) {
      std::string o = hex8(pc) + " @" + std::to_string(cpu_.instructions());
      for (unsigned r : {1u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u, 11u, 13u, 15u}) o += " r" + std::to_string(r) + "=" + hex8(cpu_.reg(r));
      pcWatchLog.push_back(std::move(o));
      return;
    }
  }
  uint32_t watchAddr = 0;   // diagnostic only
  std::vector<std::string> notes, mailLog;   // mailLog: every MIPS->CP fire and CP->MIPS reply (first 6000)
  void logMail(const std::string& m) { if (mailLog.size() < 6000) mailLog.push_back(m); }
  std::string mailDesc(uint32_t base) {
    std::string o;
    for (uint32_t k : {1u, 4u, 5u}) { uint8_t v = 0; mailRead && mailRead(0x1f200000u + base + k, v); o += (k == 1 ? "cls=" : k == 4 ? " cmd=" : " n=") + hex8(v).substr(6); }
    o += " p="; for (uint32_t k = 8; k < 32; ++k) { if (k & 2) continue; uint8_t v = 0; mailRead && mailRead(0x1f200000u + base + k, v); o += hex8(v).substr(6); }
    return o;
  }
  void note(const std::string& m) { if (notes.size() < 64) notes.push_back(m); }
  uint64_t starts = 0, holds = 0;
  uint64_t unknownReadTotal = 0;
  uint64_t mailboxIrqs = 0, hostNotifies = 0, latchedWrites = 0;
  std::map<uint32_t, uint8_t> latch;   // writes to registers whose effect is unknown: stored so the CP reads back what it wrote ("write latch only")
  bool started = false, stopped = false;

  void rebind() {   // (re)attach the bus callbacks; used by start() and after a snapshot restore
    cpu_.read = [this](uint32_t a, unsigned n) {
      lastReadMask_=n==4?0xffffffffu:(1u<<(n*8))-1;lastReadOrigin_=0;
      auto value=busRead(a,n);
      if(tspFiqPending && a>=kWindow && a<kWindow+kWindowSize)updateIrq();
      if(trackUnknown && inInstruction_ && observations_.access.kind==1)observations_.loaded(lastReadMask_,lastReadOrigin_);
      return value;
    };
    cpu_.write = [this](uint32_t a, unsigned n, uint32_t v) { busWrite(a, n, v);if(tspFiqPending && a>=kWindow && a<kWindow+kWindowSize)updateIrq(); };
    if(trackUnknown)cpu_.beforeInstruction=[this](uint32_t,uint32_t word){
      inInstruction_=true;observations_.begin(word,[this](unsigned r){return cpu_.reg(r);},(cpu_.sr()&Or1k::kF)!=0);
    };
    else if (!pcWatch.empty()) cpu_.beforeInstruction = [this](uint32_t pc, uint32_t) { pcWatchHit(pc); };
    else cpu_.beforeInstruction={};
  }
  void serialize(snap::Ar& a) {   // snapshot state of the running coprocessor (DRAM is in the machine's own section)
    a.tag("copro");
    a(started, stopped, stopReason, uart, intc_, intcKnown_, irqLine2_, intcWrites_, mailboxIrqs, hostNotifies, latchedWrites, starts, holds, unknownReadTotal, dlab_,
      latch, unknownReads, mailLog, notes);
    cpu_.serialize(a);
    jpd.serialize(a);
    if (a.loading() && started) { rebind(); cpu_.bigEndian = false; cpu_.setLevel(2, irqLine2_); }
  }
  void start(uint32_t entry = 0x100) {   // 0x100 is the architectural OpenRISC reset vector
    rebind();
    cpu_.reset(entry);
    uartBusyUntil_ = 0;   // counted in instructions since the reset
    intc_.fill(0); intcKnown_.fill(0); latch.clear(); dlab_ = 0; irqLine2_ = false;
    ++starts;
    started = true;
    stopped = false;
    observations_.reset();intcBitKnown_.fill(0);inInstruction_=false;
    stopReason.clear();
    updateIrq();
  }
  // Run up to `budget` instructions; stops early (and permanently) at the first unmodelled access.
  void run(uint64_t budget) {
    if (!started || stopped) return;
    if(tspFiqPending)updateIrq();
    if (watchAddr && ram) {   // diagnostic: report changes to a watched DRAM word made by anyone but the coprocessor
      uint32_t cur; std::memcpy(&cur, ram + watchAddr, 4);
      if (cur != watchLast_) {
        note("host changed " + hex8(watchAddr) + " " + hex8(watchLast_) + " -> " + hex8(cur) + " before cp instr " + std::to_string(cpu_.instructions()));
        watchLast_ = cur;
      }
    }
    try {
      for (uint64_t i = 0; i < budget; ++i) {
        inInstruction_=false;
        if(trackUnknown && !(intcBitKnown_[0x329c-kIntcBase]&2) && (cpu_.sr()&Or1k::kIEE) && (cpu_.picmr()&4) && pending113())
          throw std::runtime_error("INVALID interrupt-mask bit affects a pending mailbox interrupt");
        if(trackUnknown && tspFiqPending && tspFiqPending() && !(intcBitKnown_[0x3291-kIntcBase]&0x80) && (cpu_.sr()&Or1k::kIEE) && (cpu_.picmr()&4))
          throw std::runtime_error("INVALID interrupt-mask bit affects a pending TSP interrupt");
        ring_[ringPos_++ & 63] = cpu_.pc();
        if (cpu_.pc() >= ramSize) { stop("instruction fetch outside DRAM at " + hex8(cpu_.pc()) + "; r6=" + hex8(cpu_.reg(6)) + " r7=" + hex8(cpu_.reg(7)) + " r9=" + hex8(cpu_.reg(9)) + " r11=" + hex8(cpu_.reg(11)) + "; last pcs " + recentPcs()); return; }
        if (!cpu_.step()) { stop("halted"); return; }
        inInstruction_=false;
      }
    } catch (const std::exception& e) { inInstruction_=false;stop(e.what()); }
  }
  // The guest wrote a reset-control value other than "run": the core stops executing until the next start (state is rebuilt by start()).
  void hold(uint32_t value) {
    if (!started) return;
    ++holds;
    note("reset-control write " + hex8(value) + " at cp instr " + std::to_string(cpu_.instructions()) + ": coprocessor held");
    stopped = true;
    stopReason = "held in reset by the guest";
  }
  // The MIPS side stored to the shared mailbox window or the reset-control byte.
  void mipsWrote(uint32_t riuAddr, unsigned n, uint32_t v) {
    if (!started) return;
    if (riuAddr < 0x1f200000u + kMailEnd && riuAddr + n > 0x1f200000u + kMailBase) {
      if (riuAddr <= 0x1f206700u && riuAddr + n > 0x1f206700u && ((v >> (8 * (0x1f206700u - riuAddr))) & 1)) logMail("MIPS fire @cp" + std::to_string(cpu_.instructions()) + " " + mailDesc(0x6700));
      if (riuAddr >= 0x1f206704u) logMail("MIPS wrote " + hex8(riuAddr) + "/" + std::to_string(n) + "=" + hex8(v) + " @cp" + std::to_string(cpu_.instructions()));
      updateIrq();
    }
    (void)v;
  }
  uint64_t instructions() const { return cpu_.instructions(); }
  uint32_t pc() const { return cpu_.pc(); }
  // One host service slice: the MIPS has run 0x4000 more instructions. Default (host speed policy, unchanged): after boot the idle loop
  // (0x806bc..0x807fc, no mailbox interrupt) only has its timer advanced and busy code runs at 1/16 rate. While the idle loop is skipped no
  // tick interrupt is serviced, so the coprocessor's millisecond clock stands still and its OS timeouts and 300 ms media heartbeat never fire.
  // EXPLORATORY --exploratory-copro-realtime: code runs 1:1 with the MIPS, except in the firmware's delay loop (0x806EC, which is also its
  // idle task): there 0x100 instructions run and the timer then moves on, but never past the next tick, so no tick is late or lost. A skip that
  // ran past ticks, or that also hit working code reading the clock, made the MIPS stop a movie after about 16 s.
  bool inDelayLoop() const {   // 0x80718..0x8072C, or its clock read (0x806BC -> 0x807F0) with the return address in the loop
    const uint32_t p = cpu_.pc();
    return (p >= 0x80718 && p <= 0x8072c) || (((p >= 0x806bc && p <= 0x806c0) || (p >= 0x807f0 && p <= 0x807f8)) && cpu_.reg(9) == 0x80720);
  }
  void slice(bool postBoot) {
    const uint32_t p = cpu_.pc();
    const bool idle = postBoot && !irqLine2() && p >= 0x806bcu && p <= 0x807fcu;
    if (realtime) {
      for (uint32_t left = 0x4000; left && started && !stopped;) {
        const bool waiting = postBoot && inDelayLoop();
        const uint32_t n = std::min(left, waiting ? 0x100u : 0x400u);
        run(n); left -= n;
        if (waiting && left && inDelayLoop()) { const uint32_t skip = std::min(left, cpu_.untilTick()); if (skip) advanceTimer(skip); left -= skip; }
      }
      return;
    }
    if (idle) advanceTimer(0x4000); else run(postBoot ? 0x400 : 0x4000);
  }
  void advanceTimer(uint32_t n) { if (started && !stopped) { cpu_.advanceTimer(n); skippedCycles_ += n; } }
  // Core clock as the coprocessor sees it: executed instructions plus cycles the host skipped (idle sleep, --exploratory-copro-throttle-time).
  uint64_t clock() const { return cpu_.instructions() + skippedCycles_; }
  bool irqLine2() const { return irqLine2_; }
  uint64_t intcWrites() const { return intcWrites_; }
  std::pair<uint16_t,uint16_t> observedMaskWord(uint32_t off)const{
    if(off<kIntcBase || off+1>=kIntcEnd)throw std::runtime_error("CP mask observation outside INTC");
    const auto i=off-kIntcBase;
    return {uint16_t(intc_[i]|(uint16_t(intc_[i+1])<<8)),uint16_t(intcBitKnown_[i]|(uint16_t(intcBitKnown_[i+1])<<8))};
  }

private:
  Or1k cpu_;
  bool irqLine2_ = false;
  uint64_t intcWrites_ = 0;
  std::array<uint8_t, kIntcEnd - kIntcBase> intc_{}, intcKnown_{};
  std::array<uint32_t, 64> ring_{};
  uint64_t ringPos_ = 0;
  uint32_t watchLast_ = 0;
  uint32_t dlab_ = 0, uartDivisor_ = 0;
  uint64_t uartBusyUntil_ = 0, skippedCycles_ = 0;
  Or1kObservations observations_;
  bool inInstruction_=false;
  uint32_t lastReadMask_=0xffffffffu;
  uint32_t lastReadOrigin_=0;
  std::array<uint8_t,kIntcEnd-kIntcBase> intcBitKnown_{};
  std::map<uint32_t,uint8_t> ramMasks_;
  std::map<uint32_t,uint32_t> ramOrigins_;
  bool identitySignature()const{
    static constexpr uint32_t words[]={0x18e00015,0xd5271b40,0x84e30198,0x18c00015,0xdd263b44,0x84e3019c,0x9cc64b44,0xd8063802,
      0x84e3019c,0xb8e70048,0xd8063803,0x18e00800,0xd4063804,0x18e04000,0x44004800,0xd4063808};
    return ram && ramSize>=0xc8494 && std::memcmp(ram+0xc8454,words,sizeof(words))==0;
  }
  static std::string hex8(uint32_t v) { char b[12]; std::snprintf(b, sizeof b, "%08x", v); return b; }
  std::string recentPcs() const {
    std::string o;
    for (uint64_t k = ringPos_ > 24 ? ringPos_ - 24 : 0; k < ringPos_; ++k) o += hex8(ring_[k & 63]) + " ";
    return o;
  }

  void stop(const std::string& why) {
    stopped = true;
    stopReason = why;
    if (notes.size() < 256) notes.push_back("stopped at cp instr " + std::to_string(cpu_.instructions()) + ": " + why);   // kept when a later guest reset clears stopReason
    if (event) event("copro_stop", cpu_.pc(), 4, uint32_t(cpu_.instructions()), why);
  }
  [[noreturn]] void fail(const char* what, uint32_t a, unsigned n) {
    char b[96];
    std::snprintf(b, sizeof b, "unmodelled %s%u at %08x (pc %08x)", what, n, a, cpu_.pc());
    throw std::runtime_error(b);
  }
  void countUnknown(uint32_t a) { ++unknownReadTotal; if (unknownReads.size() < 512 || unknownReads.count(a)) ++unknownReads[a]; }
  static bool isStatus(uint32_t off) { return (off >= 0x32B0 && off < 0x32C0) || (off >= 0x32F0 && off < 0x3300); }
  uint8_t mailByte(uint32_t off) {
    uint8_t v = 0;
    if (!mailRead || !mailRead(0x1f200000u + off, v)) {
      // LABELLED HYPOTHESIS (Blaupunkt OKbin, 2026-12-05; only with zeroUnknownReads): the coprocessor's own reply area 0x6780..0x67BF holds its reset value 0
      // until somebody writes it. The OKbin coprocessor firmware reads its reply status byte 0x67BD at startup; stopping there leaves every later MIPS mailbox
      // request unanswered and the application waits forever.
      if (zeroUnknownReads && off >= 0x6780u && off < 0x67C0u) { countUnknown(0x1f200000u + off); return 0; }
      throw std::runtime_error("mailbox byte " + std::to_string(off) + " read before any side defined it");
    }
    return v;
  }
  bool pending113() {
    uint8_t v = 0;
    return mailRead && mailRead(0x1f200000u + kMailBase, v) && (v & 1);
  }
  void updateIrq() {
    // enabled when the firmware cleared the mask bit (mask word 0x3298/0x329C, bit 17 = upper half bit 1)
    bool maskKnown = trackUnknown?(intcBitKnown_[0x329C-kIntcBase]&2)!=0:intcKnown_[0x329C - kIntcBase] != 0;
    bool masked = !maskKnown || (intc_[0x329C - kIntcBase] & 2);
    const bool mailboxLevel=pending113() && !masked;
    bool tspLevel=false;
    if(tspFiqPending){const auto index=0x3291-kIntcBase;
      const bool known=trackUnknown?(intcBitKnown_[index]&0x80)!=0:intcKnown_[index]!=0;
      tspLevel=tspFiqPending() && known && !(intc_[index]&0x80);
    }
    const bool audioLevel=audioIrqPending && intcKnown_[0x3295-kIntcBase] && !(intc_[0x3295-kIntcBase]&0x20);
    const bool level=mailboxLevel || tspLevel || audioLevel;
    if (mailboxLevel && !irqLine2_) ++mailboxIrqs;
    irqLine2_ = level;
    cpu_.setLevel(2, level);
  }
  // ASSUMPTION (labelled): 0x80000000..0x8FFFFFFF is a cached alias of the same DRAM (KSEG0-style; MIU1 at 0x88000000); the shared-memory structures the MIPS firmware
  // publishes (e.g. the ImageDecoder version block at 0x808AC0F0) are addressed that way by the coprocessor firmware.
  // ASSUMPTION (labelled, Blaupunkt OKbin 2026-12-05): the RIU register base the MIPS side hands the coprocessor firmware is the MIPS KSEG1 view 0xBF200000
  // (MDrv_MMIO_GetBASE); the coprocessor uses it as is, so 0xBF200000.. must reach the same registers as its own 0xA0200000 window.
  static uint32_t unalias(uint32_t a) {
    if (a >= 0xBF200000u && a < 0xBF300000u) return a - 0xBF200000u + kWindow;
    return (a >= 0x80000000u && a < 0x90000000u) ? a - 0x80000000u : a;
  }
  uint32_t busRead(uint32_t a, unsigned n) {
    a = unalias(a);
    if (a < ramSize) {
      if (uint64_t(a) + n > ramSize) fail("read", a, n);
      uint32_t mask=0,joinedOrigin=0;bool haveOrigin=false,conflictingOrigins=false;
      for(unsigned i=0;i<n;++i){
        auto it=ramMasks_.find(a+i);const bool externalClean=ramKnown && ramKnown(a+i,1);
        // The shared board observer has byte granularity. Another CPU may
        // have overwritten this byte since our last store, even with the
        // same concrete value. Never reuse a stale CP partial mask/origin
        // to promote any of that new invalid observation to known bits.
        uint8_t known=ramKnown?(externalClean?255:0):it!=ramMasks_.end()?it->second:255;
        mask|=uint32_t(known)<<(8*i);
        if(known!=255){auto origin=ramOrigins_.find(a+i);const uint32_t o=ramKnown || origin==ramOrigins_.end()?0:origin->second;if(!haveOrigin){joinedOrigin=o;haveOrigin=true;}else if(joinedOrigin!=o)conflictingOrigins=true;}
      }
      lastReadOrigin_=conflictingOrigins?0:joinedOrigin;
      const uint32_t full=n==4?0xffffffffu:(1u<<(n*8))-1;
      if(mask!=full && (!trackUnknown || !inInstruction_ || observations_.access.kind!=1))
        throw std::runtime_error("coprocessor instruction/read of INVALID cached RAM at "+hex8(a));
      lastReadMask_=mask;
      uint32_t v = 0;
      std::memcpy(&v, ram + a, n);
      return v;
    }
    if (a >= 0x90000000u && a < 0x90000008u) return (a & 7) == 5 ? (uartPace && clock() < uartBusyUntil_ ? 0x00u : 0x60u) : (a & 7) == 2 ? 0x01u : 0u;
    if (a >= kWindow && a < kWindow + kWindowSize) {
      uint32_t off = a - kWindow, v = 0;
      if (jpdEnabled && jpd.owns(off, n)) { v = jpd.read(off, n); ioNote(a, false, v); return v; }
      if (mediaRead && mediaRead(off, n, v)) { ioNote(a, false, v); return v; }
      if (off >= kMailBase && off + n <= kMailEnd) {
        lastReadMask_=0;lastReadOrigin_=0x1f200000u+off;
        for (unsigned i = 0; i < n; ++i) {
          uint8_t byte=0;
          if(mailRead && mailRead(0x1f200000u+off+i,byte)){
            v|=uint32_t(byte)<<(8*i);lastReadMask_|=255u<<(8*i);
          }else if(trackUnknown && peripheralRead){
            const auto value=peripheralRead(off+i,1);
            if(!value)fail("undefined mailbox read",a,n);
            v|=(*value&255u)<<(8*i);
            lastReadMask_|=(peripheralKnown?peripheralKnown(off+i,1)&255u:0u)<<(8*i);
          }else v|=uint32_t(mailByte(off+i))<<(8*i);
        }
        return v;
      }
      if (off >= kIntcBase && off + n <= kIntcEnd) {
        if (isStatus(off)) {
          for (unsigned i = 0; i < n; ++i) {
            uint32_t o = off + i;
            // Mailbox113 and, only when attached, original TSP source47.
            uint8_t b = (o == 0x32BC && pending113()) ? 2 : 0;
            if(o==0x32b1 && tspFiqPending && tspFiqPending())b|=0x80;
            if(o==0x32b5 && audioIrqPending)b|=0x20;
            // With the connected RIU fabric, pending status is derived from
            // the configured device sources. Other devices have no wired CP
            // interrupt output; this is a bounded fabric, not a read-zero
            // fallback for unknown registers.
            if (o != 0x32BC && !zeroUnknownReads && !trackUnknown) fail("status read", a, n);
            v |= uint32_t(b) << (8 * i);
          }
          return v;
        }
        lastReadMask_=0;lastReadOrigin_=0x1f200000u+off;
        for (unsigned i = 0; i < n; ++i) {
          uint32_t o = off + i - kIntcBase;
          if(trackUnknown){
            lastReadMask_|=uint32_t(intcBitKnown_[o])<<(8*i);v|=uint32_t(intc_[o])<<(8*i);continue;
          }
          if (!intcKnown_[o]) {
            if (!zeroUnknownReads) fail("mask read", a, n);
            countUnknown(a + i);
            continue;
          }
          v |= uint32_t(intc_[o]) << (8 * i);
        }
        return v;
      }
    }
    if(a==kWindow+0x501cu && n==2 && geStatusRead && !peripheralRead){
      // The coprocessor's own GE driver polls the queue-free count (bits 15:11) before every command. Without the shared GE model it read 0 forever.
      if(auto status=geStatusRead()){ioNote(a,false,*status);return *status;}
    }
    if(a>=kWindow && a<kWindow+kWindowSize && peripheralRead){
      if(auto value=peripheralRead(a-kWindow,n)){lastReadMask_=peripheralKnown?peripheralKnown(a-kWindow,n):lastReadMask_;lastReadOrigin_=0x1f200000u+a-kWindow;ioNote(a,false,*value);return *value;}
      const auto pc=cpu_.pc();
      if(trackUnknown && deferIdentityCache && identityObservation && identitySignature() && n==4 && cpu_.reg(3)==kWindow &&
          ((pc==0xc845c && a==kWindow+0x198) || ((pc==0xc8468 || pc==0xc8474) && a==kWindow+0x19c))){
        lastReadMask_=0;lastReadOrigin_=0x1f200000u+a-kWindow;++deferredIdentityReads;
        return identityObservation(a-kWindow,n); // INVALID, only the proved cache stores may receive it
      }
      fail("shared RIU read",a,n); // never fall through to the blanket-zero diagnostic
    }
    {
      uint32_t v = 0;
      bool all = n > 0;
      for (unsigned i = 0; i < n && all; ++i) {
        auto it = latch.find(a + i);
        if (it == latch.end()) all = false; else v |= uint32_t(it->second) << (8 * i);
      }
      if (all) { ioNote(a, false, v); return v; }
    }
    if (zeroUnknownReads) { countUnknown(a); ioNote(a, false, 0); return 0; }
    fail("read", a, n);
  }
  void busWrite(uint32_t a, unsigned n, uint32_t v) {
    a = unalias(a);
    const uint32_t full=n==4?0xffffffffu:(1u<<(n*8))-1;
    const uint32_t known=trackUnknown && inInstruction_ && observations_.access.kind==2?observations_.access.known&full:full;
    if (a < ramSize) {
      if (uint64_t(a) + n > ramSize) fail("write", a, n);
      std::memcpy(ram + a, &v, n);
      if (watchAddr && a < watchAddr + 4 && a + n > watchAddr) {
        uint32_t cur; std::memcpy(&cur, ram + watchAddr, 4); watchLast_ = cur;
        note("cp wrote " + hex8(a) + "/" + std::to_string(n) + " = " + hex8(v) + " at pc " + hex8(cpu_.pc()) + " cp instr " + std::to_string(cpu_.instructions()));
      }
      if (ramWritten) ramWritten(a, n);
      if(trackUnknown)for(unsigned i=0;i<n;++i){
        const auto mask=uint8_t(known>>(8*i));
        if(mask==255){ramMasks_.erase(a+i);ramOrigins_.erase(a+i);}
        else{ramMasks_[a+i]=mask;ramOrigins_[a+i]=observations_.access.origin;if(ramUnknown)ramUnknown(a+i,1,observations_.access.origin);}
      }
      return;
    }
    const auto off=a-kWindow;
    const bool interruptMask=a>=kWindow+kIntcBase && uint64_t(a)+n<=kWindow+kIntcEnd && !isStatus(off);
    if(known!=full && !interruptMask){
      if(peripheralWriteKnown && a>=kWindow && a<kWindow+kWindowSize && observations_.access.origin==0x1f200000u+off){
        peripheralWriteKnown(off,n,v,known);return;
      }
      throw std::runtime_error("INVALID coprocessor bits used in a foreign peripheral write");
    }
    if (a >= 0x90000000u && a < 0x90000008u) {   // 16550: LCR bit 7 (DLAB) redirects offset 0/1 to the divisor latch
      if ((a & 7) == 3) dlab_ = v & 0x80;
      else if ((a & 7) <= 1 && dlab_) uartDivisor_ = (a & 7) ? (uartDivisor_ & 0xffu) | (v & 0xffu) << 8 : (uartDivisor_ & 0xff00u) | (v & 0xffu);
      else if ((a & 7) == 0 && !dlab_) {
        uart.push_back(char(v));
        // HYPOTHESIS (--exploratory-copro-uart-pace): the UART is clocked like the core (one instruction per clock), so a 10-bit character
        // takes 16 x divisor x 10 instructions. Without it, prints finish instantly and the decoder's printing retry loops (e.g. the 16-try
        // shared-memory version check at 0x73b0) end before the MIPS has published what they wait for.
        if (uartPace) uartBusyUntil_ = clock() + 160ull * (uartDivisor_ ? uartDivisor_ : 1u);
      }
      return;
    }
    if (a >= kWindow && a < kWindow + kWindowSize) {
      uint32_t off = a - kWindow;
      if (jpdEnabled && jpd.owns(off, n)) { ioNote(a, true, v); jpd.write(off, n, v); return; }
      if (mediaWrite && mediaWrite(off, n, v)) { ioNote(a, true, v); return; }
      if (off >= kMailBase && off + n <= kMailEnd) {
        for (unsigned i = 0; i < n; ++i) if (mailWrite) mailWrite(0x1f200000u + off + i, uint8_t(v >> (8 * i)));
        if (off == 0x6720 && (v & 1) && onReply) onReply();
        if (off == 0x6720 && (v & 1)) logMail("CP reply @cp" + std::to_string(cpu_.instructions()) + " ctrl=" + hex8(v & 0xff).substr(6) + " " + mailDesc(0x6720));
        if (off == 0x6700) logMail("CP wrote ctrl0=" + hex8(v & 0xff).substr(6) + " @cp" + std::to_string(cpu_.instructions()));
        updateIrq();
        return;
      }
      if (off >= kIntcBase && off + n <= kIntcEnd) {
        ++intcWrites_;
        if (audioIrqPending && off<=0x32b5 && off+n>0x32b5 && (v>>(8*(0x32b5-off))&0x20)) { audioIrqPending=false; updateIrq(); }
        if (isStatus(off)) return;   // status write semantics unverified: ignored (the only modelled source is level-derived)
        for (unsigned i = 0; i < n; ++i) { const auto mask=uint8_t(known>>(8*i));intc_[off + i - kIntcBase] = uint8_t(v >> (8 * i)); intcKnown_[off + i - kIntcBase] = mask==255;intcBitKnown_[off+i-kIntcBase]=mask; }
        updateIrq();
        return;
      }
      if (off == 0x0A88 && n == 2) {   // HYPOTHESIS: AEON->host interrupt strobe (written 4 then 0 right after a mailbox reply); only counted
        ++hostNotifies;
        if (event) event("copro_host_notify", a, n, v, "HYPOTHESIS: unverified write observed right after the CP mailbox reply");
        return;
      }
      if(peripheralWrite){ioNote(a,true,v);peripheralWrite(off,n,v);return;}
    }
    if ((a >= kWindow && a < kWindow + kWindowSize) || (a >= 0xB0000000u && a < 0xB0001000u)) {
      for (unsigned i = 0; i < n; ++i) latch[a + i] = uint8_t(v >> (8 * i));
      ++latchedWrites;
      ioNote(a, true, v);
      if (captureAddr && a == captureAddr && captured.size() < 16384) captured.push_back(v);
      return;
    }
    fail("write", a, n);
  }
};
}  // namespace manta
