#include "rt.hpp"
#include <cstdio>
#include <cstdlib>

#ifdef RT_TRACE_STORES
uint32_t g_store_addr[65536];
unsigned g_store_len[65536];
unsigned g_store_n = 0;
bool g_bus_touched = false;
#endif
uint32_t bus_read(CPU* c, uint32_t a, unsigned n, uint32_t pc) {
#ifdef RT_TRACE_STORES
  g_bus_touched = true;
#endif
  if ((a & 0x1fffffffu) == 0x1f203ffcu && n == 2 && c->fast_read3ffc) {
    uint32_t out = 0;
    if (c->fast_read3ffc(c->fast_ctx, *c, pc, out)) return out;
  }
  return c->bus->read(*c, a, n, pc);
}
void bus_write(CPU* c, uint32_t a, unsigned n, uint32_t v, uint32_t pc) {
#ifdef RT_TRACE_STORES
  g_bus_touched = true;
#endif
  ++c->bus_write_seq;
  c->bus->write(*c, a, n, v, pc);
}

static inline uint32_t count_now(const CPU* c) { return uint32_t(c->icount * c->count_per_insn) + c->count_off; }

// CP0 register numbers used here
enum { C0_COUNT = 9, C0_COMPARE = 11, C0_STATUS = 12, C0_CAUSE = 13, C0_EPC = 14, C0_PRID = 15, C0_CONFIG = 16 };
static const uint32_t ST_IE = 1u, ST_EXL = 2u, ST_ERL = 4u, ST_BEV = 1u << 22;

uint32_t CP0R(CPU* c, unsigned reg, unsigned sel) {
  if (reg == C0_COUNT) return count_now(c);
  if (reg == C0_CAUSE) {
    uint32_t v = c->cp0[C0_CAUSE][0] & ~(0xffu << 8);
    v |= (c->ip7 ? 1u << 15 : 0u) | ((c->ext_irq & 31u) << 10) | (c->cp0[C0_CAUSE][0] & (3u << 8));
    return v;
  }
  if (reg == C0_PRID && sel == 0) return c->cp0[C0_PRID][0] ? c->cp0[C0_PRID][0] : 0x00019300u;   // MIPS 24Kc-like PRId (ASSUMPTION; the firmware only needs a plausible value)
  return c->cp0[reg][sel & 7];
}
static thread_local bool g_cp0_dirty = true;

void CP0W(CPU* c, unsigned reg, unsigned sel, uint32_t v) {
  ++c->bus_write_seq;
  g_cp0_dirty = true;
  if (reg == C0_COUNT) { c->count_off = v - uint32_t(c->icount * c->count_per_insn); c->prev_count = v; return; }
  if (reg == C0_COMPARE) { c->cp0[C0_COMPARE][0] = v; c->ip7 = false; return; }
  // Writable Cause bits (MIPS32r2): IP1:0 (software interrupts), IV (23) and DC (27) take the written value; the old code OR-ed IV/DC in and never
  // cleared them, so the boot ROM's IV=1 (BFC00014) survived the runtime's clears and sent the first timer interrupt to EBase+0x200.
  if (reg == C0_CAUSE) { const uint32_t w = (3u << 8) | (1u << 23) | (1u << 27); c->cp0[C0_CAUSE][0] = (c->cp0[C0_CAUSE][0] & ~w) | (v & w); return; }
  c->cp0[reg][sel & 7] = v;
}
void CP0EI(CPU* c) { c->cp0[C0_STATUS][0] |= ST_IE; g_cp0_dirty = true; }
void CP0DI(CPU* c) { c->cp0[C0_STATUS][0] &= ~ST_IE; g_cp0_dirty = true; }
uint32_t ERET(CPU* c) {
  uint32_t& st = c->cp0[C0_STATUS][0];
  uint32_t target;
  if (st & ST_ERL) { target = c->cp0[30][0]; st &= ~ST_ERL; } else { target = c->cp0[C0_EPC][0]; st &= ~ST_EXL; }
  g_cp0_dirty = true;
  return target;
}
static uint32_t vector_base(CPU* c) {
  if (c->cp0[C0_STATUS][0] & ST_BEV) return 0xbfc00200u;
  uint32_t eb = c->cp0[C0_PRID][1];
  return eb ? (eb & 0xfffff000u) : 0x80000000u;
}
static uint32_t take_exception(CPU* c, uint32_t epc, unsigned code, uint32_t offset) {
  ++c->exceptions;
  uint32_t& st = c->cp0[C0_STATUS][0];
  if (!(st & ST_EXL)) c->cp0[C0_EPC][0] = epc;
  c->cp0[C0_CAUSE][0] = (c->cp0[C0_CAUSE][0] & ~(31u << 2)) | (code << 2);
  st |= ST_EXL;
  return vector_base(c) + offset;
}
uint32_t RAISE_SYSCALL(CPU* c, uint32_t pc) { return take_exception(c, pc, 8, 0x180); }
uint32_t RAISE_BREAK(CPU* c, uint32_t pc) { return take_exception(c, pc, 9, 0x180); }
uint32_t RAISE_TRAP(CPU* c, uint32_t pc) { return take_exception(c, pc, 13, 0x180); }
void TRAP_IMPL(CPU* c, uint32_t pc, uint32_t word) {
  std::fprintf(stderr, "NATIVE STOP: unsupported/undecoded instruction %08x at %08x (icount %llu)\n", word, pc, (unsigned long long)c->icount);
  c->fatal = true;
  throw 1;
}
uint32_t BADPC(CPU* c, uint32_t pc) {
  std::fprintf(stderr, "NATIVE STOP: dispatch into an address with no recompiled code: %08x (icount %llu)\n", pc, (unsigned long long)c->icount);
  c->fatal = true;
  throw 2;
}

// Delivers a pending timer/external interrupt between runs; returns true if one was taken (pc updated).
static uint32_t check_interrupts(CPU* c, uint32_t pc) {
  uint32_t cnt = count_now(c);
  const uint32_t cmp = c->cp0[C0_COMPARE][0];
  uint32_t d1 = cmp - c->prev_count, d2 = cnt - c->prev_count;
  if (!c->ip7 && d1 != 0 && d1 <= d2) c->ip7 = true;
  c->prev_count = cnt;
  uint32_t st = c->cp0[C0_STATUS][0];
  if (!(st & ST_IE) || (st & (ST_EXL | ST_ERL))) return pc;
  uint32_t ip = (c->ip7 ? 0x80u : 0u) | ((c->ext_irq & 31u) << 2) | ((c->cp0[C0_CAUSE][0] >> 8) & 3u);
  if (!((ip << 8) & st & 0xff00u)) return pc;
  if (c->ip7 && ((0x80u << 8) & st)) ++c->timer_irqs; else ++c->ext_irqs;
  return take_exception(c, pc, 0, (c->cp0[C0_CAUSE][0] & (1u << 23)) ? 0x200 : 0x180);
}

// Idle fast-forward for `wait`: advance guest time to the next timer match.
static void idle(CPU* c) {
  const uint32_t cnt = count_now(c), cmp = c->cp0[C0_COMPARE][0];
  uint32_t d = cmp - cnt;
  if (!c->ip7 && d && d < 0x80000000u) c->icount += d / c->count_per_insn + 1;
}

namespace {
struct CodeRegion { uint32_t base, words; const uint32_t* index; const RunFn* runs; const char* name; };
CodeRegion g_regions[8];
int g_region_n = 0;
}
int native_register_region(uint32_t base, uint32_t words, const uint32_t* index, const RunFn* runs, const char* name) {
  if (g_region_n < 8) g_regions[g_region_n++] = {base, words, index, runs, name};
  return g_region_n;
}
RunFn native_region_fn(uint32_t pc) {
  if (pc & 3) return nullptr;
  for (int k = 0; k < g_region_n; ++k) {
    const CodeRegion& r = g_regions[k];
    uint32_t i = (pc - r.base) >> 2;
    if (pc >= r.base && i < r.words && r.index[i]) return r.runs[r.index[i]];
  }
  return nullptr;
}
// The run function for pc: the main runtime image first (hot path), then the registered boot regions.
static inline RunFn run_fn(uint32_t pc) {
  uint32_t idx = (pc - GEN_BASE) >> 2;
  if (pc >= GEN_BASE && !(pc & 3) && idx < GEN_WORDS && GEN_INDEX[idx]) return GEN_RUNS[GEN_INDEX[idx]];
  return g_region_n ? native_region_fn(pc) : nullptr;
}
static bool entry_hooked(CPU& c, RunHooks* hooks, uint32_t pc) {
  for (unsigned k = 0; k < hooks->entry_n; ++k)
    if (hooks->entry[k].pc == pc && hooks->entry[k].fn(c, hooks->entry[k].ctx)) return true;
  return false;
}
uint32_t call_guest(CPU& c, uint32_t pc, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint64_t budget) {
  constexpr uint32_t kSentinel = 0xbfffff00u;
  RunHooks* hooks = static_cast<RunHooks*>(c.hooks);
  uint32_t saved[32], hi = c.hi, lo = c.lo;
  for (int i = 0; i < 32; ++i) saved[i] = c.r[i];
  c.r[4] = a0; c.r[5] = a1; c.r[6] = a2; c.r[7] = a3;
  c.r[29] = (c.r[29] - 0x400u) & ~7u;
  c.r[31] = kSentinel;
  const uint64_t end = c.icount + budget;
  try {
    while (pc != kSentinel && c.icount < end && !c.halt) {
      if (hooks && hooks->entry_n && entry_hooked(c, hooks, pc)) { pc = c.r[31]; continue; }
      RunFn fn = run_fn(pc);
      if (!fn) BADPC(&c, pc);
      c.run_stop = end;
      pc = fn(&c, pc);
    }
  } catch (int) {
  }
  if (pc != kSentinel) std::fprintf(stderr, "call_guest: did not return (pc %08x)%c", pc, 10);
  uint32_t v0 = c.r[2];
  for (int i = 0; i < 32; ++i) c.r[i] = saved[i];
  c.hi = hi; c.lo = lo;
  return v0;
}
uint64_t run_guest(CPU& c, uint32_t pc, uint64_t limit, RunHooks* hooks) {
  c.hooks = hooks;
  uint64_t next_after = 0;
  uint64_t next_irq_icount = 0;
  uint64_t next_stop = 0;
  bool irq_could_fire_ext = false;
  g_cp0_dirty = true;
  const bool has_after = hooks && hooks->after_run;
  const uint64_t after_mask = hooks ? hooks->after_mask : 0;
  const bool any_pc_hook = hooks && (hooks->trace_pc[0] || hooks->key_pc || hooks->redirect_pc || hooks->entry_n || hooks->skip_pc);
  uint64_t entry_bloom = 0;
  if (hooks && hooks->entry_n) {
    for (unsigned k = 0; k < hooks->entry_n; ++k) entry_bloom |= 1ull << ((hooks->entry[k].pc >> 2) & 63u);
  }
  uint32_t cur_pc = pc;
  try {
    for (;;) {
      if (__builtin_expect(c.icount >= limit || c.halt, 0)) { c.last_pc = cur_pc; break; }
      if (__builtin_expect(cur_pc == kInjectReturn, 0)) {   // the injected function returned: restore the interrupted context
        const uint32_t* f = reinterpret_cast<const uint32_t*>(c.ram + (c.r[29] & 0x1fffffffu));
        for (int i = 0; i < 32; ++i) c.r[i] = f[i];
        c.hi = f[32]; c.lo = f[33]; cur_pc = f[34];
        c.injecting = false;
        continue;
      }
      RunFn fn = run_fn(cur_pc);
      if (__builtin_expect(!fn, 0)) { c.last_pc = cur_pc; BADPC(&c, cur_pc); }
      if (__builtin_expect(any_pc_hook, 0)) {
        if (hooks->trace_pc[0]) {
          for (int k = 0; k < 4; ++k) if (cur_pc == hooks->trace_pc[k] && (!hooks->trace_reg[k] || c.r[hooks->trace_reg[k]] == hooks->trace_val[k]))
            std::fprintf(stderr, "TRACE pc=%08x dispatch=%llu v0=%x a0=%x a1=%x a2=%x a3=%x s0=%x s1=%x ra=%x sp=%x prev=%x,%x,%x,%x,%x,%x\n", cur_pc, (unsigned long long)(hooks->trace_base + c.icount), c.r[2], c.r[4], c.r[5], c.r[6], c.r[7], c.r[16], c.r[17], c.r[31], c.r[29], c.ring[(c.ring_i - 2) & 63], c.ring[(c.ring_i - 3) & 63], c.ring[(c.ring_i - 4) & 63], c.ring[(c.ring_i - 5) & 63], c.ring[(c.ring_i - 6) & 63], c.ring[(c.ring_i - 7) & 63]);
          c.ring[c.ring_i++ & 63] = cur_pc;
        }
        if (hooks->key_pc && cur_pc == hooks->key_pc) { hooks->last_key = c.r[5]; hooks->last_key_icount = c.icount; }   // application key code of the key being handled
        if (hooks->redirect_pc && cur_pc == hooks->redirect_pc && c.r[31] == hooks->redirect_ra && c.r[4] == hooks->redirect_a0 && c.r[5] == hooks->redirect_a1) {
          bool pass = false;
          if (c.icount - hooks->last_key_icount < 20000000u)   // the key was handled within ~0.4 s of firmware time
            for (int k = 0; k < hooks->redirect_unless_n; ++k) pass |= hooks->last_key == hooks->redirect_unless_keys[k];
          if (pass) { ++hooks->redirect_passed; hooks->last_key = 0; }
          else { c.r[2] = 1; cur_pc = hooks->redirect_to; ++hooks->redirect_count; continue; }
        }
        if (hooks->entry_n && ((entry_bloom >> ((cur_pc >> 2) & 63u)) & 1ull) && entry_hooked(c, hooks, cur_pc)) { cur_pc = c.r[31]; continue; }
        if (cur_pc == hooks->skip_pc) { c.r[2] = 0; cur_pc = c.r[31]; ++hooks->skip_count; continue; }   // exploratory skipped function: return to the caller
      }
      c.run_stop = next_stop > c.icount ? next_stop : c.icount + 1;
      cur_pc = fn(&c, cur_pc);
      if (__builtin_expect(c.icount >= next_stop || c.injecting || c.inject.pending || c.wait || g_cp0_dirty || (irq_could_fire_ext && c.ext_irq), 0)) {
        if (has_after && (c.icount >= next_after || c.injecting || !after_mask)) {
          hooks->after_run(c, cur_pc, hooks->ctx);
          next_after = (c.icount | after_mask) + 1;
        }
        if (c.inject.pending && !c.injecting && cur_pc != kInjectReturn) {   // save the interrupted context on the guest stack and call the requested function
          c.inject.pending = false;
          uint32_t sp = (c.r[29] - 0x140u) & ~7u;
          uint32_t* f = reinterpret_cast<uint32_t*>(c.ram + (sp & 0x1fffffffu));
          for (int i = 0; i < 32; ++i) f[i] = c.r[i];
          f[32] = c.hi; f[33] = c.lo; f[34] = cur_pc;
          c.r[29] = sp; c.r[31] = kInjectReturn; c.r[4] = c.inject.a0; c.r[5] = c.inject.a1;
          cur_pc = c.inject.target;
          c.injecting = true;
        }
        if (c.wait) { c.wait = 0; idle(&c); }
        if (c.icount >= next_irq_icount || (irq_could_fire_ext && c.ext_irq) || g_cp0_dirty) {
          g_cp0_dirty = false;
          cur_pc = check_interrupts(&c, cur_pc);
          const uint32_t cnt = count_now(&c);
          const uint32_t cmp = c.cp0[C0_COMPARE][0];
          const uint32_t rem = cmp - cnt;
          const uint64_t ticks = rem ? uint64_t(rem) : 0x100000000ull;
          const uint64_t insns = c.count_per_insn ? ticks / c.count_per_insn : 1;
          next_irq_icount = c.icount + (insns > 1 ? insns : 1);
          const uint32_t st = c.cp0[C0_STATUS][0];
          irq_could_fire_ext = (st & ST_IE) && !(st & (ST_EXL | ST_ERL)) && (st & 0x7c00u);
        }
        next_stop = next_irq_icount < limit ? next_irq_icount : limit;
        if (has_after && after_mask && next_after < next_stop) next_stop = next_after;
        if (has_after && !after_mask) next_stop = 0;
      }
    }
  } catch (int) {
    return c.icount;
  }
  return c.icount;
}
