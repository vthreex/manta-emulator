#pragma once
#include <cmath>
#include "snapshot/archive.hpp"
#include "audio/mstar_dsp.hpp"
#include "peripherals/pm_ir_fifo.hpp"
#include "peripherals/vif_zero_input.hpp"
#include "peripherals/avd_mcu_bus.hpp"
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <map>
#include <string>
#include <stdexcept>
#include <vector>
#include "peripherals/gpio_i2c.hpp"
#include "peripherals/dvbt_rf.hpp"
#include "peripherals/dvbt_registers.hpp"
#include "peripherals/tsp_transport.hpp"
#include "peripherals/dvbt_poll_timer.hpp"
#include "peripherals/rtc.hpp"
#include "peripherals/utmi.hpp"
#include "peripherals/ev_text.hpp"
#include "peripherals/usb_host.hpp"
#include "peripherals/spi_isp.hpp"
#include "peripherals/semaphore.hpp"
#include "video/ge_yuv_stretch.hpp"
#include "video/gamma.hpp"
#include "video/scaler_timing.hpp"
#include "video/ge_queue.hpp"
#include "video/ge_rect_fill.hpp"
#include "video/ge_bitblt.hpp"
#include "video/gop_palette.hpp"
#include "video/gop_update.hpp"
#include "peripherals/tsp.hpp"
#include "peripherals/tsp_filein.hpp"
#include "cpu/openrisc.hpp"
#include "peripherals/pm_boot.hpp"
#include "peripherals/pm51.hpp"
#include "peripherals/pm_power_good.hpp"
#include "peripherals/sar.hpp"
#include "peripherals/ir_dma.hpp"
#include "inputs/scart.hpp"
#include "video/pq_sram.hpp"
#include "peripherals/vd_mcu_program.hpp"
#include "peripherals/avd_mcu_program.hpp"
#include "cpu/vd_mcu.hpp"
#include "audio/idma.hpp"
#include <set>
#include <bitset>
namespace manta {
struct RiuByte {
  uint8_t value = 0xa5, known = 0;
};
// Drop-in replacement for std::map<uint32_t,RiuByte> with O(1) access to the RIU window (0x1f000000..0x1f3fffff, paged on demand); every other
// key (banked synthetic keys, RAM addresses) lives in a std::map. Presence is tracked exactly like map membership, and iteration is ascending,
// so snapshots serialize byte-identically to the former std::map.
class RiuByteMap {
  // Dense paged storage for the two hot key ranges (the RIU byte aperture and the TSP indirect-register payload keys 0x83000000+, which
  // the TS processor's PID filter table lives in); every other key stays in an ordered map. Purely a lookup structure: the set of keys,
  // their values and the ascending iteration order (snapshot byte stream) are the same as with a plain std::map.
  static constexpr uint32_t kPageBits = 12, kPageSize = 1u << kPageBits;
  struct Page { std::array<RiuByte, kPageSize> b; std::array<uint8_t, kPageSize> present; Page() : b{}, present{} {} };
  struct Window { uint32_t base, size; std::vector<std::unique_ptr<Page>> pages; };
  static constexpr uint32_t kBase = 0x1f000000u, kSize = 0x400000u, kTspBase = 0x83000000u, kTspSize = 0x8000u;
  Window w_[2] = {{kBase, kSize, {}}, {kTspBase, kTspSize, {}}};
  std::map<uint32_t, RiuByte> other_;
  size_t flatCount_ = 0;
  static RiuByte& dummy() { static RiuByte d; return d; }
  inline const Window* win(uint32_t k) const { return k - kBase < kSize ? &w_[0] : k - kTspBase < kTspSize ? &w_[1] : nullptr; }
  inline Window* win(uint32_t k) { return const_cast<Window*>(static_cast<const RiuByteMap*>(this)->win(k)); }
  static Page* page(const Window& w, uint32_t k) { return w.pages[(k - w.base) >> kPageBits].get(); }
  void initPages() { for (auto& w : w_) w.pages.resize((w.size + kPageSize - 1) >> kPageBits); }
public:
  RiuByteMap() { initPages(); }
  RiuByteMap(const RiuByteMap& o) : other_(o.other_), flatCount_(o.flatCount_) {
    initPages();
    for (int n = 0; n < 2; ++n)
      for (size_t i = 0; i < w_[n].pages.size(); ++i) if (o.w_[n].pages[i]) w_[n].pages[i] = std::make_unique<Page>(*o.w_[n].pages[i]);
  }
  RiuByteMap& operator=(const RiuByteMap& o) { if (this != &o) { RiuByteMap t(o); *this = std::move(t); } return *this; }
  RiuByteMap(RiuByteMap&&) = default;
  RiuByteMap& operator=(RiuByteMap&&) = default;
  struct It {
    uint32_t first;
    RiuByte& second;
    RiuByte* valid;
    bool operator==(const It& o) const { return valid == o.valid; }
    bool operator!=(const It& o) const { return valid != o.valid; }
    It* operator->() { return this; }
    const It* operator->() const { return this; }
  };
  It end() const { return It{0, dummy(), nullptr}; }
  inline const RiuByte* findPtr(uint32_t k) const {
    if (const Window* w = win(k)) {
      Page* p = page(*w, k);
      uint32_t i = (k - w->base) & (kPageSize - 1);
      return (p && p->present[i]) ? &p->b[i] : nullptr;
    }
    auto it = other_.find(k);
    return it == other_.end() ? nullptr : &it->second;
  }
  It find(uint32_t k) const {
    if (const Window* w = win(k)) {
      Page* p = page(*w, k);
      uint32_t i = (k - w->base) & (kPageSize - 1);
      if (!p || !p->present[i]) return end();
      return It{k, p->b[i], &p->b[i]};
    }
    auto it = const_cast<std::map<uint32_t, RiuByte>&>(other_).find(k);
    if (it == other_.end()) return end();
    return It{k, it->second, &it->second};
  }
  bool contains(uint32_t k) const { return find(k) != end(); }
  RiuByte& at(uint32_t k) const {
    auto it = find(k);
    if (it == end()) throw std::out_of_range("RiuByteMap::at");
    return it.second;
  }
  RiuByte& operator[](uint32_t k) {
    if (Window* w = win(k)) {
      auto& p = w->pages[(k - w->base) >> kPageBits];
      if (!p) p = std::make_unique<Page>();
      uint32_t i = (k - w->base) & (kPageSize - 1);
      if (!p->present[i]) { p->present[i] = 1; p->b[i] = RiuByte{}; ++flatCount_; }
      return p->b[i];
    }
    return other_[k];
  }
  size_t size() const { return flatCount_ + other_.size(); }
  void clear() { for (auto& w : w_) for (auto& p : w.pages) p.reset(); other_.clear(); flatCount_ = 0; }
  // Visit every entry in ascending key order (windows are disjoint and w_[0] lies below w_[1]).
  template <class F> void forEach(F f) const {
    auto& o = const_cast<std::map<uint32_t, RiuByte>&>(other_);
    auto it = o.begin();
    for (const auto& w : w_) {
      for (auto mid = o.lower_bound(w.base); it != mid; ++it) f(it->first, it->second);
      for (size_t pi = 0; pi < w.pages.size(); ++pi) {
        if (!w.pages[pi]) continue;
        for (uint32_t i = 0; i < kPageSize; ++i) if (w.pages[pi]->present[i]) f(w.base + uint32_t(pi << kPageBits) + i, w.pages[pi]->b[i]);
      }
      it = o.lower_bound(w.base + w.size);
    }
    for (; it != o.end(); ++it) f(it->first, it->second);
  }
};
// Machine-side observer state an OpenRISC event can touch (log-filter counters and their memory).
// epoch counts real changes of that memory; an auxiliary-CPU iteration is skippable only if it changes none.
struct OrObs {uint64_t qmem=0,idle=0,stored=0,epoch=0;bool operator==(const OrObs&)const=default;};
class Riu {
  friend void ioClass(snap::Ar&, Riu&);
  GopUpdate gopUpdate_;
  std::map<uint32_t,RiuByte> gopActive_;
  std::optional<uint64_t> gopSyncEdge(uint64_t tick)const;
  void publishGopAck();
  void latchGopRegisters(uint64_t tick,const char* cause);
  void advanceGopUpdate(uint64_t tick);
  int exploratoryFetchRevisionByte_=-1;
  VdMcuProgram vdMcuProgram_;
  AvdMcuProgram avdMcuProgram_;
  VdMcuCpu vdMcuCpu_;
  VdMcuCpu avdMcuCpu_;
  AvdMcuBus avdMcuBus_;
  uint64_t avdTick_=0;
  void advanceAvd(uint64_t tick);
  AudioIdma audioIdma_[2];
  std::unique_ptr<MstarDsp> seDsp_;
  uint64_t seDspTick_=0;
  bool seDspBootPending_=false,seDspRestartChecked_=false;
  std::map<unsigned,uint32_t> seDspIo_;
  void advanceAudioDsp(uint64_t tick);
  void bootAudioDsp(uint64_t tick,bool restart);
  bool avdMcuSuspended_=false;
  std::string avdMcuBoundaryReason_;
  RiuByte vdFiqMask_;
  std::array<RiuByte,2> vdVersionBytes_{};
  std::array<RiuByte,1024> vdPrivateRam_{};
  uint64_t vdTick_=0,vdMailboxReads_=0,vdMailboxWrites_=0;
  bool vdInStep_=false;
  std::set<uint16_t> vdVisited_;
  std::map<uint16_t,VdByte> vdLastMailboxReads_;
  void advanceVd(uint64_t tick);
  void dvbtTimerControl(VdByte value,uint64_t tick);
  std::optional<VdByte> vdRead(uint16_t address);
  bool vdWrite(uint16_t address,VdByte value);
  void bindVdCallbacks();
  bool vdMcuSuspended_=false;
  std::string vdMcuBoundaryReason_;
  RiuByteMap bytes_;
  uint64_t bdmaComplete_ = 0;
  bool bdmaPending_ = false;
  std::vector<uint8_t> bdmaCopyBytes_;
  uint32_t bdmaCopyDestination_=0;
  std::map<uint32_t, uint32_t> pendingRmw_;
  std::map<uint32_t, uint32_t> consumedRead_;
  bool hasFastConsumed_ = false;
  uint32_t fastConsumedAddr_ = 0;
  uint32_t fastConsumedMask_ = 0;
  std::map<uint32_t,uint32_t> preservedUnknownWrite_;
  std::optional<uint32_t> opaqueRead_;
  bool uartEnabled_ = false;
  GpioI2c gpio_;
  Rtc rtc_[2];
  UtmiCalibration utmi_[2];
  SpiIsp spi_;
  HardwareSemaphore semaphore_;
  GammaRam gamma_;
  ScalerTiming scaler_;
  GeQueue ge_;
  GopPalette palette_;
  TspQueue tsp_;
  std::optional<uint32_t> tspReadTarget_;
  uint64_t stcBase_=0,stcSetAt_=0;
  uint64_t tspIndirectReads_=0,tspIndirectWrites_=0;
  TspDownload tspDownload_;
  uint32_t tspDownloadSource_=0;
  OpenRisc tspCpu_;
  bool exploratoryTspCpu_=false;
  PmBootReason pmBoot_;
  bool pmPowerReasonWritten_=false;
  Pm51 pm51_;
  PmPowerGood pmPowerGood_;
  std::span<const uint8_t> pmCode_;
  bool pmCallbacksInstalled_=false;
  bool exploratoryPm51_=false;
  bool pmXdataStorage=false;   // EXPLORATORY: PM51 MOVX writes to the PM register bank (XDATA 0x0E00..0x0FFF) behave as plain register storage shared with MIPS
  void advancePm(uint64_t tick);
  VdByte pmRead(uint16_t address);
  bool pmWrite(uint16_t address,VdByte value);
  SarAdc sar_;bool exploratorySarFullscale_=false;
  bool exploratoryScartIdGrounded_=false;
  uint64_t scartIdSamples_=0;
  ScartGroundedInput scart_;
  bool analogDisconnected_=false;
  bool exploratoryAvdNoHsync_=false;
  uint64_t avdHsyncReads_=0;
  bool exploratoryUsbNoDevice_=false;
  int diagnosticUsbUnpoweredDplus_=-1;
  int diagnosticVifCrLock_=-1;
  std::string guardedStretchDetail_;
  int exploratoryAvdHtotal_=-1;
  int exploratoryAvdNoise_=-1;
  // EXPLORATORY ATV signal (PAL): see docs/atv-signal-model.md. Dynamic AFEC inputs of the AVD MCU derived from the PAL timing model.
  bool exploratoryAtvSignal_=false;
  uint8_t atvEventByte_=0;
  uint64_t atvFieldIndex_=0;
  uint32_t atvFieldSteps_=20000,atvHTotal_=0x46f,atvFieldLines_[2]={312,313};
  struct HypothesisBits { uint32_t address; uint8_t mask, value; uint64_t reads; int scBank; bool rmw = false; bool init = false; bool ack = false; bool pending = false; };   // ack: peer-acknowledged mailbox byte (the next read after a guest write returns VALUE)   // rmw: guest-writable register, only MASK is hardware-owned; carried-back stores allowed
  std::vector<HypothesisBits> hypothesisBits_;   // EXPLORATORY: bit-scoped constants for hardware-owned status bytes
  int exploratoryAfecIndirect_=-1;   // -1 off, else initial 16-bit content of the indirectly addressed register 6A3C
  uint16_t afecIndirectValue_=0;
  uint64_t afecIndirectReads_=0,afecIndirectWrites_=0;
  uint64_t avdNoiseReads_=0;
  uint64_t avdHtotalReads_=0;
  uint64_t vifCrLockReads_=0;
  bool exploratoryAvdNoSyncEvents_=false;
  int diagnosticAvd11dbBit7_=-1;
  int exploratoryVifRevision_=-1;
  uint64_t vifRevisionReads_=0;
  VifZeroInput vifZeroInput_;
  uint64_t vifZeroInputReads_=0;
  void updateVifZeroInput(uint64_t tick);
  PqSram pqSram_;
  IrDma irDma_;bool exploratoryIrDmaReset_=false;
  bool exploratoryIrCapturePresent_=false;
  uint64_t irCaptureStatusReads_=0;
  PmIrFifo pmIrFifo_;
  bool candidatePmIrFifo_=false;
  uint64_t pmIrStatusReads_=0;
  bool exploratoryGopResetWindows_=false;
  std::array<bool,2> gopResetHeld_{};
  uint64_t gopResetPulses_=0;
  bool orFirstVisits_=false;
  uint64_t orBudget_=10000000,orOriginalWords_=0,orModifiedWords_=0;
  uint64_t orDivider_=1;
  std::set<uint32_t> orVisited_;
  std::bitset<4096> orVisitedQmem_;
  uint64_t tspCpuTick_=0,tspCpuReads_=0,tspCpuWrites_=0;
  struct TspMapping {uint32_t base=0,mask=0;bool known=false;};
  std::array<TspMapping,2> tspBurstMapping_{};
  bool tspBurstMappingActive_=false;
  void advanceTsp(uint64_t tick);
  OrWord tspCpuRead(uint32_t address,unsigned width,bool fetch);
  void tspCpuWrite(uint32_t address,unsigned width,OrWord value);
  OrWord tspCpuReadImpl(uint32_t address,unsigned width,bool fetch,uint8_t* kind);
  void tspCpuWriteImpl(uint32_t address,unsigned width,OrWord value);
  // Exact idle-loop fast-forward for the auxiliary CPU (host speed only; see Riu::advanceTsp).
  // A loop is accepted only when one full iteration starts and ends in an identical architectural state,
  // every byte it wrote is back at its starting value (net memory effect none), and all of its external
  // reads (bytes it did not write itself) are re-verified before each skip. Derived cache: never part of a snapshot, always re-proven before use.
  struct OrDep {uint32_t address=0;unsigned width=0;bool fetch=false;uint8_t kind=0;OrWord value;};
  // One byte of storage the auxiliary CPU can write: space 0 = downloaded QMEM, space 1 = the RIU byte map.
  struct OrTgt {uint8_t space=0;uint32_t key=0;bool present=false;uint8_t value=0,known=0;};
  struct OrStats {
    uint64_t period=0,events=0,dReads=0,dWrites=0,dOriginal=0,dModified=0;OrObs obs;size_t deps=0;
    bool operator==(const OrStats&)const=default;
  };
  struct OrIdle {
    bool valid=false;uint32_t head=0;OrStats stats;OpenRisc::Arch state;std::vector<OrDep> deps;std::vector<OrTgt> written;
  } orIdle_;
  struct OrProbe {
    bool on=false;uint32_t head=0;uint64_t steps=0,total=0,reads0=0,writes0=0,original0=0,modified0=0;bool dirty=false;
    OrObs obs0;std::optional<OrStats> candidate;OpenRisc::Arch state;std::vector<OrDep> deps;std::vector<OrTgt> written;
  } orProbe_;
  uint64_t orProbeCooldown_=0,orEventCalls_=0;
  bool orPeek_=false;
  std::function<void(EvText,uint32_t,unsigned,uint32_t,EvText)> orSavedEvent_;
  void orProbeWindow();
  void orProbeStart();
  void orProbeStop();
  void orProbeAfterStep();
  bool orTryFastForward(uint64_t tick);
  bool orDepHolds(const OrDep& dep);
  bool orWriteTargets(uint32_t address,unsigned width,const OrWord& value,std::vector<OrTgt>& out) const;
  void orReadTargets(uint32_t address,unsigned width,uint8_t kind,std::vector<OrTgt>& out) const;
  bool orCurrent(OrTgt& target) const;
  bool orRestored(const std::vector<OrTgt>& written) const;
  static bool orHasTarget(const std::vector<OrTgt>& list,const OrTgt& t){
    for(const auto& x:list)if(x.space==t.space&&x.key==t.key)return true;
    return false;
  }
  uint32_t tspSelectedTarget() const;
  uint32_t tspPayloadKey(uint32_t target,unsigned lane)const;
  std::optional<bool> lastOutputSync_;
  uint64_t outputSyncReads_=0, outputSyncTransitions_=0;
  // pcWrite/pcRestore identify the verified original paired-write instructions; the second
  // (HAL_AVD_COMB_Set3dCombSpeed, 80503828/8050382C) restores a low byte that is itself INVALID.
  struct CombRestore { uint32_t address; uint8_t bank, low; uint32_t unknown; bool written=false;
    uint32_t pcWrite=0x805f883c, pcRestore=0x805f887c; bool lowUnknown=false; };
  std::optional<CombRestore> combRestore_;
  uint64_t combRestoreCount_=0;
  RiuByte timingSnapshot_;
  bool timingSnapshotPending_ = false;
  unsigned miuSequence_[2]{};
  uint64_t miuReady_[2]{};
  bool miuArmed_[2]{};
  uint64_t bistReady_ = 0;
  uint32_t bistResult_ = 0;
  bool bistPending_ = false;
  uint64_t uartReady_ = 0;
  uint32_t get(uint32_t a, unsigned size) const;
  void put(uint32_t a, unsigned size, uint32_t v);
  inline uint32_t storageKey(uint32_t a) const {
    if (a >= 0x1f203e00 && a < 0x1f203ffc)
      return 0x80000000u + (uint32_t(gopBank()) << 10) + a - 0x1f203e00;
    if (a >= 0x1f205e04 && a < 0x1f206000) {
      const RiuByte* selector = bytes_.findPtr(0x1f205e00);
      if (!selector || selector->known != 255)
        throw std::runtime_error("SC access before bank selector is known");
      return 0x81000000u + (uint32_t(selector->value) << 10) + a - 0x1f205e00;
    }
    if (a >= 0x1f206c04 && a < 0x1f206e00) {
      auto bank = combBank();
      if (!bank) throw std::runtime_error("COMB access before bank selector is known");
      return 0x82000000u + (uint32_t(*bank) << 10) + a - 0x1f206c00;
    }
    return a;
  }
  void updateOutputTiming(uint64_t tick);

public:
  bool candidateVdMcuProgram=false;
  bool candidateAvdMcuProgram=false;
  bool candidateAudioIdma=false;
  const AudioIdma& audioIdma(unsigned i)const{return audioIdma_[i];}
  // EXPLORATORY file audio (src/audio/file_audio.hpp): the machine model behind the decoder DSP port 1F225C00. Unset = no model.
  std::function<void(unsigned offset,unsigned n)> decDspWrite;            // after a guest write to 1F225C00+offset was stored
  std::function<std::optional<uint32_t>(uint16_t address)> decDspMemory;                // IDMA read of decoder memory
  void decDspPublish(unsigned offset,uint16_t v){bytes_[storageKey(0x1f225c00u+offset)]={uint8_t(v),255};bytes_[storageKey(0x1f225c01u+offset)]={uint8_t(v>>8),255};}
  // EXPLORATORY audio SE DSP (src/audio/mstar_dsp.hpp, docs/audio-dsp-core.md): runs the firmware's own uploaded sound-effects DSP
  // program (IDMA port 0 + its external window in guest DRAM) on the interpreted core. Needs candidateAudioIdma.
  bool exploratoryAudioDsp=false;
  uint64_t audioDspDivider=16;                 // 312 MHz CPU-timebase cycles per DSP instruction (DSP clock not measured)
  struct AudioDspStats{
    uint64_t boots=0,restarts=0,advances=0,instructions=0,skipped=0,mailboxReads=0,mailboxWrites=0,mailboxUnknownReads=0,
             dmaStarts=0,ioUnknownReads=0,extUnreadableChunks=0;
    uint32_t extBase=0;std::string lastBoot;
  } audioDspStats;
  const MstarDsp* audioDsp()const{return seDsp_.get();}
  bool exploratoryAvdMcuStartup=false,exploratoryAvdSuspendedBoundary=false;
  bool exploratoryAvdSharedRun=false,diagnosticAvdDeferredStartup=false;
  bool diagnosticAvdSymbolicCodeTables=false;
  bool exploratoryAvdHostResetEmpty=false;
  uint64_t avdHostRequestLatchResets=0;
  uint64_t avdDispatchDivider=32,avdInstructionBudget=1000000;
  const AvdMcuBus& avdMcuBus()const{return avdMcuBus_;}
  std::string avdSharedStateSha()const;
  const VdMcuCpu& avdMcuCpu()const{return avdMcuCpu_;}
  bool avdMcuSuspended()const{return avdMcuSuspended_;}
  const std::string& avdMcuBoundaryReason()const{return avdMcuBoundaryReason_;}
  bool exploratoryVdMcuStartup=false;
  bool dtvDemodModel=false;   // EXPLORATORY DVB-T mailbox model active (Msd309Machine::dtvMailbox)
  bool deferVdSfr8eWrite=false;
  bool exploratoryVdSuspendedBoundary=false;
  bool deferVdResetKeyWrites=false;
  bool exploratoryVdSharedRun=false;
  bool exploratoryDvbtRegisters=false; // opt-in shared register storage; no reset/lock/completion defaults
  DvbtRf dvbtRf; // external ideal input; never owns software FEC/TPS publications or mailbox replies
  bool candidateTspPackets=false;
  DvbtPollTimer dvbtPollTimer;
  uint64_t dvbtTimerClock=0;
  uint64_t dvbtTimerNow()const{return vdInStep_?vdTick_:dvbtTimerClock;}
  void exploratoryZeroVdPoweronRam(){vdPrivateRam_.fill({0,255});}
  TspTransport tspTransport;
  void bindTspTransport();
  void feedTspTransport(uint64_t tick);
  OrWord tspRawWord(uint32_t address)const;
  struct VdInvalidRead {uint16_t pc,address,origin;uint8_t value,known;};
  std::vector<VdInvalidRead> vdInvalidReads; // bounded observation history, not guest or restore state
  DvbtRf::Observation dvbtLiveByte(uint32_t physical)const{
    if(!dvbtRf.enabled)return {};
    if(const auto x=dvbtXdataAddress(physical))return dvbtRf.sample(*x,dtvTunedMHz(),dtvTunedBandwidthMHz());
    return {};
  }
  bool resumeDvbtRegisterAccess(uint64_t tick){
    if(!exploratoryDvbtRegisters || !vdMcuSuspended_)return false;
    if(!vdMcuCpu_.resumePendingMovx())return false;
    vdMcuSuspended_=false;vdMcuBoundaryReason_.clear();vdTick_=tick;return true;
  }
  uint64_t vdDispatchDivider=4,vdInstructionBudget=20000000;
  uint64_t vdMailboxReads()const{return vdMailboxReads_;}
  uint64_t vdMailboxWrites()const{return vdMailboxWrites_;}
  bool vdMcuSuspended()const{return vdMcuSuspended_;}
  const std::string& vdMcuBoundaryReason()const{return vdMcuBoundaryReason_;}
  const VdMcuProgram& vdMcuProgram()const{return vdMcuProgram_;}
  const AvdMcuProgram& avdMcuProgram()const{return avdMcuProgram_;}
  const VdMcuCpu& vdMcuCpu()const{return vdMcuCpu_;}
  bool candidateTsp=false;
  void configureExploratoryTspCpu();
  void configureExploratoryPmAcOn(){pmBoot_.acApplied();}
  void configureExploratoryPm51(std::span<const uint8_t> code,uint64_t divider=32,bool history=false,bool uart=false){
    if(code.size()!=65536 || !divider || divider>4096)
      throw std::runtime_error("PM CODE view/divider outside supported experiment");
    pmCode_=code;pm51_.divider=divider;pm51_.captureHistory=history;exploratoryPm51_=true;
    pm51_.configureCandidateUart(uart);
  }
  const Pm51& pm51()const{return pm51_;}
  void configureProbePmDeferredConfigurations(){
    if(pm51_.started())throw std::runtime_error("PM probe configuration changed after startup");
    pm51_.probeDeferredStartupConfigurations=true;
  }
  void configureExploratoryPmPowerGood(bool good){pmPowerGood_.input(good);}
  // EXPLORATORY: write-to-start bits that complete at once (the guest sets them, the stored bit reads back 0). No device behaviour is implied.
  struct SelfClearBit{uint32_t address;uint8_t mask;};
  std::vector<SelfClearBit> selfClearBits;
  void applySelfClearing(uint32_t a,unsigned n){
    for(const auto& s:selfClearBits)if(s.address>=a && s.address<a+n){auto it=bytes_.find(s.address);if(it!=bytes_.end())it->second.value&=uint8_t(~s.mask);}
  }
  void setPmXdataStorage(bool v){pmXdataStorage=v;pm51_.registerStorage=v;if(v)pm51_.enableStandardInterrupts();}   // exploratory: plain 8051 INT0/timer-0 interrupts

  void setPmBudget(uint64_t n){if(n)pm51_.budget=n;}
  const PmPowerGood& pmPowerGood()const{return pmPowerGood_;}
  void setSarInput(unsigned channel,unsigned millivolts){sar_.input(channel,millivolts);}
  uint32_t registerPairAddress16(uint32_t reg)const{return uint32_t((uint64_t(get(reg,2))|(uint64_t(get(reg+4,2))<<16))<<4);}   // low/high halfwords at reg, reg+4, in 16-byte units
  void configureExploratorySarFullscale(){exploratorySarFullscale_=true;sar_.input(0,3300);sar_.input(1,3300);}
  void configureExploratoryScartIdGrounded(){exploratoryScartIdGrounded_=true;sar_.input(2,0);sar_.input(3,0);}
  uint64_t scartIdSamples()const{return scartIdSamples_;}
  void configureExploratoryScartGrounded(){scart_.ground();}
  void configureExploratoryFetchRevisionByte(unsigned byte){
    if(byte>255)throw std::runtime_error("Fetch revision hypothesis byte must be 0..255");
    exploratoryFetchRevisionByte_=int(byte);
  }
  bool exploratoryCiDetectHigh=false;
  // EXPLORATORY standby handoff (--exploratory-pm51-standby, docs/ir-source-power.md): the original standby routine writes 1, 0, 0x10 to 1F001CA5,
  // prints "Wait for PM51 standby" and polls 1F001C48 (PM XDATA 0E24) until the PM51 reports 2. The PM51 standby program is not emulated: this
  // HYPOTHESIS answers 2 once the handoff sequence is seen, and marks the main SoC as powered off by the PM51 (pm51Standby).
  bool exploratoryPm51Standby=false, pm51Standby=false;
  uint32_t pm51KickSeq_=0;
  uint64_t ciDetectReads=0;
  void configureExploratoryCiDetectHigh(){
    exploratoryCiDetectHigh=true;bytes_[0x1f206891]={4,4};
  }
  void configureExploratoryPqSramIdle(){pqSram_.exploratoryIdle();}
  void configureExploratoryPqDisabledPorts(){
    auto &b=bytes_[0x81000000u+(0x23u<<10)+0x104];
    b.value&=uint8_t(~3u);b.known|=3;
  }
  const PqSram &pqSram()const{return pqSram_;}
  uint64_t scartReads()const{return scart_.reads();}
  void configureExploratoryAnalogDisconnected(bool disconnected=true){analogDisconnected_=disconnected;}
  // External absent-HSYNC experiment, NOT a reset/status-ready value. The
  // matched HAL and driver identify bit14; detector gating/latency unverified.
  void configureExploratoryAvdNoHsync(bool absent=true){exploratoryAvdNoHsync_=absent;}
  uint64_t avdHsyncReads()const{return avdHsyncReads_;}
  // EXPLORATORY no-sync hypothesis for the AVD event latch 11FC (host alias BF206BF8):
  // with no HSYNC/VSYNC the sync-derived event bits 0 and 2 (the only bits the
  // original AVD program consumes) stay clear; all other bits remain invalid.
  void configureExploratoryAvdNoSyncEvents(){exploratoryAvdNoSyncEvents_=true;avdMcuBus_.eventAckClearOnly=true;}
  // DIAGNOSTIC bracketing only (run both 0 and 1): defines AFEC 11DB bit 7, whose reset/producer is unknown.
  void configureDiagnosticAvd11dbBit7(unsigned bit){diagnosticAvd11dbBit7_=int(bit&1);}
  void configureDiagnosticAvdInvalidPublication(){avdMcuBus_.invalidDataPublication=true;}
  bool exploratoryAvdNoSyncEvents()const{return exploratoryAvdNoSyncEvents_;}
  void configureExploratoryVifRevision(unsigned byte){
    if(byte>255)throw std::runtime_error("VIF chip revision hypothesis must be a byte");
    exploratoryVifRevision_=int(byte);
  }
  uint64_t vifRevisionReads()const{return vifRevisionReads_;}
  void configureExploratoryVifZeroInput(uint64_t cycles){vifZeroInput_.configure(cycles);}
  const VifZeroInput& vifZeroInput()const{return vifZeroInput_;}
  uint64_t vifZeroInputReads()const{return vifZeroInputReads_;}
  void configureExploratoryScmiFormat(unsigned byte){
    if(byte>255)throw std::runtime_error("SCMI format fixture byte outside 0..255");
    // Original main/sub read/write targets 1204/1284; only low byte defined.
    // Reset value is an explicit hypothesis, not a silicon default or status.
    for(auto offset:{8u,0x108u})bytes_[0x81000000u+(0x12u<<10)+offset]={uint8_t(byte),255};
  }
  void configureExploratoryIrDmaReset(){exploratoryIrDmaReset_=true;}
  void configureExploratoryIrCapturePresent(){exploratoryIrCapturePresent_=true;}
  void configurePmIrFifo(bool coldEmpty=false){candidatePmIrFifo_=true;if(coldEmpty)pmIrFifo_.coldEmptyHypothesis();}
  void configurePmIrRptLatch(){if(!candidatePmIrFifo_)throw std::runtime_error("PM IR RPT latch hypothesis requires the PM IR FIFO");pmIrFifo_.enableRptLatchHypothesis();}
  const PmIrFifo& pmIrFifo()const{return pmIrFifo_;}
  uint64_t pmIrStatusReads()const{return pmIrStatusReads_;}
  // HYPOTHESIS (OKbin, 2026-12-06): the OKbin firmware (80576AF4) decodes NEC itself from a pulse-period latch: 16-bit period in microseconds at 7B55:7B54
  // (0xFFFF = none), leader window 0x1131.., bit0 0x321.., bit1 0x76D.. (its comparison windows), then 4 bytes custom_hi, custom_lo, cmd, ~cmd, LSB first.
  // Each read of the pair consumes one period. Remote keys are turned into that period train; nothing else about the IR block is modelled.
  void configureIrPeriodReceiver(uint16_t custom){irPeriodMode_=true;irCustom_=custom;}
  bool irPeriodMode()const{return irPeriodMode_;}
  bool irPeriodsQueued()const{return !irPeriods_.empty();}
  uint64_t irPeriodReads()const{return irPeriodReads_;}uint64_t irPeriodsConsumed()const{return irPeriodsConsumed_;}
  void pushIrPeriods(uint8_t cmd){
    uint8_t b[4]={uint8_t(irCustom_>>8),uint8_t(irCustom_),cmd,uint8_t(~cmd)};
    irPeriods_.push_back(4650);
    for(auto byte:b)for(int i=0;i<8;++i)irPeriods_.push_back((byte>>i)&1?2250:1125);
  }
  bool irPeriodRead(uint32_t a,uint8_t&out){
    if(!irPeriodMode_||(a!=0x1f007b54&&a!=0x1f007b55))return false;
    ++irPeriodReads_;if(a==0x1f007b54&&!irPeriods_.empty())++irPeriodsConsumed_;
    uint16_t v=irPeriods_.empty()?0xffff:irPeriods_.front();
    out=a==0x1f007b55?uint8_t(v>>8):uint8_t(v);
    if(a==0x1f007b54&&!irPeriods_.empty())irPeriods_.pop_front();
    return true;
  }
  bool receivePmIrDecoded(uint8_t key,bool repeat){
    if(irPeriodMode_){pushIrPeriods(key);return true;}
    if(!candidatePmIrFifo_)throw std::runtime_error("PM IR FIFO not enabled");
    if(!(knownBits(0x1f007b00,1)&1) || !(get(0x1f007b00,1)&1) ||
       (knownBits(0x1f007b45,1)&15)!=15 || (get(0x1f007b45,1)&15)!=15 ||
       // The stock image sets 7B4D bits 5:4; the OKbin firmware leaves 7B4D=0x18 after its own IR init, so only bit 4 is required (HYPOTHESIS, 2026-12-06).
       (knownBits(0x1f007b4d,1)&0x10)!=0x10 || (get(0x1f007b4d,1)&0x10)!=0x10)
      throw std::runtime_error("PM IR packet while receiver/FIFO disabled or unknown");
    return pmIrFifo_.receive(key,repeat);
  }
  uint64_t irPeriodReads_=0,irPeriodsConsumed_=0;
  bool irPeriodMode_=false;uint16_t irCustom_=0;std::deque<uint16_t> irPeriods_;
  uint64_t irCaptureStatusReads()const{return irCaptureStatusReads_;}
  void captureIrRecord(std::span<const uint8_t> record){
    if(!exploratoryIrCapturePresent_ || !exploratoryIrDmaReset_)
      throw std::runtime_error("external IR capture requires explicit ring/activity experiments");
    irDma_.capture(record,dramWrite); // raw external record only; no host key/UI translation
  }
  uint64_t irDmaStarts()const{return irDma_.starts();}
  uint64_t irDmaCaptures()const{return irDma_.captures();}
  std::optional<unsigned> irDmaProducer()const{return irDma_.producer();}
  uint32_t irDmaAddress()const{return irDma_.address();}
  unsigned irDmaCapacity()const{return irDma_.capacity();}
  void configureExploratoryGopResetWindows(){exploratoryGopResetWindows_=true;}
  uint64_t gopResetPulses()const{return gopResetPulses_;}
  void setOrDivider(uint64_t divider){if(divider)orDivider_=divider;}
  void configureOrTraceBudget(bool first,uint64_t budget,uint64_t divider){orFirstVisits_=first;orBudget_=budget;orDivider_=divider;}
  uint64_t orOriginalWords()const{return orOriginalWords_;}
  uint64_t orModifiedWords()const{return orModifiedWords_;}
  size_t orVisited()const{return orVisited_.size();}
  uint64_t sarConversions()const{return sar_.conversions();}
  std::string tspCoreStateSha()const;
  uint64_t tspCpuInstructions()const{return tspCpu_.instructions();}
  uint32_t tspCpuPc()const{return tspCpu_.pc();}
  bool tspStoredWordKnown(uint32_t address)const; // observer metadata, no read/counter/effect
  uint32_t tspStoredWordKnownMask(uint32_t address)const;
  uint64_t tspCpuReads()const{return tspCpuReads_;}
  uint64_t tspCpuWrites()const{return tspCpuWrites_;}
  bool tspCpuRunning()const{return tspCpu_.running();}
  void configureExploratoryTspResetLow() {tsp_.enableExploratoryResetLow();}
  bool tspQueueKnown() const {return tsp_.known();}
  bool tspResetHeld() const {return tsp_.held();}
  unsigned tspQueueCount() const {return tsp_.count();}
  uint64_t tspResetCount() const {return tsp_.resets();}
  uint64_t tspResetReleases() const {return tsp_.releases();}
  uint64_t tspSubmissions() const {return tsp_.submissions();}
  uint64_t tspIndirectReads() const {return tspIndirectReads_;}
  uint64_t tspIndirectWrites() const {return tspIndirectWrites_;}
  uint64_t tspDownloadRequests() const {return tspDownload_.requests();}
  bool tspDownloadPending() const {return tspDownload_.pending();}
  uint64_t tspDownloadCompletions() const {return tspDownload_.completions();}
  size_t tspDownloadBytes() const {return tspDownload_.bytes();}
  uint32_t tspDownloadSource() const {return tspDownloadSource_;}
  uint8_t tspQmemByte(size_t offset) const {return tspDownload_.byte(offset);}
  bool candidateGopPalette=false;
  bool exploratoryGopPaletteDma=false;
  uint64_t paletteCommits() const { return palette_.commits(); }
  unsigned paletteDefined(unsigned plane) const { return palette_.defined(plane); }
  std::optional<uint32_t> paletteColor(unsigned plane,unsigned index) const { return palette_.color(plane,index); }
  std::optional<uint16_t> paletteMode(unsigned plane,unsigned index) const { return palette_.mode(plane,index); }
  bool candidateGe=false;
  bool candidateGeRectFill=false;
  bool candidateGeBitBlt=false;
  uint64_t geBitBlts=0,geBitBltPixels=0;
  std::string geRegisterFile() const;
  bool geQueueIdle() const { return ge_.idle(); }
  std::string geReg0History() const;   // read-only dump of every known GE register (index=value)
  // Read-only GOP timeline (bounded): guest writes into the GOP aperture and active-latch events, anchored to the original PC.
  struct GopLogEntry { uint64_t tick; uint32_t pc; char kind; unsigned bank, offset, value, n; };
  std::vector<GopLogEntry> gopLog;
  // Last writes to GE register 00 (PC, value), kept only to explain refusals of fill/BitBlt requests.
  std::deque<std::pair<uint32_t,uint16_t>> geReg0Writes;
  uint64_t geRectangles=0,geRasterPixels=0;
  // EXPLORATORY (-1 off, 0 opaque-source, 1 alpha-bit): uniform-colour stretched BitBlt under a stated alpha hypothesis.
  bool fastMmio = false;
  bool hasHyp3ffc_ = false;
  bool gopAckDirty_ = true;
  const RiuByte* p3ffc_ = nullptr;
  const RiuByte* p3ffd_ = nullptr;
  uint64_t lastAdvanceTick_ = 0;
  int exploratoryGeUniformStretch=-1;
  bool exploratoryGeNearestStretch=false;   // EXPLORATORY: non-uniform stretched sources sampled nearest-neighbour
  uint64_t geNearestStretches=0;
  uint64_t geUniformStretches=0,geUniformStretchPixels=0;
  // EXPLORATORY: anti-aliased I2 glyph blit under the hypotheses H1..H5 documented in video/ge_i2_glyph.hpp.
  bool exploratoryGeI2Glyph=false;
  // EXPLORATORY: offscreen-to-GOP surface copy with blend coefficient ONE (see video/ge_blend_copy.hpp).
  bool exploratoryGeBlendCopy=false;
  uint16_t exploratoryGeFillIgnoredReg00=0;   // EXPLORATORY: reg00 bits assumed not to affect a solid fill
  // stored (guest-written) 16-bit RIU register pair at a UHC byte offset; 0xffff known mask required
  bool usbStoredKnown(uint32_t off) const { return knownBits(UsbHost::kBase+off*2,2)==0xffff && knownBits(UsbHost::kBase+(off+2)*2,2)==0xffff; }
  int usbStoredByte(int idx) const { uint32_t a=UsbHost::kBase+uint32_t(idx&~1)*2+uint32_t(idx&1); return knownBits(a,1)==0xff?int(get(a,1)):-1; }   // guest-written UHC byte or -1
  uint32_t usbStoredReg(uint32_t off) const { return get(UsbHost::kBase+off*2,2)|(get(UsbHost::kBase+(off+2)*2,2)<<16); }
  // EXPLORATORY multimedia coprocessor (opt-in): shared view of the mailbox window and a notification of MIPS stores to it / to the reset-control byte.
  std::function<void(uint32_t, unsigned, uint32_t)> coproNotify;
  // EXPLORATORY MIPS FIQ controller (opt-in with the coprocessor): pending bits for hardware interrupt banks 1 (32..63, status 1F2033B0/B4) and 3 (96..127,
  // status 1F2033B8/BC); a status write of 1s clears them (the original FIQ dispatcher 8060AA88 writes the status back, then 0). Masks are the guest's own
  // 1F203390/94 and 1F203398/9C words (bit set = masked); a mask the guest has not written counts as masked. Not a verified model of the real controller.
  // LABELLED HYPOTHESIS (diagnostic exploration only): a read of a register nothing has defined returns 0 instead of stopping; every such address is listed.
  bool exploratoryGeYuvStretch = false;   // EXPLORATORY packed-YUV422 (format 0xE) nearest stretch, requires the uniform-stretch option too
  bool exploratoryBdmaCrcMiu = false;     // EXPLORATORY CRC32 over a MIU0 (DRAM) source, BDMA mode 0x330 (inferred, not verified)
  uint64_t geYuvStretches = 0, geYuvStretchPixels = 0;
  // diagnostic (observation only): distinct guest-written RIU addresses since a given cycle count
  uint64_t writeLogFrom = UINT64_MAX;
  struct WriteStat { uint64_t count = 0; uint32_t firstPc = 0, last = 0; unsigned width = 0; };
  std::map<uint32_t, WriteStat> writeLog;
  std::map<uint32_t, WriteStat> readLog;   // diagnostic (same switch as writeLog): guest reads per RIU address (count, first PC, width)
  bool zeroUnknownReads = false;
  std::map<uint32_t, uint64_t> zeroUnknownLog;
  uint64_t zeroUnknownTotal = 0;
  // EXPLORATORY (--exploratory-mstar-timer N): the one-shot delay timer used by another board's boot stub at 1F006040..4C (CTRL, STATUS, MAX lo, MAX hi).
  // ASSUMPTIONS (MStar delay idiom, not verified on this chip): CTRL bit1 starts a run, STATUS bit0 reads 1 once MAX ticks elapsed, one tick = N guest cycles
  // (a 12 MHz crystal against an unknown core clock), values read back as written, CTRL/MAX reset to 0.
  // EXPLORATORY (--exploratory-miu1-done N): the second DRAM controller block at 1F203100. ASSUMPTION from the other board's boot stub and runtime: writing bit4 of 1F203104 starts a
  // calibration/BIST run, bit8 reads 1 once N guest cycles have elapsed, clearing bit4 clears it again. Not verified on this chip.
  uint32_t miu1DoneCycles = 0;
  struct { bool armed = false; uint64_t start = 0; uint64_t starts = 0, dones = 0; } miu1;
  uint32_t mstarTimerCyclesPerTick = 0;
  struct { uint32_t ctrl = 0, maxLo = 0, maxHi = 0; uint64_t start = 0; bool armed = false, hit = false; uint64_t waits = 0, hits = 0; } mstarTimer;
  bool zeroUnknownKeepsKnown = false;   // --unverified-firmware: the blanket zero-unknown hypothesis no longer discards bytes the guest wrote (stock image keeps the old behaviour byte-for-byte)
  bool fiqModel = false;
  std::array<uint32_t, 4> fiqPending{};
  uint64_t fiqRaises = 0, fiqStatusReads = 0, fiqStatusWrites = 0, fiqLineChanges = 0;
  std::function<void()> fiqChanged;
  // EXPLORATORY IRQ bank 0 (hw 0..31; mask 1F2033D0/D4, final status 1F2033F0/F4 as the original dispatcher 8060A840 reads them;
  // write-1-to-clear assumed like the FIQ model). Used by the DTV video decoder model (MsOS interrupt 3 = hw 3, table 80654D2C).
  bool irqModel = false; uint32_t irqPending0 = 0; uint64_t irqRaises = 0;
  void irqRaise(unsigned hw) { if (!irqModel || hw >= 32) return; irqPending0 |= 1u << hw; ++irqRaises; if (fiqChanged) fiqChanged(); }
  void irqClear(unsigned hw) { if (hw < 32 && (irqPending0 & (1u << hw))) { irqPending0 &= ~(1u << hw); if (fiqChanged) fiqChanged(); } }
  bool irqLine() const {
    if (!irqModel || !irqPending0) return false; uint8_t b[4]; uint32_t mask = 0xffffffffu; bool known = true;
    for (unsigned i = 0; i < 4; ++i) known = known && coproPeekByte(0x1f2033d0u + (i < 2 ? i : i + 2), b[i]);
    if (known) mask = uint32_t(b[0]) | uint32_t(b[1]) << 8 | uint32_t(b[2]) << 16 | uint32_t(b[3]) << 24;
    return (irqPending0 & ~mask) != 0; }
  void fiqRaise(unsigned hw) { if (!fiqModel || hw >= 128) return; fiqPending[hw >> 5] |= 1u << (hw & 31); ++fiqRaises; if (fiqChanged) fiqChanged(); }
  bool fiqLine() const {
    for (unsigned bank : {1u, 3u}) {
      uint32_t maskAddr = bank == 1 ? 0x1f203390u : 0x1f203398u, mask = 0xffffffffu;
      uint8_t b[4]; bool known = true;
      for (unsigned i = 0; i < 4; ++i) known = known && coproPeekByte(maskAddr + (i < 2 ? i : i + 2), b[i]);   // two 16-bit registers, 4 bytes apart
      if (known) mask = uint32_t(b[0]) | uint32_t(b[1]) << 8 | uint32_t(b[2]) << 16 | uint32_t(b[3]) << 24;
      if (fiqPending[bank] & ~mask) return true;
    }
    return false;
  }
  bool coproPeekByte(uint32_t a, uint8_t& v) const { auto it = bytes_.find(a); if (it == bytes_.end() || it->second.known != 255) return false; v = it->second.value; return true; }
  void coproPokeByte(uint32_t a, uint8_t v) { bytes_[a] = {v, 255}; }
  UsbHost usbHost;                     // not serialized (EXPLORATORY pendrive model)
  bool nativeColdBoot=false;           // native cold boot from the reset vector (no CPU bit provenance); set by the native runner
  bool usbDeviceAttachedPort0=false;   // not serialized: re-applied from the options after a restore
  bool exploratoryGeLine=false;   // not serialized: re-applied from the options after a restore
  uint64_t geLines=0,geLinePixels=0;
  bool exploratoryGeGradientFill=false;   // EXPLORATORY: command 0x2030 gradient rectangle fill
  uint64_t geGradientFills=0;
  bool exploratoryGeI8Fill=false;   // EXPLORATORY: indexed (format 4) rectangle fill, index = low byte of colour
  uint64_t geI8Fills=0,geI8FillPixels=0;
  std::string copyRefusal_;
  bool exploratoryGeCopySnapshot=false;   // HYPOTHESIS B4: overlapping blend copies read all source rows before writing
  bool exploratoryGeHeight5Full=false;   // HYPOTHESIS B3': copies read/write every destination row despite register 6F = height-5
  bool exploratoryGePitchWrap=false;   // HYPOTHESIS B5 (not serialized: re-applied from the options after a restore): blend-copy rows past the pitch wrap linearly
  uint64_t geBlendCopyPitchWraps=0,geBitBltPitchWraps=0,geBitBltInvertedSkips=0;
  uint64_t geBlendCopies=0,geBlendCopyPixels=0;
  std::vector<std::string> geBlendCopyLog;   // one JSON object per retired exploratory copy (bounded)
  uint64_t geI2Glyphs=0,geI2GlyphPixels=0;
  void configureExploratoryGeReset() {
    ge_.exploratoryReset();
    // Only original engine enable and virtual-queue selector bits. All other
    // controls remain invalid. This does not assert Titania4 silicon defaults.
    bytes_[0x1f205000]={0xa4,1};
    bytes_[0x1f205004]={0xa5,2};
  }
  uint64_t geSubmitted() const { return ge_.submitted(); }
  uint64_t geCompleted() const { return ge_.completed(); }
  uint64_t geTransferred() const { return ge_.transferred(); }
  bool candidateSemaphore=false;
  void configureExploratorySemaphoreIdle() { semaphore_.exploratoryIdle(); }
  uint64_t semaphoreAcquisitions() const { return semaphore_.acquisitions(); }
  uint64_t semaphoreReleases() const { return semaphore_.releases(); }
  uint64_t semaphoreContentions() const { return semaphore_.contentions(); }
  bool exploratoryCombRestore=false;
  // Explicit transaction experiment: no reset value is assigned. Unknown
  // high bits remain unknown; the temporary low byte is quarantined until
  // the original T4 workaround restores its saved, known low byte.
  bool beginCombRestore(uint32_t address,uint32_t unknown);
  // Second verified paired write whose low byte is INVALID (identity preserved by the restoring SB).
  bool beginCombRestoreInvalidLow(uint32_t address,uint32_t unknown,uint32_t pcWrite,uint32_t pcRestore);
  uint32_t preservedStoreKey(uint32_t address) const;
  uint64_t combRestoreCount() const { return combRestoreCount_; }
  bool combRestorePending() const { return combRestore_.has_value(); }
  bool exploratoryDlcTimeout=false;
  uint64_t exploratoryDisplayClock = 0;
  void configureExploratoryDisplayClock(uint64_t hz) { scaler_.clock(hz); exploratoryDisplayClock=hz; }
  // EXPLORATORY input-signal timing (--exploratory-input-timing / --exploratory-hdmi-signal): what the scaler IP1 mode detector measures for the
  // main window (SC bank 1). Layout from the original gatherer 805F2EA0: reg 0x1E high byte (5E79) bit0/bit1 sync polarity, bit3 interlace;
  // reg 0x1F (5E7C) & 0x1FFF = V total; reg 0x20 (5E80) & 0x3FFF = H period in crystal clocks. The values are generated, not measured hardware.
  // regs 0x12..0x15 (5E48/4C/50/54, 12 bit, gatherer 805F2FE0): V start, H start, V end, H end of the detected active window (width = Hend-Hstart+1).
  struct InputTiming { bool on = false; uint16_t htotal = 0; uint16_t hperiod = 0, vtotal = 0; uint8_t sync = 0; bool window = false; uint16_t vstart = 0, hstart = 0, vend = 0, hend = 0; };
  InputTiming inputTiming;
  // EXPLORATORY DTV: the decoder output (MVOP) reaches the scaler on input 4 (bank 1 reg 0x02 = 0x584 on DTV); while a user multiplex is
  // locked the mode detector sees the stream's 576p50 timing (set by the machine from the mode table). Without it the firmware computes a
  // 10x10 capture window and keeps the NO SIGNAL placeholder.
  InputTiming dtvTiming;
  // EXPLORATORY second HDMI connector (docs/hdmi-input-model.md "HDMI2"): `inputTiming` is the cable on HDMI1, `hdmi2Timing` the cable on HDMI2.
  InputTiming hdmi2Timing;
  // Which HDMI connector the ORIGINAL firmware routes to the scaler: its source switch (806013B0 / 80601484) writes 0x1F221384 bits 2:0 = 2 when
  // HDMI1 is selected and = 1 when HDMI2 is selected (both observed in write logs; the bit meaning beyond that is not known). 0 = no such write yet
  // (legacy: answered as HDMI1, as before this model), -1 = a value that names neither connector.
  int hdmiSelectedPort() const {
    const RiuByte* b = bytes_.findPtr(0x1f221384);
    if (!b || (b->known & 7) != 7) return 0;
    return (b->value & 7) == 2 ? 1 : (b->value & 7) == 1 ? 2 : -1;
  }
  // The cable on the connector the firmware currently selects (an empty, unplugged timing if it selects neither).
  const InputTiming& hdmiTiming() const { static const InputTiming none; const int p = hdmiSelectedPort(); return p == 2 ? hdmi2Timing : p >= 0 ? inputTiming : none; }
  bool hdmiCablePlugged() const { return inputTiming.on || hdmi2Timing.on; }
  // EXPLORATORY HDMI/DVI sound gate (host-side sound only; the audio DSP is not emulated): true while the firmware routes HDMI connector `port`
  // (1/2) to the scaler (bank 1 reg 0x02 & 7 = 7 and 0x1F221384 as above) and that connector has a cable. The audio input mux is checked by the caller.
  bool hdmiAudioRouted(int port) const {
    const auto sel = scByte(1, 0x08); if ((sel.known & 7) != 7 || (sel.value & 7) != 7) return false;
    const int p = hdmiSelectedPort(); if ((p == 0 ? 1 : p) != port) return false;
    return (port == 2 ? hdmi2Timing : inputTiming).on;
  }
  // EXPLORATORY analog component inputs (docs/analog-input-model.md): YPbPr and VGA reach the scaler through the analog ADC, bank 1 reg 0x02
  // bits 2:0 = 0 (observed YPbPr 0x4F0, VGA 0x80). The firmware separates them with ADC mux reg 1F204A04 (observed YPbPr 0x6000, VGA 0x4000;
  // meaning inferred from the write-log diff, not documented). Each timing answers only while its own connector is selected. Generated, not measured.
  InputTiming ypbprTiming, vgaTiming;
  std::optional<uint16_t> adcInputMux() const { return knownReg16(0x1f204a04); }
  // ADC PLL divider (1F204C00): the firmware writes samples per line - 3 (observed 0x895 for 1080p60's 2200, 0x66F for 720p60's 1650, 0x6BD for
  // 576p50's 864 x 2: SD component is sampled at twice the pixel rate). Meaning inferred from those values; used to scale the capture window.
  std::optional<uint16_t> adcSamplesPerLine() const { auto v = knownReg16(0x1f204c00); if (!v) return {}; return uint16_t(*v + 3); }
  std::optional<uint16_t> knownReg16(uint32_t a) const {
    const RiuByte* l = bytes_.findPtr(a); const RiuByte* h = bytes_.findPtr(a + 1);
    if (!l || !h || l->known != 255 || h->known != 255) return {};
    return uint16_t(l->value | (h->value << 8));
  }
  const InputTiming* analogTimingSelected() const {
    if (!ypbprTiming.on && !vgaTiming.on) return nullptr;
    auto mux = adcInputMux(); if (!mux) return nullptr;
    if ((*mux & 0xf000) == 0x6000 && ypbprTiming.on) return &ypbprTiming;
    if ((*mux & 0xf000) == 0x4000 && vgaTiming.on) return &vgaTiming;
    return nullptr;
  }
  // EXPLORATORY ADC auto-phase result (docs/analog-input-model.md "Auto Adjust"): the firmware's phase search (805E86E8) sets each ADC phase,
  // waits, then calls the reader 805F2244, which polls SC bank 1 reg 0x19 bit 1 (805FCFA0) until it reads 1 (at most 500 polls), until it
  // reads 0 (at most ~1000), reads the 32-bit value in regs 0x1B:0x1A (805FCF18) and keeps it only if bit 1 still reads 1; up to 100 tries.
  // With these registers unmodelled every sample timed out (~100 000 polls each) and VGA stayed on "Auto Adjusting...". Answered only while
  // a generated YPbPr/VGA signal is selected on the analog path (bank 1 reg 0x02 bits 2:0 = 0). The ready bit's real timing is unknown: it
  // follows the firmware's own handshake (4 polls high, 4 low). The value is the same at every phase (a generated signal has no sampling
  // phase), so the search keeps its first phase. Not a measurement of the real ADC.
  uint64_t autoPhaseReads = 0;
  bool autoPhaseActive() const {
    if (scBank() != 1u) return false;
    auto sel = scByte(1, 0x08); if ((sel.known & 7) != 7 || (sel.value & 7) != 0) return false;
    return analogTimingSelected() != nullptr;
  }
  static constexpr uint32_t kAutoPhaseValue = 0x00100000u;   // arbitrary, phase-independent, non-zero
  // the generated external signal (HDMI / YPbPr / VGA) the firmware's input selection reaches now; HDMI while plugged and no analog input is selected
  // (keeps the HDMI presenter behaviour of earlier runs)
  const InputTiming* externalInputTiming() const {
    auto sel = scByte(1, 0x08);
    if ((sel.known & 7) == 7 && (sel.value & 7) == 0) if (auto* a = analogTimingSelected()) return a;
    // HDMI only while the firmware's input mux is on the digital path (bits 2:0 = 7, same rule as inputTimingByte): a cable left in the HDMI
    // connector must not cover the picture of AV/S-Video/SCART/ATV/DTV (bits = 4) or YPbPr/VGA (bits = 0). Unknown selection keeps the old answer.
    if ((sel.known & 7) == 7 && (sel.value & 7) != 7) return nullptr;
    return hdmiTiming().on ? &hdmiTiming() : nullptr;   // the cable on the HDMI connector the firmware selects (HDMI2 section)
  }
  bool inputTimingActive() const { return hdmiCablePlugged() || ypbprTiming.on || vgaTiming.on || (dtvTiming.on && dtvLockedMux() >= 0); }
  std::optional<uint8_t> inputTimingByte(uint32_t a) const {
    if (!inputTimingActive() || scBank() != 1u) return {};
    // only while the firmware selects the digital (HDMI/DVI) input: bank 1 reg 0x02 bits 2:0 = 7 (observed: HDMI 0x407/0x487, AV 0x584, YPbPr 0x4F0, VGA 0x80)
    const InputTiming* tp = nullptr;
    { auto sel = scByte(1, 0x08); if (!(sel.known & 7)) return {};
      if ((sel.value & 7) == 7 && hdmiTiming().on) tp = &hdmiTiming(); else if ((sel.value & 7) == 4 && dtvTiming.on && dtvLockedMux() >= 0) tp = &dtvTiming;
      else if ((sel.value & 7) == 0 && (tp = analogTimingSelected())) {} else return {}; }
    const InputTiming& inputTiming = *tp;
    switch (a) {
    case 0x1f205e79: return inputTiming.sync;
    case 0x1f205e7c: return uint8_t(inputTiming.vtotal);
    case 0x1f205e7d: return uint8_t((inputTiming.vtotal >> 8) & 0x1f);
    case 0x1f205e80: return uint8_t(inputTiming.hperiod);
    case 0x1f205e81: return uint8_t((inputTiming.hperiod >> 8) & 0x3f);
    case 0x1f205e48: return inputTiming.window ? std::optional<uint8_t>(uint8_t(inputTiming.vstart)) : std::nullopt;
    case 0x1f205e49: return inputTiming.window ? std::optional<uint8_t>(uint8_t((inputTiming.vstart >> 8) & 0x0f)) : std::nullopt;
    case 0x1f205e4c: return inputTiming.window ? std::optional<uint8_t>(uint8_t(inputTiming.hstart)) : std::nullopt;
    case 0x1f205e4d: return inputTiming.window ? std::optional<uint8_t>(uint8_t((inputTiming.hstart >> 8) & 0x0f)) : std::nullopt;
    case 0x1f205e50: return inputTiming.window ? std::optional<uint8_t>(uint8_t(inputTiming.vend)) : std::nullopt;
    case 0x1f205e51: return inputTiming.window ? std::optional<uint8_t>(uint8_t((inputTiming.vend >> 8) & 0x0f)) : std::nullopt;
    case 0x1f205e54: return inputTiming.window ? std::optional<uint8_t>(uint8_t(inputTiming.hend)) : std::nullopt;
    case 0x1f205e55: return inputTiming.window ? std::optional<uint8_t>(uint8_t((inputTiming.hend >> 8) & 0x0f)) : std::nullopt;
    default: return {};
    }
  }
  std::optional<unsigned> scBank() const {
    const RiuByte* b = bytes_.findPtr(0x1f205e00);
    if(!b || b->known!=255) return {};
    return b->value;
  }
  RiuByte scByte(unsigned bank, unsigned offset) const {
    if(bank>=256 || offset<4 || offset>=512) throw std::runtime_error("SC bank/register out of bounds");
    auto it=bytes_.find(0x81000000u+(bank<<10)+offset);
    return it==bytes_.end()?RiuByte{}:it->second;
  }
  std::optional<PanelTiming> panelTiming() const;
  uint64_t displayFrames(uint64_t tick) const { return scaler_.frames(tick); }
  bool exploratoryGopVsyncLatch=false;
  const GopUpdate& gopUpdate()const{return gopUpdate_;}
  size_t gopActiveBytes()const{return gopActive_.size();}
  RiuByte gopActiveByte(unsigned bank,unsigned offset)const;
  uint64_t outputSyncReads() const { return outputSyncReads_; }
  uint64_t outputSyncTransitions() const { return outputSyncTransitions_; }
  void configureExploratoryScBank(unsigned bank) {
    if (bank > 255) throw std::runtime_error("SC initial bank out of range");
    put(0x1f205e00, 1, bank);
  }
  void configureExploratoryGammaEnable(bool enable) {
    // Keep unrelated bank-10 control bits unknown; neither branch is claimed
    // to be the physical reset state. Run both configurations separately.
    bytes_[0x81000000u + (0x10u << 10) + 0x140] = {uint8_t(0xa4 | enable), 1};
  }
  void configureExploratorySubwindowEnable(bool enable) {
    // BK20_10 bit1 is subwindow enable in the matching MStar control path.
    // Its power-on state is unknown. This sets exactly one experimental bit.
    bytes_[0x81000000u+(0x20u<<10)+0x40]={uint8_t(0xa5|(enable?2:0)),2};
  }
  void configureExploratoryDlcPending(bool pending) {
    // Stock msDlcInitWithCurve checks a pre-existing capture-range update
    // request. Named reference msDlc_SetCaptureRange strobes this bit after
    // programming the range. Its reset value and bit-3 completion are unknown.
    bytes_[0x81000000u+(0x1au<<10)+0x10]={uint8_t(0xa1|(pending?4:0)),4};
  }
  void configureExploratoryCombBank(unsigned bank) {
    if(bank>255)throw std::runtime_error("COMB bank out of range");
    put(0x1f206c00,1,bank);
  }
  std::optional<unsigned> combBank() const {
    auto it=bytes_.find(0x1f206c00);
    if(it==bytes_.end() || it->second.known!=255)return {};
    return it->second.value;
  }
  // Banked GOP window access is corroborated by stock 8053A140/A210 and
  // Titania4 GFLIP. No reset selector, IRQ or write-ack value is invented.
  bool gopBankKnown() const;
  void configureExploratoryGopBank(unsigned bank) {
    if(bank>15)throw std::runtime_error("GOP initial bank out of range");
    bytes_[0x1f203ffc]={uint8_t(0xa0|bank),15}; // IRQ flags/ACK remain unknown
  }
  uint8_t gopBank() const;
  RiuByte gopByte(unsigned bank, unsigned offset) const;
  void saveTimingSnapshot() {
    auto it = bytes_.find(0x1f205e00);
    timingSnapshot_ = it == bytes_.end() ? RiuByte{} : it->second;
    timingSnapshotPending_ = true;
  }
  bool restoreTimingSnapshot() {
    if (!timingSnapshotPending_) return false;
    bytes_[0x1f205e00] = timingSnapshot_;
    timingSnapshotPending_ = false;
    return true;
  }
  void setSpiStatusHypothesis(int v) { spi_.nor.statusHypothesis = v; }
  void configureSpi(NorModel model, SpiUnknownInput input) { spi_.nor.model = model; spi_.nor.unknownInput = input; }
  bool spiDataUnknown(uint64_t tick) const { return spi_.dataReady(tick) && spi_.dataKnown() == 0; }
  unsigned undocumentedSpiSamples() const { return spi_.nor.undocumentedSamples; }
  void prepareRmw(uint32_t a, uint32_t definedBits) { pendingRmw_[a] = definedBits; }
  void preparePreservedWrite(uint32_t a,unsigned n,uint32_t unknown) {
    auto full=n==4?0xffffffffu:(1u<<(n*8))-1;
    pendingRmw_[a]=full&~unknown; preservedUnknownWrite_[a]=unknown;
  }
  void prepareMaskedRead(uint32_t a, uint32_t consumed) { hasFastConsumed_ = true; fastConsumedAddr_ = a; fastConsumedMask_ = consumed; }
  void prepareOpaqueRead(uint32_t a) { opaqueRead_=a; }
  uint32_t knownBits(uint32_t a, unsigned size) const;
  uint32_t storedValue(uint32_t a, unsigned size) const { return get(a, size); }   // the guest's last write (observation only; pair with knownBits)
  std::optional<bool> gopMiu1(unsigned bank)const{
    if(bank!=1 && bank!=4)return {};
    unsigned mask=bank==1?0x20:0x40;
    if(!(knownBits(0x1f2025e4,2)&mask))return {};
    return bool(get(0x1f2025e4,2)&mask);
  }
  uint32_t controlByteKey(uint32_t a) const;
  bool symbolicInit = false;
  bool candidateBdma = false;
  bool gpioI2c = false;
  bool candidateMiu = false;
  bool virtualRtc = false;
  bool candidateUtmi = false;
  bool candidateSpi = false;
  bool candidateChipId = false;
  bool candidateGamma = false;
  uint64_t gammaCommits() const { return gamma_.commits; }
  void resetMiuModel() {
    // Inferred from stock BIST0 preceding any selector write, followed by
    // explicit bit15=1 selection in BIST1. Only this bit is defined.
    bytes_[0x1f2025e1] = {0x25, 0x80};
  }
  // the station's PAL signal also feeds the original AVD program (same model as --exploratory-atv-signal, switched by the tuner)
  GpioI2c& gpioBus() { return gpio_; }
  void pllTuner(bool on) { gpio_.tuner.on = on; if (on && !exploratoryAtvSignal_) { atvHTotal_ = 1135; atvFieldLines_[0] = 312; atvFieldLines_[1] = 313; atvFieldSteps_ = 20000; } }
  bool atvSignalNow() const { return exploratoryAtvSignal_ || atvLockedStation() >= 0 || lineSignalNow(); }
  // EXPLORATORY line inputs (docs/line-input-model.md): which CVBS / Y-C connector the firmware has routed to the video decoder right now, read
  // only from what the ORIGINAL firmware wrote (no signal needed): SC bank 1 reg 0x02 bits 2:0 = 4 (decoder path; HDMI 7, YPbPr/VGA 0) and the
  // ADC/VD input mux 1F204A00 / 1F204A08 / 1F204A0C as written on each source switch (host write-log diffs, docs/line-input-model.md):
  // AV1 08/904/2, AV2 08/902/2, S-Video 18/B31/3, SCART 28/900/3. DTV also uses path 4 but rewrites only 1F204A0C (= 0). ATV writes the
  // same triple as AV1; it differs in the AFEC byte 1F206A40 (ATV 0xBC, every line input 0xB0): bits 3:2 set = tuner path. Meanings are
  // inferred from those diffs. Unknown combinations -> None.
  enum class LineInput : uint8_t { None = 0, Av1, Av2, SVideo, Scart };
  static constexpr size_t kLineInputs = 5;
  static const char* lineInputName(LineInput l) { static const char* n[kLineInputs] = {"none", "av1", "av2", "svideo", "scart"}; return n[size_t(l)]; }
  LineInput selectedLineInput() const {
    const auto r02 = scByte(1, 0x08); if ((r02.known & 7) != 7 || (r02.value & 7) != 4) return LineInput::None;
    auto w = [&](uint32_t at) -> int { const RiuByte* b = bytes_.findPtr(at); return b && b->known == 0xff ? int(b->value) : -1; };
    const int m0 = w(0x1f204a00), m8 = w(0x1f204a08), m9 = w(0x1f204a09), mc = w(0x1f204a0c), afec = w(0x1f206a40);
    if (m0 == 0x28 && (m8 < 0 || m9 < 0 || (m8 | ((m9 & 0x0f) << 8)) == 0x900) && (mc < 0 || mc == 3)) return LineInput::Scart;   // 0x28 is written only for
    // SCART; the boot save state (which starts on SCART) carries 1F204A08/0C without provenance, so unknown is accepted there
    if (m0 < 0 || m8 < 0 || m9 < 0 || mc < 0) return LineInput::None;
    const int pin = m8 | ((m9 & 0x0f) << 8);
    if (m0 == 0x08 && pin == 0x904 && mc == 2) return (afec >= 0 && (afec & 0x0c) == 0) ? LineInput::Av1 : LineInput::None;   // with AFEC 0xBC = ATV
    if (m0 == 0x08 && pin == 0x902 && mc == 2) return LineInput::Av2;
    if (m0 == 0x18 && pin == 0xb31 && mc == 3) return LineInput::SVideo;
    return LineInput::None;
  }
  struct LineSignal { bool plugged = false; std::string picture; };
  std::array<LineSignal, kLineInputs> lineSignals{};
  bool anyLinePlugged = false;   // keeps the hot read paths free of the mux lookups when nothing is plugged
  LineInput lineSignalInput() const { if (!anyLinePlugged) return LineInput::None; const auto l = selectedLineInput(); return lineSignals[size_t(l)].plugged ? l : LineInput::None; }
  bool lineSignalNow() const { return lineSignalInput() != LineInput::None; }
  void setLineSignal(LineInput l, bool plugged, std::string picture) {
    lineSignals[size_t(l)] = {plugged, plugged ? std::move(picture) : std::string()};
    anyLinePlugged = false; for (size_t i = 1; i < kLineInputs; ++i) anyLinePlugged |= lineSignals[i].plugged;
    if (anyLinePlugged && !exploratoryAtvSignal_) { atvHTotal_ = 1135; atvFieldLines_[0] = 312; atvFieldLines_[1] = 313; atvFieldSteps_ = 20000; }   // the same PAL field model as an ATV station
  }
  // EXPLORATORY ATV stations (docs/atv-tuner-model.md): RF picture-carrier frequencies the user places on the "antenna". The tuned RF is
  // derived from the firmware's own PLL frame (divider x 62.5 kHz - 38.9 MHz IF; checked against the ATV Manual Tuning frequency display).
  struct AtvStation { double mhz = 0; std::string picture; double level = 1.0; std::string name, text; uint16_t networkId=0; std::vector<uint8_t> teletextPackets; };
  void livePut(uint32_t a, uint8_t v) { put(a, 1, v); }
  uint8_t liveGet(uint32_t a) const { return uint8_t(get(a, 1)); }
  std::vector<AtvStation> atvStations;
  double atvTunedMHz() const { const auto t=gpio_.pllTune();return t && !t->digital?t->mhz:-1; }
  double dtvTunedMHz() const { const auto t=gpio_.pllTune();return t && t->digital?t->mhz:-1; }
  unsigned dtvTunedBandwidthMHz()const{const auto t=gpio_.pllTune();return t && t->digital?t->bandwidthMHz:0;}
  struct DtvMux { double mhz = 0; std::string picture, spec; };   // EXPLORATORY user multiplex (docs/dtv-demod-model.md)
  std::vector<DtvMux> dtvMuxes;
  int dtvLockedMux() const { const double f = dtvTunedMHz(); if (f < 0) return -1; for (size_t i = 0; i < dtvMuxes.size(); ++i) if (std::fabs(f - dtvMuxes[i].mhz) <= 1.0) return int(i); return -1; }
  int atvLockedStation(double* offset = nullptr) const {
    const double f = atvTunedMHz(); if (f < 0) return -1; int best = -1; double bd = 3.0;
    for (size_t i = 0; i < atvStations.size(); ++i) { double d = std::fabs(f - atvStations[i].mhz); if (d <= bd) { bd = d; best = int(i); } }
    if (offset && best >= 0) *offset = f - atvStations[size_t(best)].mhz; return best; }
  GpioI2c::PllTuner& tuner() { return gpio_.tuner; }
  void holdI2cSda(bool enabled) { gpio_.driveLow(0x1f203d05, 4, enabled); }
  void enableCandidateUart() {
    uartEnabled_ = true;
    put(0x1f201318, 1, 0);
  }
  std::string stopReason, uart;
  std::function<void(EvText, uint32_t, unsigned, uint32_t, EvText)> event;
  struct BdmaLogEntry{uint32_t src,len,dst;uint64_t tick;};
  std::vector<BdmaLogEntry> bdmaLog;                // every flash-to-MIU0 copy the guest requested (observation only)
  // GE register as seen by the GE decoders. EXPLORATORY: when --exploratory-ge-fill-ignore-reg00 includes bit 15, bit 15 of register 00 (0x1F205000)
  // is treated as having no effect on any decoded command (the other-board firmware sets it; its meaning is not established).
  std::pair<uint16_t,uint16_t> geRegPair(uint32_t address) const {
    auto value=uint16_t(get(address,2));auto known=uint16_t(knownBits(address,2));
    if(address==0x1f205000 && (exploratoryGeFillIgnoredReg00&0x8000))value&=uint16_t(~0x8000);
    return {value,known};
  }
  bool exploratoryBdmaMemCopy=false;              // --exploratory-bdma-mem-copy
  bool exploratoryBdmaKsegAddr=false;             // --exploratory-bdma-kseg-addr (requires --exploratory-bdma-mem-copy)
  uint64_t bdmaKsegCopies=0;
  // EXPLORATORY TSP PVR record engine (--exploratory-tsp-pvr, "str2mi"): see Riu::pvrRecord. Not in snapshots: the write address restarts at the
  // ping-pong head on the next enable/flush, so a snapshot taken mid-recording resumes with a jump the firmware's own reader sees as a wrap.
  std::function<void(std::span<const uint8_t>)> tspFileInPacket;   // EXPLORATORY file input (set by --exploratory-copro-media): receives each 188-byte packet
  // EXPLORATORY system time clock (set by --exploratory-copro-media): the movie player sets it through TSP registers 420488 (low 32 bits) and 420490
  // (bit 32) and expects it to run. ASSUMPTION: 90 kHz of the emulator's clock, always running; the player sets it again when it leaves a pause.
  bool stcRunning=false;
  uint64_t stc(uint64_t tick)const{return (stcBase_+(tick-stcSetAt_)*3/10400)&0x1ffffffffull;}   // 312 MHz -> 90 kHz
  std::function<bool()> tspFileInRoom;   // the decoders' input buffers can take the next block (unset: always)
  void tspFileInService(uint64_t cycles);
  TspFileIn tspFileIn;
  bool exploratoryTspPvr=false;
  bool pvrActive_=false,pvrRestart_=false;
  uint32_t pvrWrite_=0;
  uint64_t pvrPackets=0,pvrBytes=0,pvrWraps=0,pvrEnables=0,pvrSkipped=0,pvrAssumedResetBits=0,pvrFlushes=0;
  std::string pvrLastRefusal;
  void pvrRecord(std::span<const uint8_t> ts, uint64_t cycles);
  unsigned tspDmaShift=6;                         // TSP firmware DMA source = reg[15:0] << shift (6 on the stock Titania4 image; the other-board image logs 0x918A00 for register 0x918A: shift 8)
  bool avdInstructionText=true;                   // true only while an event trace/replay needs the AVD 8051 disassembly in every instruction event (set by the machine)
  bool avdIdleSkip=false;                         // exact fast-forward of the AVD 8051 idle SJMP $ (host speed only)
  bool orIdleSkip=false;                          // host-speed idle-loop fast-forward of the auxiliary CPU (set by the machine only when no event stream is recorded)
  std::function<void(uint64_t)> orSideEffects;    // credits the events a skipped loop would have emitted (keeps the machine's side-effect generation exact)
  std::function<OrObs()> orObserve;               // machine log-filter counters (suppressed-record counts) + change epoch
  std::function<void(const OrObs&,uint64_t)> orObserveCredit;   // adds per-iteration counter deltas times the skipped iteration count
  std::function<std::vector<uint8_t>(uint32_t, size_t)> flashRead;
  // Guest SPI NOR program/erase into the copy-on-write flash overlay (set by the machine).
  std::function<size_t(uint32_t, std::span<const uint8_t>)> flashProgram;
  std::function<void(uint32_t, uint32_t)> flashErase;
  const SpiIsp& spiIsp() const { return spi_; }
  void enableSpiNorWrite() { spi_.nor.writeSupport = true; }
  // HYPOTHESIS (opt-in): a powered USB PHY with no device attached sees SE0 on the host port, so the UTMI
  // line-state bits 7:6 of USBC+0x10 (D-/D+, per the cross-SoC Linux mstar_usbc.h) are 0. Applies only after the
  // guest itself powered the port-0 PHY (UTMI PWRCTRL 1F207500 bit 15 = 0). All other USBC bits stay invalid.
  void configureExploratoryUsbNoDevice() { exploratoryUsbNoDevice_ = true; }
  // Port 0: USBC 1F200E00 / UTMI 1F207500; port 1: USBC 1F200F00 / UTMI 1F207400 (original boot writes both).
  bool usbPhyPowered(unsigned port = 0) const {
    uint32_t pwr = port ? 0x1f207400u : 0x1f207500u;
    return (knownBits(pwr, 2) & 0x8000) && !(get(pwr, 2) & 0x8000);
  }
  // USBC+0x10 (UTMI signal) of a port whose line-state bits 7:6 the active USB hypothesis defines, or 0, and their value.
  // no-device hypothesis: a guest-powered PHY with no device sees SE0 (D-/D+ = 0).
  // bracketing diagnostic: a guest-POWERED-DOWN PHY (PWRCTRL bit 15 = 1 written by the guest) has no grounded line state;
  // run D+ = 0 and D+ = 1 and report only conclusions that hold for both.
  uint32_t usbLineStateRegister(uint32_t a, unsigned n, uint32_t* value = nullptr) const {
    for (unsigned port = 0; port < 2; ++port) {
      uint32_t reg = port ? 0x1f200f10u : 0x1f200e10u, pwr = port ? 0x1f207400u : 0x1f207500u;
      if (!(a <= reg && uint64_t(a) + n > reg)) continue;
      bool known = (knownBits(pwr, 2) & 0x8000) != 0;
      bool powered = known && !(get(pwr, 2) & 0x8000);
      if (usbDeviceAttachedPort0 && port == 0 && powered) { if (value) *value = 0x40u; return reg; }   // full-speed J state: D+ high
      if (exploratoryUsbNoDevice_ && powered) { if (value) *value = 0; return reg; }
      if (diagnosticUsbUnpoweredDplus_ >= 0 && known && !powered) { if (value) *value = diagnosticUsbUnpoweredDplus_ ? 0x40u : 0u; return reg; }
      return 0;
    }
    return 0;
  }
  // BRACKETING: VIF carrier-recovery lock status (0x1F224471 bit 0, reference CR_LOCK_STATUS). Bit 0 only; run 0 and 1.
  void configureDiagnosticVifCrLock(unsigned bit) { diagnosticVifCrLock_ = int(bit & 1); }
  // HYPOTHESIS: with no HSYNC the published AFEC HTotal bytes (11C7 -> BF206B8D low, 11C8 -> BF206B90 high) read a constant.
  void configureExploratoryAvdHtotal(unsigned value) { exploratoryAvdHtotal_ = int(value & 0xffff); }
  // HYPOTHESIS: the AFEC noise-magnitude byte (HAL_AVD_AFEC_GetNoiseMag, BF206A04) reads a constant; bracket it.
  void configureExploratoryAvdNoise(unsigned value) { exploratoryAvdNoise_ = int(value & 0xff); }
  // EXPLORATORY: PAL input signal for the AVD MCU. htotal = published 4xfsc clocks per line, linesA/linesB = lines of the even/odd field,
  // fieldSteps = AVD MCU instructions per field (ASSUMED MCU instruction rate). All other AFEC inputs read as zero fixtures (labelled).
  void configureExploratoryAtvSignal(unsigned htotal, unsigned linesA, unsigned linesB, unsigned fieldSteps);
  std::optional<VdByte> atvSharedRead(uint32_t a) const;
  bool exploratoryAtvSignal() const { return exploratoryAtvSignal_; }
  uint64_t atvFieldEvents() const { return atvFieldIndex_; }
  // HYPOTHESIS (protocol decoded from the original routine 80503CE0, content unknown): the AFEC address pair 11A1:11A0 (BF206B41:BF206B40) latches a
  // register address; with address 0x6A3C and bit 7 of the low byte set, the data pair 119D:119E (BF206B39:BF206B3C, high:low) reads and writes the
  // content of that indirectly addressed 16-bit register instead of the plain bytes. The content is a bracketed constant until written.
  void configureExploratoryAfecIndirect(unsigned value) { exploratoryAfecIndirect_ = int(value & 0xffff); afecIndirectValue_ = uint16_t(value); }
  bool afecIndirectActive() const {
    // raw stored bytes only (knownBits/get consult this predicate, so they must not be used here)
    if (exploratoryAfecIndirect_ < 0) return false;
    auto lo = bytes_.find(storageKey(0x1f206b40)), hi = bytes_.find(storageKey(0x1f206b41));
    if (lo == bytes_.end() || hi == bytes_.end() || lo->second.known != 255 || hi->second.known != 255) return false;
    return hi->second.value == 0x6a && lo->second.value == (0x3c | 0x80);
  }
  uint64_t afecIndirectReads() const { return afecIndirectReads_; }
  uint64_t afecIndirectWrites() const { return afecIndirectWrites_; }
  uint16_t afecIndirectValue() const { return afecIndirectValue_; }
  // HYPOTHESIS: only the bits in `mask` of the byte at `address` read as `value`; every other bit keeps its provenance. Guest writes are rejected.
  // scBank >= 0 scopes an address inside the banked scaler aperture (BF205E04..) to that bank selector value (BF205E00).
  bool hypothesisApplies(const HypothesisBits& h) const {
    if (h.init || h.ack) return false;   // reset-value / mailbox-ack hypotheses use ordinary storage: seeded into storage once, then ordinary register behaviour
    if (h.scBank < 0) return true;
    auto it = bytes_.find(0x1f205e00);
    return it != bytes_.end() && it->second.known == 255 && it->second.value == unsigned(h.scBank);
  }
  mutable std::array<uint64_t, 16> hypPages_{};
  mutable size_t hypPagesBuiltFor_ = 0;
  bool mayHaveHypothesis(uint32_t a, unsigned n) const {
    if (hypothesisBits_.empty()) return false;
    if (hypPagesBuiltFor_ != hypothesisBits_.size()) {
      hypPages_.fill(0);
      for (const auto& h : hypothesisBits_) {
        uint32_t pg = (h.address - 0x1f000000u) >> 12;
        if (pg < 1024u) hypPages_[pg >> 6] |= 1ull << (pg & 63u);
      }
      hypPagesBuiltFor_ = hypothesisBits_.size();
    }
    if (a < 0x1f000000u || a >= 0x1f400000u) return false;
    uint32_t p0 = (a - 0x1f000000u) >> 12;
    uint32_t p1 = ((a + (n ? n - 1 : 0)) - 0x1f000000u) >> 12;
    if (p0 < 1024u && ((hypPages_[p0 >> 6] >> (p0 & 63u)) & 1ull)) return true;
    if (p1 != p0 && p1 < 1024u && ((hypPages_[p1 >> 6] >> (p1 & 63u)) & 1ull)) return true;
    return false;
  }
  void addHypothesisBits(uint32_t address, unsigned mask, unsigned value, int scBank = -1, bool rmw = false, bool init = false, bool ack = false) {
    if (!(address >= 0x1f000000u && address < 0x1f400000u) || !(mask & 255) || (value & ~mask & 255)) throw std::runtime_error("invalid bit hypothesis");
    for (auto& h : hypothesisBits_) if (h.address == address && h.scBank == scBank && (h.mask & mask)) throw std::runtime_error("duplicate bit hypothesis");   // disjoint masks of one byte may be bracketed separately
    if (scBank >= 0 && (address < 0x1f205e04u || address >= 0x1f206000u)) throw std::runtime_error("scaler bank scope needs an address inside BF205E04..");
    if (address == 0x1f203ffcu || address == 0x1f203ffdu) hasHyp3ffc_ = true;
    hypothesisBits_.push_back({address, uint8_t(mask), uint8_t(value), 0, scBank, rmw, init, ack, false});
    if (init && !(scBank >= 0 && address >= 0x1f205e04u && address < 0x1f206000u)) {   // EXPLORATORY reset value (bank-scoped scaler ones are seeded lazily at their first read): the MASK bits start known with VALUE; the guest's own writes replace them as for any register
      auto& b = bytes_[initKey(address, scBank)];
      b.value = uint8_t((b.value & ~mask) | value);
      b.known |= uint8_t(mask);
    }
  }
  const std::vector<HypothesisBits>& hypothesisBits() const { return hypothesisBits_; }
  // After a snapshot restore: reset-value (+init) hypotheses seed bytes whose masked bits are still unknown (a restored byte the guest already wrote is left alone).
  // Storage key for seeding a reset-value hypothesis; a scaler-bank-scoped one addresses its own bank without needing the (unknown) current selector.
  // Lazy seeding of a bank-scoped reset-value hypothesis: the first read of the byte while its bank is selected and the byte is still unknown.
  void seedLazyInit(uint32_t a, unsigned n) {
    auto sel = bytes_.find(0x1f205e00);
    if (sel == bytes_.end() || sel->second.known != 255) return;
    for (auto& h : hypothesisBits_) {
      if (!h.init || h.scBank != int(sel->second.value) || h.address < 0x1f205e04u || h.address >= 0x1f206000u) continue;
      if (!(a <= h.address && uint64_t(a) + n > h.address)) continue;
      auto& b = bytes_[initKey(h.address, h.scBank)];
      if ((b.known & h.mask) == h.mask) continue;
      b.value = uint8_t((b.value & ~h.mask) | h.value);
      b.known |= h.mask;
    }
  }
  uint32_t initKey(uint32_t address, int scBank) const {
    if (scBank >= 0 && address >= 0x1f205e04u && address < 0x1f206000u) return 0x81000000u + (uint32_t(scBank) << 10) + address - 0x1f205e00u;
    return storageKey(address);
  }
  void reapplyInitHypotheses() {
    for (auto& h : hypothesisBits_) {
      if (!h.init || (h.scBank >= 0 && h.address >= 0x1f205e04u && h.address < 0x1f206000u)) continue;
      auto& b = bytes_[initKey(h.address, h.scBank)];
      if ((b.known & h.mask) == h.mask) continue;
      b.value = uint8_t((b.value & ~h.mask) | h.value);
      b.known |= h.mask;
    }
  }
  uint64_t avdNoiseReads() const { return avdNoiseReads_; }
  uint64_t avdHtotalReads() const { return avdHtotalReads_; }
  const std::string& guardedStretchDetail() const { return guardedStretchDetail_; }
  uint64_t vifCrLockReads() const { return vifCrLockReads_; }
  void configureDiagnosticUsbUnpoweredDplus(unsigned dplus) { diagnosticUsbUnpoweredDplus_ = int(dplus & 1); }
  // DIAGNOSTIC: a stored register bit whose value is, by construction, the original unknown bit again.
  void forgetBits(uint32_t a, uint8_t mask) { bytes_[storageKey(a)].known &= uint8_t(~mask); }
  std::function<bool(uint32_t, size_t, uint16_t)> dramTest;
  std::function<std::vector<uint8_t>(uint32_t,size_t)> dramRead;
  std::function<void(uint32_t,std::span<const uint8_t>)> dramWrite;
  std::function<bool(uint32_t,size_t)> dramWritable;
  std::function<bool()> executionStopped;
  std::optional<uint64_t> gopCachedEdge_;
  uint64_t gopEdgeValidUntil_ = 0;
  bool gopUpdatePending() const { return gopUpdate_.pending(); }
  uint64_t gopEdgeValidUntil() const { return gopEdgeValidUntil_; }
  bool gopAckDirty() const { return gopAckDirty_; }
  bool tryFastRead3ffc(uint64_t tick, uint32_t& out, uint32_t& outKnown) {
    if (tick >= writeLogFrom || hasHyp3ffc_) return false;
    if (exploratoryGopVsyncLatch && ((gopUpdate_.pending() && tick >= gopEdgeValidUntil_) || gopAckDirty_)) advanceGopUpdate(tick);
    if (!p3ffc_) { auto it = bytes_.find(0x1f203ffcu); if (it != bytes_.end()) p3ffc_ = &it->second; }
    if (!p3ffd_) { auto it = bytes_.find(0x1f203ffdu); if (it != bytes_.end()) p3ffd_ = &it->second; }
    uint8_t k0 = p3ffc_ ? p3ffc_->known : 0;
    uint8_t k1 = p3ffd_ ? p3ffd_->known : 0;
    uint8_t v0 = p3ffc_ ? p3ffc_->value : 0xa5;
    uint8_t v1 = p3ffd_ ? p3ffd_->value : 0xa5;
    outKnown = uint32_t(k0) | (uint32_t(k1) << 8);
    out = uint32_t(v0) | (uint32_t(v1) << 8);
    return true;
  }
  uint32_t read(uint32_t a, unsigned size, uint32_t pc, uint32_t mask, uint64_t tick);
  void write(uint32_t a, unsigned size, uint32_t value, uint32_t pc, uint32_t mask, uint64_t tick);
  static uint32_t crcMsb(const std::vector<uint8_t> &data, uint32_t polynomial, uint32_t seed);
};
} // namespace manta
