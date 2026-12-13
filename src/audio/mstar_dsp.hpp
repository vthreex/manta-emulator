#pragma once
// EXPLORATORY: interpreter for the MStar MSD309 audio DSP ("MAD") cores.
//
// What is established (docs/audio-dsp-core.md):
// - The original firmware uploads 24-bit program words to two DSPs through IDMA ports (1F225A00 = SE DSP,
//   1F225C00 = DEC DSP). Its code tables live in two DEFLATE streams of the stock flash.
// - The words decode as the Analog Devices ADSP-218x instruction set (interrupt vectors every 4 words, ENA SEC_REG
//   at handler entry, MSTAT/ASTAT/SSTAT save/restore routines, DM/PM/DAG forms, DO UNTIL loops).
// - MStar differences proven from the code itself: JUMP/CALL/DO targets are PC-relative (14-bit signed offset from
//   the instruction's own address; e.g. vector 1 -> context save at 0x56 / restore at 0x5D only line up that way).
//   With a 0x0780XX prefix the target is absolute (P << 14 | field): every such call lands right after an RTS.
//
// What is a HYPOTHESIS (every item is counted and reported, none is presented as verified hardware):
// - 24-bit data path (DM words and immediates are 24 bits wide; MR = 8+24+24 bits, SR = 24+24 bits).
// - 0x3xxxxx: I register <-> DM direct (16-bit address, bit 3 = store, bits 2:0 = I0..I7) instead of the ADSP's
//   "load non-data register immediate".
// - Prefix 0x0780XX: supplies bits above the next instruction's immediate/offset field (upper byte of a 16-bit
//   data immediate, or bits 14+ of a 14-bit address/offset/immediate).
// - DM direct-address forms (0x8xxxxx read, 0x9xxxxx write) carry a 16-bit address (bits 19:4), not the ADSP's
//   2-bit register group + 14-bit address: polling loops and register save/restore pairs only line up that way
//   (e.g. AR = DM(0x607A); AF = AR AND 0x20; IF NE JUMP back).
// - Prefix 0x07CG00: register group G (bits 11:10) for the next DM direct access (ISR saves/restores of I/M/L
//   registers to DM 0x2DA1..0x2DAB use G = 1/2). 0x07C000 in front of DAG forms is accepted as a no-op.
// - Stack-control words 0x0400xx with bits 5..8 set: the standard bits 0..4 are executed, bits 5..8 are unknown and
//   only counted.
// - PM data reads return the whole 24-bit word.
// - Unprefixed 16-bit data immediates are zero-extended; a 16-bit peripheral register sits MSB-aligned in the 24-bit
//   word (bits 23:8). Supported by the mailbox: the SE DSP compares DM 0x700C with 0x00F300 after the MIPS writes F3 to
//   its low byte, the DEC DSP masks 0xFF0000 and compares 0xF30000 after the MIPS writes F3 to its high byte, the E3
//   load ack is written as 0x00E300 and the heartbeat at 0x701A steps by 0x100.
// Anything outside the implemented forms stops the core with a reason (nothing is silently skipped).
#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace manta {

class MstarDsp {
public:
  static constexpr unsigned kBits = 24;
  static constexpr uint32_t kMask = (1u << kBits) - 1;
  static constexpr uint32_t kSign = 1u << (kBits - 1);
  static constexpr unsigned kPmWords = 0x10000, kDmWords = 0x10000;

  std::vector<uint32_t> pm = std::vector<uint32_t>(kPmWords, 0);
  std::vector<uint32_t> dm = std::vector<uint32_t>(kDmWords, 0);

  // Host hooks. dmRead/dmWrite return false when the address is plain memory.
  std::function<uint32_t(unsigned)> ioRead;
  std::function<void(unsigned, uint32_t)> ioWrite;
  std::function<bool(unsigned, uint32_t&)> dmReadHook;
  std::function<bool(unsigned, uint32_t)> dmWriteHook;

  struct Counters {
    uint64_t instructions = 0, prefixImm = 0, prefixPage = 0, stackExtBits = 0, ioReads = 0, ioWrites = 0, irqs = 0, idles = 0;
  } counters;

  // Stop state: set when an instruction outside the implemented/hypothesised forms is fetched.
  bool stopped = false;
  std::string stopReason;
  uint32_t stopPc = 0, stopOp = 0;

  void reset();
  // Runs up to n instructions (returns executed count). IDLE ends the slice early.
  uint64_t run(uint64_t n);
  void raiseIrq(unsigned index);   // 0..9 in ADSP-2181 priority order (IRQ2 .. timer); latched
  bool idle() const { return idle_; }
  uint32_t pc() const { return pc_; }
  std::string describe() const;

  // Register state (public for diagnostics/tests).
  struct Core {
    uint32_t ax0 = 0, ax1 = 0, ay0 = 0, ay1 = 0, ar = 0, af = 0;
    uint32_t mx0 = 0, mx1 = 0, my0 = 0, my1 = 0, mf = 0;
    uint32_t mr0 = 0, mr1 = 0, mr2 = 0;   // mr2: 8 bits
    uint32_t si = 0, sr0 = 0, sr1 = 0;
    int32_t se = 0, sb = 0;
  } core, alt;
  std::array<uint32_t, 8> i{}, m{}, l{};
  uint32_t astat = 0, mstat = 0, sstat = 0x55, imask = 0, icntl = 0, ifc = 0, cntr = 0, px = 0;

private:
  uint32_t pc_ = 0, loopEnd_ = 0xffffffff, loopCond_ = 0;
  bool idle_ = false;
  std::array<uint32_t, 16> pcStack_{};
  unsigned pcSp_ = 0;
  std::array<uint32_t, 4> cntrStack_{}, loopStack_{}, loopCond2_{};
  unsigned cntrSp_ = 0, loopSp_ = 0;
  std::array<std::array<uint32_t, 3>, 4> statStack_{};
  unsigned statSp_ = 0;
  std::array<bool, 10> irqLatch_{};
  // prefix state for the NEXT instruction
  bool hasImmPrefix_ = false, hasPagePrefix_ = false;
  uint32_t immPrefix_ = 0, pagePrefix_ = 0;

  void stop(uint32_t op, const char* why);
  void execute(uint32_t op, uint32_t at);
  bool condition(unsigned c);
  void checkIrqs();

  // stacks
  void pcPush(uint32_t v);
  uint32_t pcPop();
  void cntrPush();
  void cntrPop();
  void loopPush(uint32_t end, uint32_t cond);
  void loopPop();
  void statPush();
  void statPop();

  // registers
  uint32_t readReg(unsigned grp, unsigned r);
  void writeReg(unsigned grp, unsigned r, uint32_t v);
  void setMstat(uint32_t v);

  // memory
  uint32_t dmAddr(uint32_t a);
  uint32_t dmRead(uint32_t a);
  void dmWrite(uint32_t a, uint32_t v);
  uint32_t dagAddr(unsigned ireg);
  void dagModify(unsigned ireg, unsigned mreg);
  uint32_t dag1Read(uint32_t op);
  void dag1Write(uint32_t op, uint32_t v);
  uint32_t dag2Read(uint32_t op);
  void dag2Write(uint32_t op, uint32_t v);
  uint32_t pmDataRead(uint32_t op);
  void pmDataWrite(uint32_t op, uint32_t v);

  // compute units
  uint32_t aluX(unsigned x);
  uint32_t aluY(unsigned y);
  uint32_t macX(unsigned x);
  uint32_t macY(unsigned y);
  uint32_t shiftX(unsigned x);
  uint32_t alu(uint32_t op, uint32_t x, uint32_t y, bool constY);
  void aluOp(uint32_t op, int dest, bool constY = false);   // dest 0 AR, 1 AF, 2 none
  void macOp(uint32_t op, int dest, bool squareX = false);  // dest 0 MR, 1 MF
  void shiftOp(uint32_t op, int sc);
  int64_t mrValue() const;
  void setMr(int64_t v);
  uint32_t takeImmPrefix(uint32_t field, unsigned fieldBits);
};

}  // namespace manta
