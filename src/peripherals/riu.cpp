#include <map>
#include <cstdlib>
#include <algorithm>
#include "peripherals/riu.hpp"
#include "peripherals/dvbt_registers.hpp"
#include "video/ge_stretch_request.hpp"
#include "video/ge_uniform_stretch.hpp"
#include "video/ge_i2_glyph.hpp"
#include "video/ge_line.hpp"
#include "video/ge_blend_copy.hpp"
#include <optional>
#include <array>
#include <stdexcept>
#include "storage/sha256.hpp"
namespace manta {
void Riu::updateVifZeroInput(uint64_t tick){
  if(!vifZeroInput_.enabled())return;
  VifZeroInput::Configuration config;
  for(unsigned i=0;i<config.size();++i){
    auto address=VifZeroInput::configuration[i];
    config[i]={uint8_t(get(address,1)),uint8_t(knownBits(address,1))};
  }
  auto before=vifZeroInput_.settlements();vifZeroInput_.update(config,tick);
  if(before!=vifZeroInput_.settlements())event("exploratory_vif_zero_input_settled",0x1f224644,1,0,
    "HYPOTHESIS: ideal noiseless zero-energy post-ADC input; positive AGC reference drives PGA2 to guest-programmed maximum after explicit virtual-cycle interval; VGA/lock remain invalid, NOT measured disconnected-antenna behavior");
}
VdByte Riu::pmRead(uint16_t address){
  auto physical=0x1f000000u+(uint32_t(address&~1u)<<1)+(address&1u);
  VdByte v{uint8_t(get(physical,1)),uint8_t(knownBits(physical,1)),address};
  if(address==0x0ec2 && pmPowerGood_.configured()){
    const auto input=pmPowerGood_.sample();
    v.value=uint8_t((v.value&~7u)|(input.value&7));v.known|=7;
    event("exploratory_pm_power_good",physical,1,v.value,
      "EXPLORATORY aggregate external power-good input; related boot.S CheckPowerGood predicate, individual MSD309 detector wiring unverified; upper bits stay invalid");
  }
  if(address==0x0e6f && !pmPowerReasonWritten_ && pmBoot_.cause())v.value=*pmBoot_.cause();
  if(pmXdataStorage)for(const auto& h:hypothesisBits_)   // explicit --exploratory-mmio-bits hypotheses also decide the bits they name for PM51 reads
    if(h.address==physical && hypothesisApplies(h)){v.value=uint8_t((v.value&~h.mask)|h.value);v.known|=h.mask;}
  if(pmXdataStorage && v.known!=255){
    // EXPLORATORY zero-unknown hypothesis (same as the MIPS-side blanket rule for unverified images): never-defined PM register bits read as 0.
    v.value=uint8_t(v.value&v.known);v.known=255;
    event("pm51_zero_unknown_read",physical,1,v.value,"HYPOTHESIS (diagnostic): undefined PM register bits read as 0; not a measurement");
    return v;
  }
  event("pm51_riu_read",physical,1,v.value,"original PM XDATA="+std::to_string(address)+
    " PC="+std::to_string(pm51_.cpu().pc())+" shared MIPS RIU backing; known="+std::to_string(v.known)+"; invalid bits are not status responses");
  return v;
}
bool Riu::pmWrite(uint16_t address,VdByte value){
  if(value.known!=255 && value.origin!=address)
    throw VdHardwareBoundary("PM unknown observation stored to foreign RIU origin");
  if(pmXdataStorage && address>=0x0e00 && address<0x8000 && address!=0x0e13 && address!=0x0e1e && address!=0x0e69 && address!=0x0e6f){
    auto physical=0x1f000000u+(uint32_t(address&~1u)<<1)+(address&1u);
    bytes_[physical]={value.value,value.known};
    event("pm51_register_storage_write",physical,1,value.value,"EXPLORATORY: original PM MOVX PC="+std::to_string(pm51_.cpu().pc())+" stored as plain shared register byte (no device behaviour); known="+std::to_string(value.known));
    return true;
  }
  if(address!=0x0e13 && address!=0x0e1e && address!=0x0e69 && address!=0x0e6f)return false;
  if(address==0x0e6f)pmPowerReasonWritten_=true;
  auto physical=0x1f000000u+(uint32_t(address&~1u)<<1)+(address&1u);
  // UART RX enable/select are corroborated by related pad tables. Other
  // fields of this register are not promoted to known configuration.
  auto known=address==0x0e13?uint8_t(value.known&0x18):value.known;
  bytes_[physical]={value.value,known};
  event(address==0x0e13?"pm51_uart_config_write":address==0x0e1e?"pm51_gpio_direction_write":"pm51_marker_write",physical,1,value.value,"original PM MOVX PC="+std::to_string(pm51_.cpu().pc())+
    " updates shared byte; known="+std::to_string(value.known)+"; no host-generated marker");
  return true;
}
void Riu::advancePm(uint64_t tick){
  if(!exploratoryPm51_)return;
  if(!pmCallbacksInstalled_){
    pmCallbacksInstalled_=true;   // also after a save-state restore of a started PM51 (the callbacks are not part of the saved state)
    pm51_.event=[this](const auto& k,auto a,auto n,auto v,const auto& d){event(k,a,n,v,d);};
    pm51_.sharedRead=[this](uint16_t a){return pmRead(a);};
    pm51_.sharedWrite=[this](uint16_t a,VdByte v){return pmWrite(a,v);};
    pm51_.extendedWrite=[this](uint8_t page,uint16_t a,VdByte v){
      // Original pre-C startup sets the non-PM UART RX gate. Related T4
      // chip_setup.c writes BF203C04 |= 0400; it also notes this field may
      // be removed on T4. Retain only that configuration bit, no RX/IRQ.
      if(!pm51_.cpu().candidateR8051Uart || page!=0x10 || a!=0x1e03 || v.known!=255 || (v.value&~4u))return false;
      bytes_[0x1f203c05]={v.value,4};
      event("pm51_uart_rx_gate_write",0x1f203c05,1,v.value,
        "original PM page10 MOVX; candidate UART RX enable bit10 of word BF203C04, no input/IRQ or readiness generated; T4 implementation uncertain");
      return true;
    };
    pm51_.executionStopped=[this]{return executionStopped && executionStopped();};
    pm51_.codeSourceValid=[this](uint16_t a,uint8_t v){
      if(!flashRead)throw VdHardwareBoundary("PM CODE view has no shared SPI backing");
      auto bytes=flashRead(0x10000u+a,1);return bytes.size()==1 && bytes[0]==v;
    };
  }
  if(!pm51_.started())pm51_.start(pmCode_);
  pm51_.advance(tick);
}
void Riu::bindVdCallbacks(){
  vdMcuCpu_.deferSfr8eWrite=deferVdSfr8eWrite;
  vdMcuCpu_.deferResetKeyWrites=deferVdResetKeyWrites;
  vdMcuCpu_.coreDiagnostic=[this](int code){event("vd_core_diagnostic",0,0,unsigned(code),"upstream ISR register-preservation warning; not a guest CPU exception");};
  vdMcuCpu_.deferredResetKey=[this](uint16_t address,uint8_t value){
    event("deferred_vd_reset_key_write",address,1,value,
      "EXPLORATORY original AA/55/AA/55 XDATA sequence; write effect unmodeled, no ready response generated");
  };
  vdMcuCpu_.deferredSfr8e=[this](uint8_t value){
    event("deferred_vd_sfr8e_write",0x8e,1,value,
      "EXPLORATORY write-effect deferral only; original instruction executes; identity/clock/memory-mode effects unresolved; read remains forbidden, no peripheral response generated");
  };
  vdMcuCpu_.instruction=[this](uint16_t pc,uint8_t opcode,const std::string& text){
    if(exploratoryVdSharedRun && !vdVisited_.insert(pc).second)return;
    event("vd_mcu_instruction",pc,1,opcode,"original uploaded MCU instruction attempt: "+text+"; standard 8052 reset/RAM experiment, bounded synchronous startup burst");
  };
  // The shared-run logger emits each PC only once. Avoid formatting discarded
  // disassembly on every idle-loop iteration; all CPU/validity work still runs.
  vdMcuCpu_.instructionTextAt=[this](uint16_t pc){return !exploratoryVdSharedRun || !vdVisited_.contains(pc);};
  vdMcuCpu_.external=[this](uint16_t address,bool write,uint8_t value){
    event("vd_mcu_blocked_xdata",address,1,value,
      std::string(write?"write":"read")+" from original VD MCU; MCU PC="+std::to_string(vdMcuCpu_.pc())+"; MStar XDATA-to-RIU/private-memory mapping unverified, no byte fabricated");
  };
  vdMcuCpu_.specialRegister=[this](uint8_t address,bool write,uint8_t value){
    event("vd_mcu_blocked_sfr",address,1,value,
      std::string(write?"write":"read")+" from original VD MCU; MCU PC="+std::to_string(vdMcuCpu_.pc())+"; nonstandard MStar SFR definition unresolved");
  };
  if(exploratoryVdSharedRun){
    vdMcuCpu_.busRead=[this](uint16_t address){return vdRead(address);};
    vdMcuCpu_.busWrite=[this](uint16_t address,VdByte v){return vdWrite(address,v);};
    vdMcuCpu_.standardInterrupts=true;
  }else{vdMcuCpu_.busRead={};vdMcuCpu_.busWrite={};}
}
std::optional<VdByte> Riu::vdRead(uint16_t address){
  auto observed=[&](VdByte v){
    if(exploratoryDvbtRegisters && v.known!=255){
      const VdInvalidRead now{vdMcuCpu_.pc(),address,v.origin,v.value,v.known};
      const auto same=[&](const VdInvalidRead& p){return p.pc==now.pc && p.address==now.address && p.origin==now.origin && p.value==now.value && p.known==now.known;};
      if(vdInvalidReads.empty() || !same(vdInvalidReads.back())){
        if(vdInvalidReads.size()==64)vdInvalidReads.erase(vdInvalidReads.begin());
        vdInvalidReads.push_back(now);
      }
    }
    return v;
  };
  if(address>=0x2f00 && address<0x2f20){
    auto i=uint32_t(address-0x2f00),physical=0x1f224c00+(i<<1)-(i&1);
    ++vdMailboxReads_;
    auto v=VdByte{uint8_t(get(physical,1)),uint8_t(knownBits(physical,1)),address};
    auto old=vdLastMailboxReads_.find(address);
    if(old==vdLastMailboxReads_.end() || old->second.value!=v.value || old->second.known!=v.known){
      event("vd_shared_mailbox_read",physical,1,v.value,"original MCU XDATA="+std::to_string(address)+"; same RIU bytes as MIPS, validity="+std::to_string(v.known)+"; repeated identical MCU reads counted but omitted from trace");
      vdLastMailboxReads_[address]=v;
    }
    return observed(v);
  }
  if(address==0x1b00)return observed(VdByte{vdFiqMask_.value,vdFiqMask_.known,address});
  if(address==0x2071 || address==0x2072){
    auto v=vdVersionBytes_[address-0x2071];
    if(v.known!=255)throw VdHardwareBoundary("VD MCU version byte read before original initialization");
    return VdByte{v.value,v.known,address};
  }
  if(exploratoryDvbtRegisters)if(auto physical=dvbtSharedAddress(address)){
    return observed(VdByte{uint8_t(get(*physical,1)),uint8_t(knownBits(*physical,1)),address});
  }
  if(address==0x1b10)return observed(VdByte{uint8_t(vdMcuProgram_.interruptPending?4:0),4,address});
  if(address>=0x8000 && address<0x8400){
    auto v=vdPrivateRam_[address-0x8000];
    if(v.known!=255 && !exploratoryDvbtRegisters)throw VdHardwareBoundary("VD MCU private XRAM read before original initialization");
    return observed(VdByte{v.value,v.known,address});
  }
  return {};
}
bool Riu::vdWrite(uint16_t address,VdByte v){
  // The original RPC handler copies register data through mailbox DATA and
  // back into the addressed configuration byte. Transporting INVALID data is
  // not a known hardware response: retain its mask exactly. No control/IRQ or
  // software FEC state is supplied, and unmapped transactions still stop.
  const bool registerDataCopy=exploratoryDvbtRegisters &&
    (dvbtSharedAddress(address).has_value() || (address>=0x8000 && address<0x8400) ||
     (address==0x2f03 && (dvbtSharedAddress(v.origin).has_value() || (v.origin>=0x8000 && v.origin<0x8400))));
  if(v.known!=255 && v.origin!=address && !registerDataCopy){
    if(exploratoryDvbtRegisters){
      char detail[180];std::snprintf(detail,sizeof(detail),"VD MCU unknown bits stored to foreign XDATA origin: pc=%04x target=%04x value=%02x known=%02x origin=%04x",vdMcuCpu_.pc(),address,v.value,v.known,v.origin);
      throw VdHardwareBoundary(detail);
    }
    throw VdHardwareBoundary("VD MCU unknown bits stored to foreign XDATA origin");
  }
  if((address==0x2071 || address==0x2072) && v.known==255){
    vdVersionBytes_[address-0x2071]={v.value,255};
    event("vd_firmware_version_write",address,1,v.value,
      "original MOVC at 5513/5514 publishes firmware-owned version bytes; no ready/status inference or reset default");
    return true;
  }
  if(exploratoryDvbtRegisters)if(auto physical=dvbtSharedAddress(address)){
    bytes_[*physical]={v.value,v.known};
    if(dvbtPollTimer.divider && address==0x23f0)dvbtTimerControl(v,dvbtTimerNow());
    event("exploratory_dvbt_shared_register_write",*physical,1,v.value,
      "original DVB-T MCU register write; provisional XDATA/RIU storage mapping; known="+std::to_string(v.known)+"; no reset/lock/ready response supplied");
    return true;
  }
  if(address>=0x2f00 && address<0x2f20){
    auto i=uint32_t(address-0x2f00),physical=0x1f224c00+(i<<1)-(i&1);
    bytes_[physical]={v.value,v.known};++vdMailboxWrites_;
    event("vd_shared_mailbox_write",physical,1,v.value,"original MCU XDATA="+std::to_string(address)+" writes the MIPS shared backing; validity="+std::to_string(v.known)+"; no host-generated reply");
    return true;
  }
  if(address==0x1b00){
    vdFiqMask_={v.value,v.known};
    event("vd_fiq_mask",address,1,v.value,"original MCU mask RMW; unrelated fields remain invalid, known="+std::to_string(v.known));
    if((v.known&4) && !(v.value&4) && vdMcuProgram_.interruptPending && vdMcuCpu_.running())vdMcuCpu_.requestInt0();
    return true;
  }
  if(address==0x1b08 && v.known==255){
    if(v.value&4)vdMcuProgram_.interruptPending=false;
    event("vd_fiq_clear",address,1,v.value,"original MCU ISR clears only the observed host-request bit2; no mailbox completion synthesized");
    return true;
  }
  if(address>=0x8000 && address<0x8400 && (v.known==255 || exploratoryDvbtRegisters)){
    vdPrivateRam_[address-0x8000]={v.value,v.known};
    event("vd_private_xram_write",address,1,v.value,exploratoryDvbtRegisters?
      "original MCU private data copy; source invalid bits retained, never a known hardware response":
      "original MCU initialized private data; inferred 8000..83FF span is experimental, unwritten reads stop");
    return true;
  }
  return false;
}
// EXPLORATORY audio SE DSP (docs/audio-dsp-core.md). Every rule below is a labelled hypothesis unless noted:
//  * start: the firmware's loader writes PM word 0 (the reset vector) last (established from 804FF690's upload order); the core starts there.
//  * PM 0..3FFF: the words the guest uploaded through IDMA port 0 (established). PM >= 4000: the external window, guest DRAM at
//    extBase + 3*word (established for the uploaded code by comparing the DRAM copy with the flash blob); extBase is read from the
//    firmware's own table at 806FE8B0 (the hardware register holding it is not identified).
//  * mailbox DM 7000+n <-> RIU 1F225A40+4n (low byte) / +1 (high byte); the DSP sees the 16-bit register MSB-aligned:
//    (high << 16) | (low << 8). Supported by: E3 ack (00E300 -> 2D5A = E3), F3 handshake (MIPS 2D38 = F3 -> DSP compares 00F300; the DEC DSP
//    compares its high byte at 2E3D), heartbeat 701A += 0x100.
//  * DMA channel ctl (DM 6076/607A/607E/6082 bit 5): completes at once, no data moved (the external address encoding is unresolved).
//  * IO space: writes latch, reads return the latch or 0 (counted as unknown).
void Riu::bootAudioDsp(uint64_t tick,bool restart){
  seDspBootPending_=false;
  const auto& words=audioIdma_[0].words();
  if(!words.count(0))return;
  auto d=std::make_unique<MstarDsp>();
  d->reset();
  for(const auto& [a,w]:words)if(a<0x4000)d->pm[a]=w[0]|uint32_t(w[1])<<8|uint32_t(w[2])<<16;
  uint32_t ext=0;
  if(dramRead)try{auto b=dramRead(0x006fe8b0,4);ext=b[0]|b[1]<<8|b[2]<<16|uint32_t(b[3])<<24;}catch(const std::exception&){ext=0;}
  audioDspStats.extBase=ext;
  if(ext && dramRead){
    constexpr uint32_t chunk=0x3000;   // 0x1000 words
    for(uint32_t w=0x4000;w<MstarDsp::kPmWords;w+=chunk/3){
      std::vector<uint8_t> b;
      try{b=dramRead(ext+w*3,chunk);}catch(const std::exception&){++audioDspStats.extUnreadableChunks;continue;}
      for(uint32_t k=0;k<chunk/3 && w+k<MstarDsp::kPmWords;++k)d->pm[w+k]=b[k*3]|uint32_t(b[k*3+1])<<8|uint32_t(b[k*3+2])<<16;
    }
  }
  seDspIo_.clear();
  d->ioRead=[this](unsigned a)->uint32_t{auto it=seDspIo_.find(a);if(it!=seDspIo_.end())return it->second;++audioDspStats.ioUnknownReads;return 0;};
  d->ioWrite=[this](unsigned a,uint32_t v){seDspIo_[a]=v;};
  d->dmReadHook=[this](unsigned a,uint32_t& v){
    if(a<0x7000 || a>=0x7070)return false;
    const uint32_t lo=0x1f225a40+4*(a-0x7000);
    const auto l=bytes_.find(storageKey(lo)),h=bytes_.find(storageKey(lo+1));
    const bool known=l!=bytes_.end() && h!=bytes_.end() && l->second.known==0xff && h->second.known==0xff;
    if(!known)++audioDspStats.mailboxUnknownReads;
    v=((h!=bytes_.end()?h->second.value&h->second.known:0u)<<16)|((l!=bytes_.end()?l->second.value&l->second.known:0u)<<8);
    ++audioDspStats.mailboxReads;return true;
  };
  d->dmWriteHook=[this](unsigned a,uint32_t v){
    if(a>=0x7000 && a<0x7070){
      const uint32_t lo=0x1f225a40+4*(a-0x7000);
      bytes_[storageKey(lo)]={uint8_t(v>>8),255};bytes_[storageKey(lo+1)]={uint8_t(v>>16),255};
      ++audioDspStats.mailboxWrites;
      return true;
    }
    if(a>=0x6076 && a<0x6086 && ((a-0x6076)&3)==0 && (v&0x20)){
      seDsp_->dm[a]=v&~0x20u;++audioDspStats.dmaStarts;return true;   // HYPOTHESIS: immediate completion, no data moved
    }
    return false;
  };
  seDsp_=std::move(d);seDspTick_=tick;
  ++(restart?audioDspStats.restarts:audioDspStats.boots);
  audioDspStats.lastBoot=restart?"restart from the uploaded program after a state load (DSP state is not saved)":"PM word 0 committed by the firmware's loader";
  event("exploratory_audio_dsp_start",0x1f225a00,1,uint32_t(words.size()),"EXPLORATORY: SE DSP core started at PM 0; "+audioDspStats.lastBoot);
}
void Riu::advanceAudioDsp(uint64_t tick){
  ++audioDspStats.advances;
  if(!seDspRestartChecked_){seDspRestartChecked_=true;if(!seDspBootPending_ && audioIdma_[0].words().count(0)){bootAudioDsp(tick,true);return;}}
  if(seDspBootPending_){bootAudioDsp(tick,false);return;}
  if(!seDsp_ || seDsp_->stopped){seDspTick_=tick;return;}
  if(tick<=seDspTick_)return;
  uint64_t due=(tick-seDspTick_)/audioDspDivider;
  seDspTick_+=due*audioDspDivider;
  constexpr uint64_t kMaxBurst=1u<<20;
  if(due>kMaxBurst){audioDspStats.skipped+=due-kMaxBurst;due=kMaxBurst;}
  audioDspStats.instructions+=seDsp_->run(due);
  if(seDsp_->stopped)event("exploratory_audio_dsp_stop",0x1f225a00,1,seDsp_->stopPc,"EXPLORATORY SE DSP stopped: "+seDsp_->stopReason);
}
void Riu::advanceVd(uint64_t tick){
  if(!exploratoryVdSharedRun || !vdMcuCpu_.running())return;
  // A host hold must stop instruction dispatch. Release restarts the actual
  // uploaded program and its scheduling origin; elapsed reset time is not
  // spent executing an old CPU instance.
  if(vdMcuProgram_.resetHeld()){vdTick_=tick;return;}
  try{
    while(tick-vdTick_>=vdDispatchDivider){
      if(executionStopped && executionStopped())return;
      if(vdMcuCpu_.totalInstructions()>=vdInstructionBudget)
        throw std::runtime_error("VD MCU original instruction diagnostic budget reached");
      vdTick_+=vdDispatchDivider;
      struct StepScope{bool& in;bool previous;StepScope(bool& v):in(v),previous(v){in=true;}~StepScope(){in=previous;}}scope(vdInStep_);
      vdMcuCpu_.step();
    }
  }catch(const VdHardwareBoundary& boundary){
    if(!exploratoryVdSuspendedBoundary)throw;
    vdMcuSuspended_=true;vdMcuBoundaryReason_=boundary.what();
    event("exploratory_vd_boundary_suspension",0,0,vdMcuCpu_.pc(),"scheduled original MCU stopped on unresolved hardware: "+vdMcuBoundaryReason_);
  }
}
void Riu::dvbtTimerControl(VdByte value,uint64_t tick){
  if(value.known!=255)throw VdHardwareBoundary("DVB-T timer control contains invalid bits");
  const auto low=*dvbtSharedAddress(0x23f2),high=*dvbtSharedAddress(0x23f3);
  const auto count=uint16_t(get(low,1)|(get(high,1)<<8)),known=uint16_t(knownBits(low,1)|(knownBits(high,1)<<8));
  try{dvbtPollTimer.control(value.value,count,known,tick);}
  catch(const std::exception& e){throw VdHardwareBoundary(e.what());}
  event("candidate_dvbt_timer_control",*dvbtSharedAddress(0x23f0),1,value.value,"original guest timer control; explicit uncalibrated clock divisor, no completion on reads");
}
void Riu::configureExploratoryAtvSignal(unsigned htotal,unsigned linesA,unsigned linesB,unsigned fieldSteps){
  exploratoryAtvSignal_=true;atvHTotal_=htotal;atvFieldLines_[0]=linesA;atvFieldLines_[1]=linesB;atvFieldSteps_=fieldSteps;
  avdMcuBus_.eventAckClearOnly=true;
  // Zero fixtures: reset contents of AFEC/AVD bytes the AVD program reads and the signal model has no meaning for (unknown on the TV).
  for(uint16_t x:{0x1103,0x1104,0x1105,0x1106,0x1121,0x1122,0x1123,0x1129,0x112a,0x112b,0x1135,0x1136,0x1137,0x1138,0x1139,0x113a,0x113b,
       0x1159,0x115a,0x115b,0x115c,0x11a7,0x11a8,0x11a9,0x11aa,0x1183,0x1184,0x1185,0x11db,0x11dc,0x11dd})
    if(auto p=AvdMcuBus::sharedAddress(x))put(*p,1,0);
}
std::optional<VdByte> Riu::atvSharedRead(uint32_t a)const{
  auto at=[&](uint16_t x){return AvdMcuBus::sharedAddress(x).value_or(0)==a;};
  if(at(0x11fc))return VdByte{atvEventByte_,255,0};
  const auto lines=atvFieldLines_[(atvFieldIndex_&1)];
  if(at(0x110a))return VdByte{uint8_t(lines),255,0};
  if(at(0x110b))return VdByte{uint8_t(lines>>8),255,0};
  if(at(0x113c))return VdByte{uint8_t(atvHTotal_),255,0};
  if(at(0x113d))return VdByte{uint8_t(atvHTotal_>>8),255,0};
  // EXPLORATORY: the host/MCU mailbox block 11C0..11DF reads 0 for the MCU until written (reset content unknown on the TV); the MIPS view is untouched.
  for(unsigned x=0x11c0;x<0x11e0;++x)
    if(at(uint16_t(x))){if(knownBits(a,1)!=255)return VdByte{0,255,0};break;}
  return std::nullopt;
}
void Riu::advanceAvd(uint64_t tick){
  if(!exploratoryAvdSharedRun || avdMcuSuspended_ || !avdMcuCpu_.running())return;
  if(tick<avdTick_)throw std::runtime_error("AVD virtual time moved backwards");
  // Original 80504434 HAL_AVD_VDMCU_SetFreeze programs bit0 separately
  // from program-port hold. No unknown power-on freeze value is selected:
  // begin diagnostic scheduling only after the guest explicitly unfreezes.
  if(avdMcuProgram_.held() || !(knownBits(0x1f2068c0,1)&1) || (get(0x1f2068c0,1)&1)){
    avdTick_=tick;return;
  }
  try{
    while(tick-avdTick_>=avdDispatchDivider){
      if(executionStopped && executionStopped())return;
      if(avdMcuCpu_.totalInstructions()>=avdInstructionBudget)
        throw VdHardwareBoundary("AVD original-instruction diagnostic budget reached; no hardware completion inferred");
      if(avdIdleSkip){
        // Exact fast-forward of an idle `SJMP $` (see VdMcuCpu::skipIdleLoop). Leave the diagnostic budget and the next field
        // boundary to ordinary stepping so every observable moment is reached exactly as without the skip.
        auto done=avdMcuCpu_.totalInstructions();
        auto room=avdInstructionBudget-done;
        if(atvSignalNow()){
          auto next=uint64_t(atvFieldSteps_)*(atvFieldIndex_+1);
          room=std::min<uint64_t>(room,next>done+1?next-done-1:0);
        }
        if(auto ticks=avdMcuCpu_.skipIdleLoop((tick-avdTick_)/avdDispatchDivider,room)){
          avdTick_+=ticks*avdDispatchDivider;
          if(avdMcuCpu_.instruction && orSideEffects)orSideEffects(ticks);   // every skipped instruction would have fired its (text-less) event
          continue;
        }
      }
      avdTick_+=avdDispatchDivider;avdMcuCpu_.step();
      if(atvSignalNow()&&avdMcuCpu_.totalInstructions()>=uint64_t(atvFieldSteps_)*(atvFieldIndex_+1)){++atvFieldIndex_;atvEventByte_|=1;}
    }
  }catch(const VdHardwareBoundary& boundary){
    avdMcuBoundaryReason_=boundary.what();
    if(!exploratoryAvdSuspendedBoundary)throw;
    avdMcuSuspended_=true;
    event("exploratory_avd_boundary_suspension",0,0,avdMcuCpu_.pc(),
      "scheduled original AVD stopped on unresolved input/effect: "+avdMcuBoundaryReason_);
  }
}
std::string Riu::avdSharedStateSha()const{
  auto bytes=avdMcuCpu_.stateBytes(),bus=avdMcuBus_.stateBytes();bytes.insert(bytes.end(),bus.begin(),bus.end());
  for(auto value:{avdTick_,avdDispatchDivider,avdInstructionBudget})for(unsigned i=0;i<8;++i)bytes.push_back(uint8_t(value>>(8*i)));
  bytes.push_back(uint8_t(avdMcuSuspended_));bytes.push_back(uint8_t(avdMcuProgram_.held()));
  if(exploratoryAvdHostResetEmpty){bytes.push_back(0xec);for(unsigned i=0;i<8;++i)bytes.push_back(uint8_t(avdHostRequestLatchResets>>(8*i)));}
  return sha256(bytes);
}
std::string Riu::tspCoreStateSha()const{
  auto bytes=tspCpu_.stateBytes(),qmem=tspDownload_.stateBytes();bytes.insert(bytes.end(),qmem.begin(),qmem.end());
  for(unsigned i=0;i<8;++i)bytes.push_back(uint8_t(tspCpuTick_>>(i*8)));
  return sha256(bytes);
}
void Riu::configureExploratoryTspCpu(){
  exploratoryTspCpu_=true;
  // Nearby register definitions agree with the original ORed mask bits, but
  // unprogrammed Titania4 reset fields and reset PC remain explicit fixtures.
  for(auto address:{0x1f202b88u,0x1f202b8cu,0x1f202b90u,0x1f202b94u,
       0x1f202b98u,0x1f202b9cu,0x1f202ba0u,0x1f202ba4u})put(address,2,0);
  bytes_[0x1f202be9]={0x85,0x30}; // Only instruction/data endian bits (LE).
  tspCpu_.read=[this](uint32_t a,unsigned n,bool f){return tspCpuRead(a,n,f);};
  tspCpu_.write=[this](uint32_t a,unsigned n,OrWord v){tspCpuWrite(a,n,v);};
  tspCpu_.trace=[this](uint32_t pc,uint32_t word){
    // This is only first-visit logging metadata, never an instruction/data
    // cache. Every original instruction still fetches and executes normally.
    bool fresh;
    if(pc<0x4000 && !(pc&3)){
      auto index=pc>>2;fresh=!orVisitedQmem_[index];
      if(fresh){orVisitedQmem_.set(index);orVisited_.insert(pc);}
    }else fresh=orVisited_.insert(pc).second;
    if(!orFirstVisits_ || fresh)event("or1k_instruction",pc,4,word,orFirstVisits_?
      "original auxiliary instruction; first visit per PC trace; total execution and immutable-word comparisons counted separately":
      "original TSP QMEM instruction; deterministic auxiliary dispatch");
  };
}
OrWord Riu::tspRawWord(uint32_t address)const{
  OrWord result{0,0,address};
  // Lanes of an ordinary filter-table word are consecutive keys (tspPayloadKey's generic case); only the split words remap per lane.
  const uint32_t k0=tspPayloadKey(address<<1,0);const bool linear=k0>=0x83000000u;
  for(unsigned i=0;i<4;++i){const RiuByte* b=bytes_.findPtr(linear?k0+i:tspPayloadKey(address<<1,i));
    if(b){result.value|=uint32_t(b->value)<<(8*i);result.known|=uint32_t(b->known)<<(8*i);}}
  return result;
}
void Riu::bindTspTransport(){
  tspTransport.regRead=[this](uint32_t a){return tspRawWord(a);};
  tspTransport.regWrite=[this](uint32_t a,uint32_t value){for(unsigned i=0;i<4;++i)bytes_[tspPayloadKey(a<<1,i)]={uint8_t(value>>(8*i)),255};};
  tspTransport.memoryWritable=[this](uint32_t a,size_t n){return dramWritable && dramWritable(a,n);};
  tspTransport.memoryWrite=[this](uint32_t a,std::span<const uint8_t> bytes){dramWrite(a,bytes);};
}
void Riu::feedTspTransport(uint64_t tick){
  if(!candidateTspPackets)return;
  int station=-1;
  if(dvbtRf.reception(dtvTunedMHz(),dtvTunedBandwidthMHz()).value_or(false))
    for(size_t i=0;i<dvbtRf.stations.size();++i)if(std::abs(dtvTunedMHz()-dvbtRf.stations[i].mhz)<=1.0/12.0){station=int(i);break;}
  const auto bytes=station<0?std::span<const uint8_t>{}:std::span<const uint8_t>(dvbtRf.stations[station].transport);
  const bool delivered=tspTransport.packetCycles?tspTransport.clockedSupply(station,bytes,tick):tspTransport.supply(station,bytes);
  if(delivered){
    // A newly arrived external packet invalidates the idle proof. Device
    // writes below are also excluded from storage-only loop proofs.
    orProbeStop();orIdle_.valid=false;orProbeCooldown_=64;
    event("tsp_transport_packet",0x210200,188,uint32_t(tspTransport.delivered()),"candidate unpaced post-FEC pin input; actual transport bytes, original PID routing; no FEC software state or service supplied");
  }
}
void Riu::advanceTsp(uint64_t tick){
  if(!exploratoryTspCpu_ || !tspCpu_.running())return;
  if(candidateTspPackets)feedTspTransport(tspCpuTick_);
  if(tick-tspCpuTick_<orDivider_)return;
  // During this deterministic burst MIPS is suspended in its bus callback.
  // OR writes reach QMEM or internal storage, not these controller registers.
  // Snapshot mapping metadata only; actual code/data bytes remain live.
  for(unsigned i=0;i<2;++i){
    auto base=i?0x1f202b98u:0x1f202b88u,mask=i?0x1f202ba0u:0x1f202b90u;
    auto& map=tspBurstMapping_[i];
    map.known=knownBits(base,2)==0xffff && knownBits(base+4,2)==0xffff &&
      knownBits(mask,2)==0xffff && knownBits(mask+4,2)==0xffff;
    map.base=get(base,2)|(get(base+4,2)<<16);map.mask=get(mask,2)|(get(mask+4,2)<<16);
  }
  tspBurstMappingActive_=true;
  struct Scope{Riu& r;~Scope(){r.tspBurstMappingActive_=false;r.orProbeStop();}}scope{*this};
  // One auxiliary dispatch per MIPS dispatch is provisional, not a measured
  // frequency. Scheduling uses the same monotonically increasing guest tick.
  while(tick-tspCpuTick_>=orDivider_){
    if(executionStopped && executionStopped())return;
    if(!dtvDemodModel && tspCpu_.instructions()>=orBudget_)throw std::runtime_error("OpenRISC diagnostic dispatch budget reached; no hardware timeout or successful boot inferred");   // no diagnostic budget in the exploratory DTV mode
    if(candidateTspPackets && tspTransport.packetCycles && ((tspTransport.hasStation() && tspTransport.nextPacketTick<=tspCpuTick_) || tspTransport.pendingReplica()))feedTspTransport(tspCpuTick_);
    const auto deadline=candidateTspPackets && tspTransport.packetCycles && tspTransport.hasStation()?std::min(tick,tspTransport.nextPacketTick):tick;
    if(orIdleSkip){
      if(orIdle_.valid){
        if(tspCpu_.pc()==orIdle_.head && orTryFastForward(deadline))continue;
      }else if(!orProbe_.on){
        if(orProbeCooldown_)--orProbeCooldown_;else orProbeStart();
      }
    }
    tspCpuTick_+=orDivider_;tspCpu_.step();
    if(orProbe_.on)orProbeAfterStep();
  }
}
void Riu::orProbeWindow(){
  orProbe_.state=tspCpu_.arch();orProbe_.deps.clear();orProbe_.written.clear();orProbe_.steps=0;orProbe_.dirty=false;
  orProbe_.reads0=tspCpuReads_;orProbe_.writes0=tspCpuWrites_;orProbe_.original0=orOriginalWords_;orProbe_.modified0=orModifiedWords_;
  orProbe_.obs0=orObserve?orObserve():OrObs{};
  orEventCalls_=0;
}
void Riu::orProbeStart(){
  if(!tspCpu_.running())return;
  orProbe_.on=true;orProbe_.head=tspCpu_.pc();orProbe_.total=0;orProbe_.candidate.reset();
  orProbeWindow();
  // Count the events one iteration emits by interposing on the sink for the duration of the probe.
  if(event){
    orSavedEvent_=event;
    event=[this](EvText k,uint32_t a,unsigned n,uint32_t v,EvText d){++orEventCalls_;orSavedEvent_(k,a,n,v,d);};
  }
}
void Riu::orProbeStop(){
  if(orSavedEvent_){event=std::move(orSavedEvent_);orSavedEvent_=nullptr;}
  orProbe_.on=false;orProbe_.deps.clear();orProbe_.candidate.reset();
}
void Riu::orProbeAfterStep(){
  ++orProbe_.steps;++orProbe_.total;
  if(tspCpu_.pc()==orProbe_.head){
    const bool sameState=tspCpu_.sameArch(orProbe_.state);
    bool fixed=sameState&&!orProbe_.dirty;
    if(fixed&&!orRestored(orProbe_.written)){fixed=false;}   // net memory effect of the iteration must be none
    const OrObs now=orObserve?orObserve():OrObs{};
    if(fixed&&now.epoch!=orProbe_.obs0.epoch){fixed=false;}   // the iteration changed log-filter memory
    if(fixed){
      std::vector<OrDep> unique;
      for(const auto& d:orProbe_.deps){
        bool seen=false;
        for(const auto& u:unique)if(u.address==d.address&&u.width==d.width&&u.fetch==d.fetch&&u.kind==d.kind){seen=true;break;}
        if(!seen)unique.push_back(d);
      }
      OrStats st;
      st.period=orProbe_.steps;st.events=orEventCalls_;
      st.dReads=tspCpuReads_-orProbe_.reads0;st.dWrites=tspCpuWrites_-orProbe_.writes0;
      st.dOriginal=orOriginalWords_-orProbe_.original0;st.dModified=orModifiedWords_-orProbe_.modified0;
      st.obs={now.qmem-orProbe_.obs0.qmem,now.idle-orProbe_.obs0.idle,now.stored-orProbe_.obs0.stored,0};st.deps=unique.size()|(orProbe_.written.size()<<20);
      // Two consecutive iterations with identical effects: the steady state, not a transient.
      if(orProbe_.candidate&&*orProbe_.candidate==st){
        orIdle_.valid=true;orIdle_.head=orProbe_.head;orIdle_.stats=st;
        orIdle_.state=std::move(orProbe_.state);orIdle_.deps=std::move(unique);orIdle_.written=std::move(orProbe_.written);
        orProbeStop();return;
      }
      orProbe_.candidate=st;
    }else{
      orProbe_.candidate.reset();
    }
    orProbeWindow();
  }
  if(orProbe_.steps>2048 || orProbe_.total>8192){orProbeStop();orProbeCooldown_=8192;}
}
bool Riu::orDepHolds(const OrDep& d){
  orPeek_=true;
  struct Reset{bool& f;~Reset(){f=false;}}reset{orPeek_};
  try{uint8_t kind=0xff;auto v=tspCpuReadImpl(d.address,d.width,d.fetch,&kind);return kind==d.kind&&v==d.value;}
  catch(...){return false;}
}
bool Riu::orTryFastForward(uint64_t tick){
  const auto& st=orIdle_.stats;
  const uint64_t period=st.period,available=(tick-tspCpuTick_)/orDivider_;
  if(available<period)return false;
  uint64_t iterations=available/period;
  const uint64_t retired=tspCpu_.instructions();
  if(dtvDemodModel){}else if(orBudget_>retired)iterations=std::min(iterations,(orBudget_-retired)/period);else iterations=0;
  if(!iterations)return false;
  bool ok=tspCpu_.sameArch(orIdle_.state);
  for(size_t i=0;ok&&i<orIdle_.deps.size();++i)ok=orDepHolds(orIdle_.deps[i]);
  if(ok)ok=orRestored(orIdle_.written);   // every byte the loop writes still holds its window-start value
  if(!ok){orIdle_.valid=false;orIdle_.deps.clear();orIdle_.written.clear();orProbeCooldown_=64;return false;}
  // The skipped iterations would have left every architectural and storage state unchanged; only the
  // retired-instruction/tick/diagnostic counters and the emitted-event count advance.
  tspCpu_.credit(iterations*period);tspCpuTick_+=iterations*period*orDivider_;
  tspCpuReads_+=iterations*st.dReads;tspCpuWrites_+=iterations*st.dWrites;
  orOriginalWords_+=iterations*st.dOriginal;orModifiedWords_+=iterations*st.dModified;
  if(orSideEffects)orSideEffects(iterations*st.events);
  if(orObserveCredit)orObserveCredit(st.obs,iterations);
  return true;
}
OrWord Riu::tspCpuRead(uint32_t a,unsigned n,bool fetch){
  uint8_t kind=0;
  auto v=tspCpuReadImpl(a,n,fetch,&kind);
  if(dtvDemodModel && !fetch){   // EXPLORATORY DTV mode: unknown TSP-CPU input bits read as 0 (same hypothesis as the live MIPS reads)
    const uint32_t all=n==4?0xffffffffu:(1u<<(n*8))-1;
    if((v.known&all)!=all){v.value&=v.known;v.known|=all;}
  }
  if(orProbe_.on){
    // Bytes this window already wrote are produced inside the loop; everything else is an external input.
    bool internal=false;
    if(!orProbe_.written.empty()){
      static thread_local std::vector<OrTgt> t;t.clear();orReadTargets(a,n,kind,t);   // reused scratch (no allocation per probed read)
      size_t hit=0;for(const auto& x:t)if(orHasTarget(orProbe_.written,x))++hit;
      if(hit&&hit==t.size())internal=true;
      else if(hit)orProbe_.dirty=true;   // partially self-produced: not provable
    }
    if(!internal)orProbe_.deps.push_back({a,n,fetch,kind,v});
  }
  return v;
}
OrWord Riu::tspCpuReadImpl(uint32_t a,unsigned n,bool fetch,uint8_t* kindOut){
  uint32_t base=fetch?0x1f202b88:0x1f202b98,mask=fetch?0x1f202b90:0x1f202ba0;
  const auto& cached=tspBurstMapping_[fetch?0:1];
  bool known=tspBurstMappingActive_?cached.known:
    knownBits(base,2)==0xffff && knownBits(base+4,2)==0xffff && knownBits(mask,2)==0xffff && knownBits(mask+4,2)==0xffff;
  if(!known)
    throw std::runtime_error("OpenRISC QMEM mapping contains unknown bits");
  auto combine=[&](uint32_t p){return get(p,2)|(get(p+4,2)<<16);};
  auto baseValue=tspBurstMappingActive_?cached.base:combine(base),maskValue=tspBurstMappingActive_?cached.mask:combine(mask);
  if((a&maskValue)==baseValue){
    auto offset=a&0x3fff;if(offset+n>0x4000)throw std::runtime_error("OpenRISC QMEM boundary crossing");
    uint32_t value=0;bool original4=false;
    if(n==4 && tspDownload_.word(offset,value,original4)){
      if(fetch&&!orPeek_){if(original4)++orOriginalWords_;else ++orModifiedWords_;}
    }else{
      for(unsigned i=0;i<n;++i)value|=uint32_t(tspDownload_.byte(offset+i))<<(i*8);
      if(fetch&&!orPeek_){bool original=true;for(unsigned i=0;i<n;++i){auto b=tspDownload_.originalByte(offset+i);if(!b||*b!=uint8_t(value>>(i*8)))original=false;}
        if(original)++orOriginalWords_;else ++orModifiedWords_;}
    }
    if(!fetch&&!orPeek_)++tspCpuReads_;
    if(kindOut)*kindOut=0;
    return {value,0xffffffffu,{}};
  }
  if(fetch)throw std::runtime_error("OpenRISC instruction fetch outside configured QMEM unsupported");
  if(!orPeek_)++tspCpuReads_;
  if(candidateTspPackets && n==4)if(auto live=tspTransport.read(a)){
    if(kindOut)*kindOut=3;
    if(!orPeek_)event("tsp_packet_register_read",a,n,live->value,"candidate live packet window/DMA status; unknown bits retained");
    return *live;
  }
  // These aliases are corroborated by both original command handlers: MIPS
  // Alive issues 01000000 at B00; OR main sets global=210200, dispatches +130,
  // responds at +13c, and clears +130. MIPS reads response from C00.
  if((a==0x210330 || a==0x21033c) && n==4){
    uint32_t p=a==0x210330?0x1f202b00:0x1f202c00;
    OrWord v{get(p,2)|(get(p+4,2)<<16),knownBits(p,2)|(knownBits(p+4,2)<<16),a};
    if(kindOut)*kindOut=1;
    if(!orPeek_)event("or1k_register_read",a,n,v.value,"shared TSP register storage; unknown reset bits retain origin");return v;
  }
  if(a>=0x210000 && a<0x218000 && n==4 && !(a&3)){
    const OrWord v=tspRawWord(a);
    if(kindOut)*kindOut=2;
    if(!orPeek_)event("or1k_internal_read",a,n,v.value,"internal register aperture shared with MIPS indirect address<<1 transport; undefined reset bits remain invalid");return v;
  }
  throw std::runtime_error("OpenRISC data bus address unsupported");
}
bool Riu::tspStoredWordKnown(uint32_t a)const{
  return tspStoredWordKnownMask(a)==0xffffffffu;
}
uint32_t Riu::tspStoredWordKnownMask(uint32_t a)const{
  // Only the generic storage-backed internal aperture, not live device reads
  // or mailbox aliases. Match the provenance used by tspCpuRead above.
  if(a<0x210000 || a>=0x218000 || (a&3) || a==0x210330 || a==0x21033c)return 0;
  uint32_t mask=0;
  for(unsigned i=0;i<4;++i){
    auto it=bytes_.find(tspPayloadKey(a<<1,i));
    if(it!=bytes_.end())mask|=uint32_t(it->second.known)<<(8*i);
  }
  return mask;
}
bool Riu::orCurrent(OrTgt& t) const {
  if(t.space==0){
    try{t.value=tspDownload_.byte(t.key);t.present=true;t.known=0xff;return true;}
    catch(...){return false;}
  }
  auto it=bytes_.find(t.key);
  if(it==bytes_.end()){t.present=false;t.value=0;t.known=0;}
  else{t.present=true;t.value=it->second.value;t.known=it->second.known;}
  return true;
}
bool Riu::orWriteTargets(uint32_t a,unsigned n,const OrWord& v,std::vector<OrTgt>& out) const {
  // Byte targets of the three store paths of tspCpuWriteImpl. False for anything unexpected, so the
  // idle-loop proof is never granted on a path this mirror does not understand.
  try{
    if(candidateTspPackets && tspTransport.ownsWrite(a))return false;
    auto dbase=tspBurstMappingActive_?tspBurstMapping_[1].base:get(0x1f202b98,2)|(get(0x1f202b9c,2)<<16);
    auto dmask=tspBurstMappingActive_?tspBurstMapping_[1].mask:get(0x1f202ba0,2)|(get(0x1f202ba4,2)<<16);
    uint32_t wanted=n==4?0xffffffffu:(1u<<(n*8))-1;
    if((a&dmask)==dbase){
      if((v.known&wanted)!=wanted)return false;
      for(unsigned i=0;i<n;++i)out.push_back({0,(a&0x3fff)+i});
      return true;
    }
    if((a==0x210330 || a==0x21033c) && n==4){
      if(v.known!=0xffffffffu && v.origin!=a)return false;
      uint32_t p=a==0x210330?0x1f202b00:0x1f202c00;
      for(unsigned i=0;i<4;++i)out.push_back({1,p+(i>=2?4:0)+(i&1)});
      return true;
    }
    if(a>=0x210000 && a<0x218000 && n==4 && !(a&3)){
      if(v.known!=0xffffffffu && v.origin!=a)return false;
      for(unsigned i=0;i<4;++i)out.push_back({1,tspPayloadKey(a<<1,i)});
      return true;
    }
  }catch(...){}
  return false;
}
void Riu::orReadTargets(uint32_t a,unsigned n,uint8_t kind,std::vector<OrTgt>& out) const {
  if(kind==3)return; // live packet observations are external dependencies, never storage produced by the loop
  try{
    if(kind==0){for(unsigned i=0;i<n;++i)out.push_back({0,(a&0x3fff)+i});}
    else if(kind==1){uint32_t p=a==0x210330?0x1f202b00:0x1f202c00;for(unsigned i=0;i<4;++i)out.push_back({1,p+(i>=2?4:0)+(i&1)});}
    else{for(unsigned i=0;i<4;++i)out.push_back({1,tspPayloadKey(a<<1,i)});}
  }catch(...){}
}
bool Riu::orRestored(const std::vector<OrTgt>& written) const {
  for(const auto& w:written){
    OrTgt c{w.space,w.key};
    if(!orCurrent(c))return false;
    if(c.present!=w.present||c.value!=w.value||c.known!=w.known)return false;
  }
  return true;
}
void Riu::tspCpuWrite(uint32_t a,unsigned n,OrWord v){
  if(orProbe_.on&&!orProbe_.dirty){
    static thread_local std::vector<OrTgt> t;t.clear();   // reused scratch
    if(!orWriteTargets(a,n,v,t))orProbe_.dirty=true;
    else for(auto& x:t){
      if(orHasTarget(orProbe_.written,x))continue;
      if(!orCurrent(x)){orProbe_.dirty=true;break;}
      orProbe_.written.push_back(x);   // first write wins: the value the byte had when this window began
    }
  }
  tspCpuWriteImpl(a,n,v);
}
void Riu::tspCpuWriteImpl(uint32_t a,unsigned n,OrWord v){
  ++tspCpuWrites_;
  auto dbase=tspBurstMappingActive_?tspBurstMapping_[1].base:get(0x1f202b98,2)|(get(0x1f202b9c,2)<<16);
  auto dmask=tspBurstMappingActive_?tspBurstMapping_[1].mask:get(0x1f202ba0,2)|(get(0x1f202ba4,2)<<16);
  uint32_t wanted=n==4?0xffffffffu:(1u<<(n*8))-1;
  if((a&dmask)==dbase){
    if((v.known&wanted)!=wanted){
      if(!dtvDemodModel)throw std::runtime_error("OpenRISC unknown bits stored in QMEM unsupported");
      v.value&=v.known;   // EXPLORATORY DTV mode: same zero-unknown hypothesis as the live MIPS reads; not a measurement
    }
    for(unsigned i=0;i<n;++i)tspDownload_.byte((a&0x3fff)+i,uint8_t(v.value>>(i*8)));
    event("or1k_qmem_write",a,n,v.value,"original auxiliary instruction writes the shared downloaded QMEM backing");return;
  }
  if(candidateTspPackets && n==4 && tspTransport.write(a,v)){
    event("tsp_packet_register_write",a,n,v.value,"original TSP instruction controls candidate packet window/actual section DMA");return;
  }
  if((a==0x210330 || a==0x21033c) && n==4){
    if(v.known!=0xffffffffu && v.origin!=a)throw std::runtime_error("OpenRISC unknown foreign register write");
    uint32_t p=a==0x210330?0x1f202b00:0x1f202c00;
    for(unsigned i=0;i<4;++i)bytes_[p+(i>=2?4:0)+(i&1)]={uint8_t(v.value>>(i*8)),uint8_t(v.known>>(i*8))};
    event("or1k_register_write",a,n,v.value,"original auxiliary instruction writes shared TSP register backing; validity preserved");return;
  }
  if(a>=0x210000 && a<0x218000 && n==4 && !(a&3)){
    if(v.known!=0xffffffffu && v.origin!=a)throw std::runtime_error("OpenRISC unknown foreign internal register write");
    for(unsigned i=0;i<4;++i)bytes_[tspPayloadKey(a<<1,i)]={uint8_t(v.value>>(i*8)),uint8_t(v.known>>(i*8))};
    event("or1k_internal_write",a,n,v.value,"original auxiliary write to shared internal register storage; no unknown side-effect completion claimed");return;
  }
  throw std::runtime_error("OpenRISC store address unsupported");
}
uint32_t Riu::tspPayloadKey(uint32_t target,unsigned lane)const {
  if(target<0x00420000 || target>=0x00430000 || (target&7) || lane>=4)
    throw std::runtime_error("TSP indirect target outside corroborated aligned filter-register aperture");
  if(target==0x420660 || target==0x420678){
    uint32_t base=target==0x420660?0x1f202b00:0x1f202c00;
    return base+(lane>=2?4:0)+(lane&1);
  }
  if(candidateTspPackets && (target==0x420658 || target==0x4261b8)){
    // Original TSP2C8 selects HK21032C or AEON2130DC. Original MIPS getters
    // 805D69D0/805D69A8 and CP A33D0/A33EC read these respective split words.
    const auto base=target==0x420658?0x1f202ae0u:0x1f202db4u;
    return base+(lane>=2?4:0)+(lane&1);
  }
  return 0x83000000u+(target-0x00420000)/2+lane;
}
uint32_t Riu::tspSelectedTarget() const {
  if(knownBits(0x1f202b24,2)!=0xffff || knownBits(0x1f202b28,2)!=0xffff)
    throw std::runtime_error("TSP indirect address contains unknown bits");
  auto encoded=get(0x1f202b24,2)|(get(0x1f202b28,2)<<16);
  if(encoded>0x7fffffffu)throw std::runtime_error("TSP indirect address shift would overflow");
  auto target=encoded<<1;
  tspPayloadKey(target,0);return target;
}
uint32_t Riu::controlByteKey(uint32_t a) const {
  if(candidateTsp) {
    if((a>=0x1f202b2c && a<0x1f202b2e) || (a>=0x1f202b30 && a<0x1f202b32))
      return tspPayloadKey(tspSelectedTarget(),a>=0x1f202b30?2+a-0x1f202b30:a-0x1f202b2c);
    if((a>=0x1f202b34 && a<0x1f202b36) || (a>=0x1f202b38 && a<0x1f202b3a)) {
      if(!tspReadTarget_)throw std::runtime_error("TSP indirect read has no completed address/command producer");
      return tspPayloadKey(*tspReadTarget_,a>=0x1f202b38?2+a-0x1f202b38:a-0x1f202b34);
    }
  }
  return storageKey(a);
}
bool Riu::beginCombRestore(uint32_t a,uint32_t unknown) {
  if(!exploratoryCombRestore || !symbolicInit || combRestore_ || !combBank() ||
      (unknown&255)!=(unknown>>8) || !unknown || unknown>0xffff ||
      knownBits(a,1)!=255) return false;
  auto off=a-0x1f206c00;
  if(off!=0x8c && off!=0xbc && off!=0x11c && off!=0x1ac && off!=0x1bc)return false;
  combRestore_=CombRestore{a,uint8_t(*combBank()),uint8_t(get(a,1)),unknown};
  event("exploratory_comb_restore_begin",a,2,unknown,
    "HYPOTHETICAL side-effect-free T4 paired write; unknown high bits stay invalid, temporary low bits quarantined until original restore");
  return true;
}
bool Riu::beginCombRestoreInvalidLow(uint32_t a,uint32_t unknown,uint32_t pcWrite,uint32_t pcRestore) {
  if(!exploratoryCombRestore || !symbolicInit || combRestore_ || !combBank() ||
      (unknown&255)!=(unknown>>8) || !unknown || unknown>0xffff) return false;
  auto off=a-0x1f206c00;
  if(off!=0xbc)return false;
  CombRestore c{a,uint8_t(*combBank()),uint8_t(get(a,1)),unknown};
  c.pcWrite=pcWrite;c.pcRestore=pcRestore;c.lowUnknown=true;
  combRestore_=c;
  event("exploratory_comb_restore_begin",a,2,unknown,
    "HYPOTHETICAL side-effect-free T4 paired write with INVALID original low byte; unknown nibble stays invalid, temporary low bits quarantined until the exact original restore");
  return true;
}
uint32_t Riu::preservedStoreKey(uint32_t a) const {
  if(combRestore_ && !combRestore_->written && a==combRestore_->address)
    return storageKey(a+1);
  return controlByteKey(a);
}
std::optional<PanelTiming> Riu::panelTiming() const {
  auto word=[&](unsigned off,unsigned mask)->std::optional<unsigned> {
    auto l=scByte(0x10,off),h=scByte(0x10,off+1);
    unsigned known=l.known | (unsigned(h.known)<<8);
    if((known&mask)!=mask) return {};
    return (l.value | (unsigned(h.value)<<8))&mask;
  };
  auto ht=word(0x30,0xfff),vt=word(0x34,0xfff);
  auto hs=word(0x10,0xfff),he=word(0x14,0xfff),vs=word(0x18,0xfff),ve=word(0x1c,0xfff);
  auto ss=word(8,0xfff),se=word(12,0xfff),inv=word(0x40,0x8000);
  if(!ht || !vt || !hs || !he || !vs || !ve || !ss || !se || !inv) return {};
  return PanelTiming{uint16_t(*ht+1),uint16_t(*vt+1),uint16_t(*hs),uint16_t(*he),uint16_t(*vs),uint16_t(*ve),uint16_t(*ss),uint16_t(*se),bool(*inv)};
}
void Riu::updateOutputTiming(uint64_t tick) {
  if(!exploratoryDisplayClock) return;
  if(auto t=panelTiming(); t && (knownBits(0x1f20174c,1)&1))
    { if(scaler_.program(*t,!(get(0x1f20174c,1)&1),tick)) {
      gopEdgeValidUntil_ = 0;
      event("exploratory_panel_timing",0x1f205e00,0,uint32_t(exploratoryDisplayClock),"HYPOTHETICAL output clock; pulse phase begins on original geometry/clock programming, never on a read");
      }
    }
  else { scaler_.invalidate(); gopEdgeValidUntil_ = 0; }
}
bool Riu::gopBankKnown() const {
  auto it = bytes_.find(0x1f203ffc);
  return it != bytes_.end() && (it->second.known & 15) == 15;
}
uint8_t Riu::gopBank() const {
  if (!gopBankKnown()) throw std::runtime_error("GOP access before bank selector is known");
  return bytes_.at(0x1f203ffc).value & 15;
}
RiuByte Riu::gopByte(unsigned bank, unsigned offset) const {
  if (bank >= 16 || offset >= 0x1fc) throw std::runtime_error("GOP bank/register out of bounds");
  auto it = bytes_.find(0x80000000u + (bank << 10) + offset);
  return it == bytes_.end() ? RiuByte{} : it->second;
}
// storageKey(uint32_t) is defined inline in riu.hpp
std::string Riu::geReg0History() const {
  std::string out="; last GE reg00 writes (pc=value):";char buffer[40];
  for(auto [p,v]:geReg0Writes){std::snprintf(buffer,sizeof buffer," %08X=%04X",p,v);out+=buffer;}
  return out;
}
std::string Riu::geRegisterFile() const {
  std::string out;
  char buffer[40];
  for(unsigned index=0;index<0x80;++index){
    auto address=0x1f205000+4*index;auto value=get(address,2),known=knownBits(address,2);
    if(!known)continue;
    if(known==0xffff)snprintf(buffer,sizeof buffer," %02X=%04X",index,value&0xffff);
    else snprintf(buffer,sizeof buffer," %02X=%04X/k%04X",index,value&0xffff,known&0xffff);
    out+=buffer;
  }
  return out;
}
uint32_t Riu::knownBits(uint32_t a, unsigned n) const {
  if(candidateSemaphore && HardwareSemaphore::aperture(a) && !(a&3) && n==2)
    return semaphore_.owner(a,n).has_value()?0xffff:0;
  if(candidatePmIrFifo_ && n==1 && a==0x1f007b51)return pmIrFifo_.key().has_value()?255:0;
  if(pm51Standby && a==0x1f001c48 && n==2)return 0xffff;   // EXPLORATORY standby handshake (see exploratoryPm51Standby)
  if(candidateAudioIdma && (a>=0x1f225a00 && a<0x1f225d00)){
    const auto base=a>=0x1f225c00?0x1f225c00u:0x1f225a00u;
    const auto& port=audioIdma_[base==0x1f225c00];
    if(n==1 && AudioIdma::readPort(a-base))return port.read(a-base)?255:0;
    if(a==base && n==1){auto it=bytes_.find(a);return (it==bytes_.end()?0:it->second.known)|port.statusKnown();}
  }
  if(candidateAvdMcuProgram && a==0x1f2068e0 && n==1)return avdMcuProgram_.readable()?255:0;
  if(candidateVdMcuProgram && a==0x1f206920 && n==1)return vdMcuProgram_.readable()?255:0;
  if(a==0x1f204b15 && n==1 && scart_.sample()){
    auto it=bytes_.find(storageKey(a));return 15|(it==bytes_.end()?0:it->second.known);
  }
  if(exploratoryIrDmaReset_ && n==1 && (a==0x1f206e79 || a==0x1f206e7c) && irDma_.producer())return 255;
  if(a==0x1f001cdd && n==1 && !pmPowerReasonWritten_ && pmBoot_.cause())return 255;
  if((exploratorySarFullscale_ || exploratoryScartIdGrounded_) && n==1)
    if(auto channel=SarAdc::channel(a))if(sar_.result(*channel))return 255;
  if(candidateTsp && a==0x1f202afc && n==2)return tsp_.known()?TspQueue::countStatusMask:0;
  if(candidateGe && ge_.initialized() && a==0x1f20501c && n==2)return GeQueue::statusKnown;
  if(candidateGe && a==0x1f2050c8 && n==2)return ge_.completedTag()?0xffff:0;
  uint32_t v = 0;
  for (unsigned i = 0; i < n; ++i) {
    if(a+i==0x1f001d84 && pmPowerGood_.configured())v|=7u<<(8*i);
    if(a+i==0x1f003c05 && exploratoryFetchRevisionByte_>=0){v|=255u<<(8*i);continue;}
    if(a+i==0x1f003d9d && exploratoryVifRevision_>=0){v|=255u<<(8*i);continue;}
    if (const RiuByte* b = bytes_.findPtr(storageKey(a + i)))
      v |= uint32_t(b->known) << (8 * i);
    if(VifZeroInput::observation(a+i)){
      v&=~(255u<<(8*i));v|=uint32_t(vifZeroInput_.sample(a+i).known)<<(8*i);
    }
  }
  if(exploratoryAvdHtotal_>=0 && a<=0x1f206b90 && uint64_t(a)+n>0x1f206b8d)
    for(unsigned i=0;i<n;++i)if(a+i==0x1f206b8d || a+i==0x1f206b90)v|=255u<<(8*i);
  if(exploratoryAvdNoise_>=0 && a<=0x1f206a04 && uint64_t(a)+n>0x1f206a04)v|=255u<<(8*(0x1f206a04-a));
  if(mayHaveHypothesis(a,n))
    for(const auto& h:hypothesisBits_)
      if(a<=h.address && uint64_t(a)+n>h.address && hypothesisApplies(h))v|=uint32_t(h.mask)<<(8*(h.address-a));
  if(exploratoryAfecIndirect_>=0 && a<=0x1f206b3c && uint64_t(a)+n>0x1f206b39 && afecIndirectActive())
    for(unsigned i=0;i<n;++i)if(a+i==0x1f206b39 || a+i==0x1f206b3c)v|=255u<<(8*i);
  // Live VIF carrier-recovery lock status; only bit 0 is defined, and only by the explicit bracketing diagnostic.
  if(diagnosticVifCrLock_>=0 && a<=0x1f224471 && uint64_t(a)+n>0x1f224471)
    v|=1u<<(8*(0x1f224471-a));
  // Live AFEC status, not writable storage. Only the named HSYNC field is
  // supplied by the explicit absent-input experiment; READY and all other
  // fields keep their original invalid provenance.
  if(a<=0x1f206b99 && uint64_t(a)+n>0x1f206b99){
    auto bit=0x40u<<(8*(0x1f206b99-a));v&=~bit;
    // EXPLORATORY: a present PAL signal (--exploratory-atv-signal) defines the HSYNC-absent field too (value 0 below)
    const bool line=lineSignalNow();
    if((exploratoryAvdNoHsync_ && analogDisconnected_) || exploratoryAtvSignal_ || atvLockedStation()>=0 || line)v|=bit;
    if(atvLockedStation()>=0 || line)v|=0xffu<<(8*(0x1f206b99-a));
  }
  if(anyLinePlugged && a<0x1f206bb9 && uint64_t(a)+n>0x1f206a01 && lineSignalNow()){   // EXPLORATORY line input: the AFEC/VD status block (no VIF: no tuner in the path)
    for(uint32_t at:{0x1f206a01u,0x1f206a04u,0x1f206b89u,0x1f206b8cu,0x1f206b8du,0x1f206b90u,0x1f206b94u,0x1f206b98u,0x1f206bb8u})if(a<=at && uint64_t(a)+n>at)v|=0xffu<<(8*(at-a));
  }
  if(!atvStations.empty() && atvLockedStation()>=0){ for(uint32_t at:{0x1f206b98u,0x1f206b8du,0x1f206b90u,0x1f206a04u,0x1f206b89u,0x1f206b8cu,0x1f206b94u,0x1f206bb8u})if(a<=at && uint64_t(a)+n>at)v|=0xffu<<(8*(at-a)); if(a<=0x1f206a01 && uint64_t(a)+n>0x1f206a01)v|=0xffu<<(8*(0x1f206a01-a)); if(a<=0x1f224471 && uint64_t(a)+n>0x1f224471)v|=0xffu<<(8*(0x1f224471-a)); if(a<=0x1f224470 && uint64_t(a)+n>0x1f224470)v|=0xffu<<(8*(0x1f224470-a));
  }
  if(a<=0x1f206e41 && uint64_t(a)+n>0x1f206e41){
    auto bit=0x80u<<(8*(0x1f206e41-a));v&=~bit;
    if((exploratoryIrCapturePresent_ && exploratoryIrDmaReset_ && irDma_.capturePresent().has_value()) || atvLockedStation()>=0)v|=bit;   // also the VBI slicer data-present bit (atv teletext model)
  }
  // Live USBC UTMI line state (D-/D+); defined only by the explicit no-device hypothesis on a guest-powered PHY.
  for(uint32_t reg:{0x1f200e10u,0x1f200f10u}){
    if(a<=reg && uint64_t(a)+n>reg){
      auto bits=0xc0u<<(8*(reg-a));v&=~bits;
      if(usbLineStateRegister(a,n)==reg)v|=bits;
    }
  }
  if(candidatePmIrFifo_ && a<=0x1f007b59 && uint64_t(a)+n>0x1f007b59){
    unsigned shift=8*(0x1f007b59-a);v&=~(3u<<shift);
    if(pmIrFifo_.known())v|=2u<<shift;
    if(pmIrFifo_.repeat().has_value())v|=1u<<shift;
  }
  if(candidateTsp && a==0x1f202be8 && n==2) {
    v&=~8u;if(tspDownload_.known())v|=8;
  }
  if(a==0x1f205ea4 && (n==1 || n==2) && (scBank()==1 || scBank()==3)){
    // GetEuroHdtvStatus reader and enum agree on bits 2/3. These are live
    // detection fields; programming control bits must not define them.
    v&=~12u;if(analogDisconnected_)v|=12;
  }
  if(a<=0x1f205f05 && uint64_t(a)+n>0x1f205f05 && scBank()==0x23){
    auto bit=1u<<(8*(0x1f205f05-a));
    v&=~bit;if(pqSram_.known())v|=bit;
  }
  if(a+n>0x1f205e40u && a<0x1f205e90u && inputTimingActive())for(unsigned i=0;i<n;++i)if(inputTimingByte(a+i))v|=0xffu<<(8*i);
  if(dvbtRf.enabled)for(unsigned i=0;i<n;++i){const auto b=dvbtLiveByte(a+i);v=(v&~(uint32_t(b.owned)<<(8*i)))|(uint32_t(b.known)<<(8*i));}
  if(dvbtPollTimer.divider){const auto status=*dvbtSharedAddress(0x23f9);
    if(a<=status && uint64_t(a)+n>status){const auto bit=1u<<(8*(status-a));v&=~bit;if(dvbtPollTimer.known())v|=bit;}}
  if(candidateTspPackets && a<=0x1f202bf9 && uint64_t(a)+n>0x1f202bf9){
    const auto bit=0x20u<<(8*(0x1f202bf9-a));v&=~bit;if(tspRawWord(0x2130dc).known&0x80000000u)v|=bit;
  }
  return v;
}
namespace { struct ReadHist { std::map<uint32_t,uint64_t> m; bool on=std::getenv("MANTA_READ_HIST")!=nullptr;
  ~ReadHist(){ if(on) for(auto& [k,v]:m) std::fprintf(stderr,"RH %08x %llu\n",unsigned(k),(unsigned long long)v); } } g_readHist; }
uint32_t Riu::get(uint32_t a, unsigned n) const {
  if(g_readHist.on && ((a>=0x1f206800 && a<0x1f207000) || (a>=0x1f224000 && a<0x1f225000))) ++g_readHist.m[a];
  if(g_readHist.on && a<=0x1f206a01 && a+n>0x1f206a01 && atvLockedStation()>=0) ++g_readHist.m[0x0f000000u|a];
  if(g_readHist.on && a<=0x1f206a01 && a+n>0x1f206a01) ++g_readHist.m[0x0e000000u|(unsigned(atvTunedMHz()*4+4)&0xffff)|(unsigned(atvStations.size())<<16)];
  if(candidateTsp && a==0x1f202afc && n==2)
    return tsp_.known()?((0xa5a5u&~TspQueue::countStatusMask)|(tspFileInPacket?tspFileIn.status():tsp_.status())):0xa5a5;
  if(candidateGe && ge_.initialized() && a==0x1f20501c && n==2)
    return (0xa5a5u&~GeQueue::statusKnown)|ge_.status();
  if(candidateGe && a==0x1f2050c8 && n==2)return ge_.completedTag().value_or(0xa5a5);
  if(pm51Standby && a==0x1f001c48 && n==2)return 2;   // EXPLORATORY standby handshake: "PM51 run ok" (see exploratoryPm51Standby)
  uint32_t v = 0;
  for (unsigned i = 0; i < n; ++i) {
    if(a+i==0x1f003c05 && exploratoryFetchRevisionByte_>=0){v|=uint32_t(exploratoryFetchRevisionByte_)<<(8*i);continue;}
    if(a+i==0x1f003d9d && exploratoryVifRevision_>=0){v|=uint32_t(exploratoryVifRevision_)<<(8*i);continue;}
    const RiuByte* b = bytes_.findPtr(storageKey(a + i));
    auto byte=uint32_t(b ? b->value : 0xa5);
    if(VifZeroInput::observation(a+i)){
      auto sample=vifZeroInput_.sample(a+i);
      byte=(0xa5u&~sample.known)|(sample.value&sample.known);
    }
    if(a+i==0x1f001d84 && pmPowerGood_.configured())byte=(byte&~7u)|(pmPowerGood_.sample().value&7);
    if(dvbtRf.enabled){const auto b=dvbtLiveByte(a+i);byte=(byte&~uint32_t(b.owned))|(b.value&b.owned);}
    if(dvbtPollTimer.divider && a+i==*dvbtSharedAddress(0x23f9))byte=(byte&~1u)|(dvbtPollTimer.expired(dvbtTimerNow())?1u:0u);
    if(candidateTspPackets && a+i==0x1f202bf9)byte=(byte&~0x20u)|((tspRawWord(0x2130dc).value&0x80000000u)?0x20:0);
    v |= byte << (i * 8);
  }
  if(exploratoryAfecIndirect_>=0 && a<=0x1f206b3c && uint64_t(a)+n>0x1f206b39 && afecIndirectActive())
    for(unsigned i=0;i<n;++i){
      if(a+i==0x1f206b39)v=(v&~(255u<<(8*i)))|(uint32_t(afecIndirectValue_>>8)<<(8*i));
      if(a+i==0x1f206b3c)v=(v&~(255u<<(8*i)))|(uint32_t(afecIndirectValue_&255)<<(8*i));
    }
  if(mayHaveHypothesis(a,n))
    for(const auto& h:hypothesisBits_)
      if(a<=h.address && uint64_t(a)+n>h.address && hypothesisApplies(h)){
        auto shift=8*(h.address-a);v=(v&~(uint32_t(h.mask)<<shift))|(uint32_t(h.value)<<shift);
      }
  if(exploratoryAvdNoise_>=0 && a<=0x1f206a04 && uint64_t(a)+n>0x1f206a04){
    auto shift=8*(0x1f206a04-a);v=(v&~(255u<<shift))|(uint32_t(exploratoryAvdNoise_)<<shift);
  }
  if(exploratoryAvdHtotal_>=0 && a<=0x1f206b90 && uint64_t(a)+n>0x1f206b8d)
    for(unsigned i=0;i<n;++i){
      if(a+i==0x1f206b8d)v=(v&~(255u<<(8*i)))|(uint32_t(exploratoryAvdHtotal_&255)<<(8*i));
      if(a+i==0x1f206b90)v=(v&~(255u<<(8*i)))|(uint32_t((exploratoryAvdHtotal_>>8)&255)<<(8*i));
    }
  if(diagnosticVifCrLock_>=0 && a<=0x1f224471 && uint64_t(a)+n>0x1f224471){
    auto shift=8*(0x1f224471-a);v=(v&~(1u<<shift))|(uint32_t(diagnosticVifCrLock_)<<shift);
  }
  // Status word BF206B98/99 bit 14 is the value the original getter 80501698 returns and the UI wrapper 80476D7C tests: 0 -> NO SIGNAL (status 11).
  // So bit 14 = horizontal sync present. The absent-input hypothesis keeps it 0; a PAL signal (--exploratory-atv-signal) sets it to 1.
  if(exploratoryAtvSignal_ && a<=0x1f206b99 && uint64_t(a)+n>0x1f206b99)
    v|=0x40u<<(8*(0x1f206b99-a));
  else if(exploratoryAvdNoHsync_ && analogDisconnected_ && a<=0x1f206b99 && uint64_t(a)+n>0x1f206b99)
    v&=~(0x40u<<(8*(0x1f206b99-a)));
  // EXPLORATORY ATV station (docs/atv-tuner-model.md): while the firmware's PLL frame tunes within 0.5 MHz of a user station the analog chain
  // reports a PAL signal: AFEC status bit14 HSYNC present, published HTotal 1135 (PAL line in 4xfsc clocks, the firmware's own table 80627940),
  // VIF carrier-recovery lock bit0 = 1, AFEC noise magnitude growing with the tuning offset (scale ASSUMED). Off-station nothing changes.
  // EXPLORATORY line input (docs/line-input-model.md): a CVBS / Y-C source plugged into the connector the firmware selected answers the same
  // AFEC/VD status block as a perfectly tuned station (offset 0, level 1); the VIF bytes are left alone (no tuner in the path).
  const bool lineHere=anyLinePlugged && a<0x1f206bb9 && uint64_t(a)+n>0x1f206a01 && lineSignalNow();
  if(!atvStations.empty() || lineHere){ double off=0; int st=(lineHere || atvStations.empty())?-1:atvLockedStation(&off);
    const bool line=lineHere;   // the firmware has a line connector selected: its signal, not the antenna's
    if(st>=0 || line){
      auto setb=[&](uint32_t at,uint32_t mask,uint32_t val){ if(a<=at && uint64_t(a)+n>at){auto sh=8*(at-a);v=(v&~(mask<<sh))|(val<<sh);} };
      static const unsigned atvMask=std::getenv("MANTA_ATV_MASK")?unsigned(std::strtoul(std::getenv("MANTA_ATV_MASK"),nullptr,0)):31u;
      if(atvMask&1)setb(0x1f206a01,0xf8,0x78);   // AFEC 0x3501: bit3 = HSYNC detect (80503028 returns it after writing 0x3504=0x21); high nibble: the original search (80502C1C..80502C38) writes 0x3504=0, waits 20 ms and needs (0x3501 & 0xF0) >= 0x60 (level; 0x70 ASSUMED)
      if(atvMask&2){   // the block the ORIGINAL AVD program publishes (11C5..11DC) for the PAL model, from tools/avd_signal_probe: 625 lines, HTotal 1135, status 7004
        setb(0x1f206b89,0xff,0x71); setb(0x1f206b8c,0xff,0x02); static const unsigned e94=std::getenv("MANTA_B94")?unsigned(std::strtoul(std::getenv("MANTA_B94"),nullptr,0)):0x00u, e98=std::getenv("MANTA_B98")?unsigned(std::strtoul(std::getenv("MANTA_B98"),nullptr,0)):0xf005u;   // PAL B/G as MApi_AVD_GetStandard (805021BC) decodes it: 0xC001 present, bit1 0, bit12 50 Hz, FSC field 0
        setb(0x1f206b94,0xff,e94); setb(0x1f206b98,0xff,e98&0xff); setb(0x1f206b99,0xff,e98>>8); setb(0x1f206bb8,0xff,0x00);}   // VD status: RDY 15, HSYNC 14, interlaced 13, 50 Hz 12, colour lock 10, PAL switch 9 (MStar drvAVD bit names; ASSUMED)
      if(atvMask&4){setb(0x1f206b8d,0xff,1135&0xff); setb(0x1f206b90,0xff,1135>>8);} if(atvMask&8 && !line)setb(0x1f224471,0x01,0x01);
      if(!line){ static const double foeSign=std::getenv("MANTA_FOE_SIGN")?std::atof(std::getenv("MANTA_FOE_SIGN")):1.0;   // VIF CR_FOE 0x1F224470: signed carrier offset, 12.5 kHz per LSB (ASSUMED)
        const int foe=std::clamp(int(std::lround(-off*foeSign*1000.0/12.5)),-127,127); static const int foeConst=std::getenv("MANTA_FOE_CONST")?int(std::strtol(std::getenv("MANTA_FOE_CONST"),nullptr,0)):-1;
        setb(0x1f224470,0xff,foeConst>=0?uint32_t(foeConst):uint32_t(uint8_t(int8_t(foe)))); }
      const double lv=line?1.0:atvStations[size_t(st)].level; if(atvMask&16)setb(0x1f206a04,0xff,uint32_t(std::min(255.0,std::fabs(off)*160.0+(1.0-std::min(1.0,lv))*200.0)));
    } }
  if(g_readHist.on && std::getenv("MANTA_LOCK_TRACE") && a<=0x1f224471 && uint64_t(a)+n>0x1f224471) std::fprintf(stderr,"L %d %.3f %02x\n",atvLockedStation(),atvTunedMHz(),unsigned((v>>(8*(0x1f224471-a)))&0xff));
  if(g_readHist.on)for(uint32_t at:{0x1f224471u,0x1f224470u})if(a<=at && uint64_t(a)+n>at) ++g_readHist.m[0x0d000000u|((at&0xff)<<12)|(unsigned(n)<<8)|((v>>(8*(at-a)))&0xff)|(atvLockedStation()>=0?0x00100000u:0u)];
  if(exploratoryIrCapturePresent_ && exploratoryIrDmaReset_ && a<=0x1f206e41 && uint64_t(a)+n>0x1f206e41)
    if(auto captured=irDma_.capturePresent()){
      auto bit=0x80u<<(8*(0x1f206e41-a));v&=~bit;if(*captured || atvLockedStation()>=0)v|=bit;
    }
  if(candidatePmIrFifo_ && a<=0x1f007b59 && uint64_t(a)+n>0x1f007b59){
    unsigned shift=8*(0x1f007b59-a);
    if(auto empty=pmIrFifo_.empty()){v&=~(2u<<shift);if(*empty)v|=2u<<shift;}
    if(auto repeat=pmIrFifo_.repeat()){v&=~(1u<<shift);if(*repeat)v|=1u<<shift;}
  }
  if(candidatePmIrFifo_ && n==1 && a==0x1f007b51)if(auto key=pmIrFifo_.key())v=*key;
  if(candidateTsp && a==0x1f202be8 && n==2) {
    v&=~8u;if(tspDownload_.done())v|=8;
  }
  if(a==0x1f205ea4 && (n==1 || n==2) && (scBank()==1 || scBank()==3) && analogDisconnected_)v&=~12u;
  if(a+n>0x1f205e40u && a<0x1f205e90u && inputTimingActive())for(unsigned i=0;i<n;++i)if(auto b=inputTimingByte(a+i))v=(v&~(0xffu<<(8*i)))|(uint32_t(*b)<<(8*i));
  {
    uint32_t lineValue=0;
    if(auto reg=usbLineStateRegister(a,n,&lineValue)){
      v&=~(0xc0u<<(8*(reg-a)));v|=lineValue<<(8*(reg-a));
    }
  }
  if(a<=0x1f205f05 && uint64_t(a)+n>0x1f205f05 && scBank()==0x23 && pqSram_.known()){
    auto bit=1u<<(8*(0x1f205f05-a));
    v&=~bit;if(pqSram_.busy())v|=bit;
  }
  return v;
}
void Riu::put(uint32_t a, unsigned n, uint32_t v) {
  for (unsigned i = 0; i < n; ++i)
    bytes_[storageKey(a + i)] = {uint8_t(v >> (i * 8)), 255};
}
uint32_t Riu::crcMsb(const std::vector<uint8_t> &b, uint32_t poly, uint32_t crc) {
  std::array<uint32_t, 256> t{};
  for (unsigned i = 0; i < 256; ++i) {
    auto c = i << 24;
    for (int j = 0; j < 8; ++j)
      c = (c << 1) ^ ((c & 0x80000000) ? poly : 0);
    t[i] = c;
  }
  for (auto c : b)
    crc = (crc << 8) ^ t[((crc >> 24) ^ c) & 255];
  return crc;
}
std::optional<uint64_t> Riu::gopSyncEdge(uint64_t tick)const{
  if(!scaler_.outputVsync(tick).has_value())return {};
  const auto& t=*scaler_.timing();auto pixels=scaler_.pixels(tick);
  auto phase=uint64_t(t.htotal)*t.vsyncStart,period=uint64_t(t.htotal)*t.vtotal;
  return pixels<phase?0:1+(pixels-phase)/period;
}
void Riu::publishGopAck(){
  auto mask=uint8_t(gopUpdate_.known()>>8);auto& high=bytes_[0x1f203ffd];
  high.value=uint8_t((high.value&~mask)|(uint8_t(gopUpdate_.busy()>>8)&mask));high.known|=mask;
}
void Riu::latchGopRegisters(uint64_t tick,const char* cause){
  if(gopLog.size()<12000)gopLog.push_back({tick,0,'L',0,0,0,0});
  gopActive_.clear();
  bytes_.forEach([&](uint32_t key,const RiuByte& value){if(key>=0x80000000u && key<0x80004000u)gopActive_[key]=value;});
  event("exploratory_gop_register_latch",0x1f203ffc,2,gopUpdate_.busy(),
    std::string(cause)+"; actual shadow bytes latched="+std::to_string(gopActive_.size())+
    "; global-bank scope/output-sync domain provisional; virtual tick="+std::to_string(tick));
}
void Riu::advanceGopUpdate(uint64_t tick){
  if(!exploratoryGopVsyncLatch)return;
  if(!gopUpdate_.pending() && !gopAckDirty_)return;
  bool changed=gopAckDirty_;
  if(gopUpdate_.pending()){
    std::optional<uint64_t> edge;
    if(tick<gopEdgeValidUntil_){
      edge=gopCachedEdge_;
    }else{
      edge=gopSyncEdge(tick);
      gopCachedEdge_=edge;
      gopEdgeValidUntil_=edge?scaler_.nextVsyncEdgeTick(tick,*edge):0;
    }
    if(gopUpdate_.advance(edge)){latchGopRegisters(tick,"programmed output VSYNC edge");changed=true;}
  }
  if(changed)publishGopAck();
  gopAckDirty_=false;
}
RiuByte Riu::gopActiveByte(unsigned bank,unsigned offset)const{
  if(bank>=16 || offset>=0x1fc)throw std::runtime_error("GOP active register out of bounds");
  auto it=gopActive_.find(0x80000000u+(bank<<10)+offset);
  return it==gopActive_.end()?RiuByte{}:it->second;
}
uint32_t Riu::read(uint32_t a, unsigned n, uint32_t pc, uint32_t mask, uint64_t tick) {
  if(exploratoryAudioDsp)advanceAudioDsp(tick);
  { uint8_t irb=0; if(n==1&&irPeriodRead(a,irb))return irb; }
  if(dvbtPollTimer.divider)dvbtTimerClock=tick;
  if (tick >= writeLogFrom && (readLog.size() < 6000 || readLog.count(a))) { auto& s = readLog[a]; if (!s.count) s.firstPc = pc; ++s.count; s.width = n; }
  if(a>=0x1f205e64u && a<0x1f205e70u && n<=2 && (vgaTiming.on || ypbprTiming.on) && autoPhaseActive()){   // EXPLORATORY ADC auto-phase (riu.hpp)
    uint32_t v=0;
    for(unsigned i=0;i<n;++i){
      const uint32_t b=a+i; uint8_t byte=0;
      if(b==0x1f205e64u){ const auto known=scByte(1,0x64); byte=uint8_t(known.value&known.known&~2u); if((autoPhaseReads++&7)>=4)byte|=2; }   // bit 1 ready
      else if(b==0x1f205e65u){ const auto known=scByte(1,0x65); byte=uint8_t(known.value&known.known); }
      else if(b>=0x1f205e68u && b<0x1f205e6au)byte=uint8_t(kAutoPhaseValue>>(8*(b-0x1f205e68u)));          // reg 0x1A = value bits 15:0
      else if(b>=0x1f205e6cu && b<0x1f205e6eu)byte=uint8_t(kAutoPhaseValue>>(16+8*(b-0x1f205e6cu)));       // reg 0x1B = value bits 31:16
      v|=uint32_t(byte)<<(8*i);
    }
    return v;
  }
  if(miu1DoneCycles && a==0x1f203104u && (n==2 || n==4)){
    uint32_t v=get(a,n)&knownBits(a,n);   // bits the guest wrote; never-written bits read 0 under the blanket hypothesis
    bool done=miu1.armed && tick-miu1.start>=miu1DoneCycles;
    if(done){v|=0xf00u;++miu1.dones;}else v&=~0xf00u;   // ASSUMPTION: all four done bits (8..11) rise together; the stub polls bit8 after op 0, the runtime bit10 after op 4
    event("read",a,n,v,"EXPLORATORY MIU1 calibration/BIST done bits (assumed: bit4 starts, bits 8..11 rise after N cycles; not verified hardware)");
    return v;
  }
  if(mstarTimerCyclesPerTick && a>=0x1f006040u && a<0x1f006050u && (a&3)==0){
    if(n!=4)throw std::runtime_error("EXPLORATORY MStar timer: only 32-bit accesses are modelled");
    auto& t=mstarTimer;uint32_t v=0;
    if(a==0x1f006040u)v=t.ctrl;
    else if(a==0x1f006048u)v=t.maxLo;
    else if(a==0x1f00604cu)v=t.maxHi;
    else if(a==0x1f006044u){
      uint64_t ticks=uint64_t(t.maxLo|(t.maxHi<<16));
      if(t.armed && !t.hit && tick-t.start>=ticks*mstarTimerCyclesPerTick){t.hit=true;++t.hits;event("exploratory_mstar_timer_hit",a,n,1,"EXPLORATORY one-shot delay timer elapsed (assumed bit0 = hit, tick = N guest cycles; not verified hardware)");}
      ++t.waits;v=t.hit?1u:0u;
    }else throw std::runtime_error("EXPLORATORY MStar timer: register 1F006050.. not modelled");
    return v;
  }
  if(irqModel && a>=0x1f2033f0u && a+n<=0x1f2033f8u){   // EXPLORATORY IRQ bank 0 final status (see irqRaise)
    uint32_t v=0;
    for(unsigned i=0;i<n;++i){ unsigned off=a+i-0x1f2033f0u, reg=off>>2, byte=off&3; if(byte<2) v|=((irqPending0>>(16*reg+8*byte))&255u)<<(8*i); }
    return v;
  }
  if(fiqModel && a>=0x1f2033b0u && a+n<=0x1f2033c0u){
    uint32_t v=0;
    for(unsigned i=0;i<n;++i){
      unsigned off=a+i-0x1f2033b0u, reg=off>>2, byte=off&3;   // registers at +0,+4 (bank 1 low/high half) and +8,+12 (bank 3)
      if(byte<2 && reg<4){ uint32_t word=fiqPending[(reg>>1)?3:1]; v|=((word>>(16*(reg&1)+8*byte))&255u)<<(8*i); }
    }
    ++fiqStatusReads;
    event("fiq_status_read",a,n,v,"EXPLORATORY MIPS FIQ controller model (not verified hardware)");
    return v;
  }
  if(a>=0x1f205e04 && a<0x1f206000)seedLazyInit(a,n);
  if(mayHaveHypothesis(a,n))for(auto& h:hypothesisBits_)if(h.ack && h.pending && a<=h.address && uint64_t(a)+n>h.address){
    auto& byte=bytes_[storageKey(h.address)];byte.value=h.value;byte.known=255;h.pending=false;
  }
  if(vifZeroInput_.enabled())for(unsigned i=0;i<n;++i)if(VifZeroInput::observation(a+i)){
    updateVifZeroInput(tick);
    if(vifZeroInput_.sample(a+i).known){
      ++vifZeroInputReads_;
      event("exploratory_vif_zero_input_sample",a,n,get(a,n),
        "explicit ideal zero-energy equilibrium fixture; mean16=zero envelope, PGA2 low5 from guest MAX; upper PGA bits and all VGA bits invalid; settling/clock/gain-distribution not verified on Titania4");
    }
    break;
  }
  if(usbHost.enabled() && UsbHost::inRange(a,n) && usbHost.owns(a,n))return usbHost.read(a,n,tick);
  if (usbHost.enabled()) usbHost.advance(tick);
  if (exploratoryGopVsyncLatch && ((gopUpdate_.pending() && tick >= gopEdgeValidUntil_) || gopAckDirty_)) advanceGopUpdate(tick);
  advancePm(tick);
  advanceTsp(tick);
  advanceVd(tick);
  advanceAvd(tick);
  if(a==0x1f001d84 && n==1 && pmPowerGood_.configured()){
    auto input=pmPowerGood_.sample();
    event("exploratory_pm_power_good",a,n,input.value,
      "EXPLORATORY aggregate input; no per-read transition, upper status bits unresolved");
    return (get(a,1)&~7u)|(input.value&7);
  }
  if(candidateAudioIdma && n==1 && a>=0x1f225a00 && a<0x1f225d00){
    auto base=a>=0x1f225c00?0x1f225c00u:0x1f225a00u;auto& port=audioIdma_[base==0x1f225c00];
    if(auto v=port.read(a-base)){
      event("audio_idma_readback",a,n,*v,"byte from actual guest-uploaded 24-bit word, not DSP ready/status");return *v;
    }
    if(AudioIdma::readPort(a-base)){
      stopReason="audio IDMA readback before an initialized addressed memory transfer";
      event("blocked_read",a,n,0xa5,stopReason);return 0xa5;
    }
  }
  if(candidateAvdMcuProgram && a==0x1f2068e0){
    if(n!=1)throw std::runtime_error("AVD MCU program readback requires byte width");
    auto cursor=avdMcuProgram_.cursor();auto value=unsigned(avdMcuProgram_.read());
    event("avd_mcu_program_read",a,n,value,"original guest program readback; address="+std::to_string(cursor));return value;
  }
  if(exploratoryCiDetectHigh && a==0x1f206891 && n==1){
    ++ciDetectReads;
    event("exploratory_ci_detect_sample",a,n,4,
      "EXPLORATORY external CI detect line high, original driver consumes bit2 only; polarity/board wiring unverified, no module/IRQ/transaction acknowledgment");
  }
  if(candidateVdMcuProgram && a==0x1f206920){
    if(n!=1)throw std::runtime_error("VD MCU program read width unsupported");
    auto cursor=vdMcuProgram_.cursor();auto value=vdMcuProgram_.read();
    event("vd_mcu_program_read",a,n,value,"original uploaded program byte; address="+std::to_string(cursor)+"; sequential read port, not a CPU status/ready response");
    return value;
  }
  if(a==0x1f003c05 && n==1 && exploratoryFetchRevisionByte_>=0){
    event("exploratory_fetch_revision_read",a,n,unsigned(exploratoryFetchRevisionByte_),
      "EXPLORATORY immutable byte hypothesis; original predicate compares unsigned byte < 2; register identity and board silicon stepping unverified");
    return unsigned(exploratoryFetchRevisionByte_);
  }
  if(pqSram_.advance(tick))event("pq_sram_commit",0x1f205f04,2,uint32_t(pqSram_.commits),"original five-byte coefficient payload stored in SRAM; deterministic provisional transfer latency elapsed");
  if(exploratoryIrDmaReset_ && n==1 && (a==0x1f206e79 || a==0x1f206e7c) && atvLockedStation()<0)if(auto cursor=irDma_.producer()){
    auto v=(*cursor>>(a==0x1f206e79?0:8))&255;
    event("exploratory_ir_dma_cursor",a,n,v,"capture-ring producer index after original descriptor command; no external IR records supplied, no key or interrupt fabricated; reset coupling unvalidated");return v;
  }
  if(exploratorySarFullscale_ || exploratoryScartIdGrounded_){
    sar_.advance(tick);
    if(n==1)if(auto channel=SarAdc::channel(a))if(auto v=sar_.result(*channel)){
      if(*channel==2 || *channel==3){
        ++scartIdSamples_;
        event("exploratory_scart_id_sar_sample",a,n,*v,
          "original GetScart1/2IDLevel path; separate explicit grounded0mV input through programmed SAR conversion; actual board pin/divider/pull-down and timing unverified; not a source-ready response");
      }else event("exploratory_sar_sample",a,n,*v,"free-running conversion from explicit 3300mV/reference fixture, guest digital/analog power controls and period; keypad wiring and latency unvalidated");return *v;
    }
  }
  if(a==0x1f001cdd && n==1 && !pmPowerReasonWritten_ && pmBoot_.cause()){
    event("exploratory_pm_boot_reason",a,n,*pmBoot_.cause(),"EXPLORATORY external PM boundary with applied AC power: documented ACON enum ff; no PM51 code, ready ACK or wake key fabricated");
    return *pmBoot_.cause();
  }
  if(candidateTsp && tspDownload_.advance(tick))
    event("tsp_firmware_download_complete",tspDownloadSource_,unsigned(tspDownload_.bytes()),0,
        "actual guest RAM bytes installed into internal QMEM; sha256="+sha256(tspDownload_.transferred())+"; transfer latency provisional, auxiliary CPU not emulated");
  if(candidateTsp)tsp_.execute(tick);
  if(candidateGe)ge_.advance(tick);
  bool masked = false;
  uint32_t provenConsumed = 0;
  if (hasFastConsumed_) {
    masked = (fastConsumedAddr_ == a);
    provenConsumed = masked ? fastConsumedMask_ : 0;
    hasFastConsumed_ = false;
  } else if (!consumedRead_.empty()) {
    masked = consumedRead_.contains(a);
    provenConsumed = masked ? consumedRead_.at(a) : 0;
    consumedRead_.clear(); // one-shot proof, including peripheral early returns
  }
  if(candidatePmIrFifo_ && a<=0x1f007b59 && uint64_t(a)+n>0x1f007b59){
    ++pmIrStatusReads_;
    event("pm_ir_fifo_observation",a,n,get(a,n),
      "Titania4 documented EMPTY bit1 derives from FIFO occupancy; repeat/key valid only with external packets; reset-empty hypothesis is separate, no host key or PM reply supplied");
  }
  if(exploratoryIrCapturePresent_ && exploratoryIrDmaReset_ && a<=0x1f206e41 && uint64_t(a)+n>0x1f206e41)
    if(auto captured=irDma_.capturePresent()){
      ++irCaptureStatusReads_;
      event("exploratory_ir_capture_activity",a,n,unsigned(*captured),
        "HYPOTHESIS: bit7 marks a ring having captured data since descriptor/reset command; original reader bypasses producer when clear; derives only from actual48-byte DMA captures; other bits invalid, no key/IRQ/ready reply generated");
    }
  if(exploratoryVifRevision_>=0 && a<=0x1f003d9d && uint64_t(a)+n>0x1f003d9d){
    ++vifRevisionReads_;
    event("exploratory_vif_chip_revision",a,n,unsigned(exploratoryVifRevision_),
      "EXPLICIT unverified silicon-revision input; Titania4 header REG_CHIP_REVISION1ECF maps byte3D9D; actual Manta stepping unknown; independent of fetch byte3C05, no completion generated");
  }
  if(exploratoryAfecIndirect_>=0 && ((a<=0x1f206b39 && uint64_t(a)+n>0x1f206b39) || (a<=0x1f206b3c && uint64_t(a)+n>0x1f206b3c)) && afecIndirectActive()){
    ++afecIndirectReads_;
    event("exploratory_afec_indirect_read",a,n,afecIndirectValue_,
      "HYPOTHESIS: indirect AFEC register 6A3C (address latched in 11A1:11A0 with bit7 set) returns this 16-bit content; content/semantics unknown, bracketed");
  }
  if(mayHaveHypothesis(a,n))for(auto& h:hypothesisBits_)
    if(a<=h.address && uint64_t(a)+n>h.address && hypothesisApplies(h)){
      ++h.reads;
      if(!fastMmio){char label[160];snprintf(label,sizeof label,"HYPOTHESIS, not a measurement: only bits %02X of this byte read as %02X (bit-scoped constant); other bits keep their provenance; real value unknown, bracket it",h.mask,h.value);
      event("exploratory_hypothesis_bits",h.address,1,h.value,label);}
    }
  if(exploratoryAvdNoise_>=0 && a<=0x1f206a04 && uint64_t(a)+n>0x1f206a04){
    ++avdNoiseReads_;
    event("exploratory_avd_noise_constant",a,n,unsigned(exploratoryAvdNoise_),
      "HYPOTHESIS, not a measurement: the AFEC noise-magnitude byte (HAL_AVD_AFEC_GetNoiseMag) reads this constant; real value with no input is unknown, bracket it");
  }
  if(exploratoryAvdHtotal_>=0 && ((a<=0x1f206b8d && uint64_t(a)+n>0x1f206b8d) || (a<=0x1f206b90 && uint64_t(a)+n>0x1f206b90))){
    ++avdHtotalReads_;
    event("exploratory_avd_htotal_constant",a,n,unsigned(exploratoryAvdHtotal_),
      "HYPOTHESIS, not a TV measurement: with the absent-HSYNC hypothesis the published AFEC HTotal (11C7/11C8) reads this constant; real value with no sync is unknown, bracket it");
  }
  if(diagnosticVifCrLock_>=0 && a<=0x1f224471 && uint64_t(a)+n>0x1f224471){
    ++vifCrLockReads_;
    event("diagnostic_vif_cr_lock",a,n,unsigned(diagnosticVifCrLock_),
      "BRACKETING DIAGNOSTIC (run 0 and 1), not a reset value: only 0x1F224471 bit0 (reference CR_LOCK_STATUS, carrier-recovery lock) defined; hardware-owned status, other bits invalid, no tuner/IF signal modeled");
  }
  if(exploratoryAvdNoHsync_ && analogDisconnected_ && a<=0x1f206b99 && uint64_t(a)+n>0x1f206b99){
    ++avdHsyncReads_;
    event("exploratory_avd_absent_hsync",a,n,get(a,n),
      "explicit disconnected-input hypothesis: only AFEC status bit14 HSYNC_LOCKED low; exact original/reference HAL load and named driver agree; detector force modes/latency unverified; READY/other fields remain invalid");
  }
  if (n != 1 && n != 2 && n != 4)
    throw std::runtime_error("Unsupported RIU access width");
  bool opaque=opaqueRead_ && *opaqueRead_==a;
  opaqueRead_.reset();
  if(a==0x1f205ea4 && n==1 && (scBank()==1 || scBank()==3) && analogDisconnected_)
    event("analog_input_detection",a,n,0,"explicitly disconnected analog input: NORMAL/no Euro or Australia HDTV detected, original mask 0Ch and named reference enum corroborate two status bits; positive-pattern detection/timing unsupported");
  if(a==0x1f204b15 && n==1 && masked && provenConsumed==15 && scart_.sample()){
    scart_.observe();auto v=get(a,n)&~15u;
    event("exploratory_scart_grounded_sample",a,n,v,"HYPOTHETICAL low-nibble code zero for explicitly grounded SCART FB after original ADC config; related-board pull-down evidence, exact Titania4 ADC transfer unknown; upper bits remain invalid");
    return v;
  }
  if(combRestore_ && !(combRestore_->written && a==combRestore_->address && n==1 &&
      pc==0x805f8860 && pendingRmw_.contains(a) && pendingRmw_.at(a)==255)) {
    stopReason="COMB temporary unknown bits quarantined before original low-byte restore";
    event("blocked_read",a,n,0,stopReason);return 0;
  }
  if(candidateSemaphore && HardwareSemaphore::aperture(a)) {
    if(auto v=semaphore_.owner(a,n)) {
      event("semaphore_read",a,n,*v,"hardware resource owner, not ordinary writable storage");return *v;
    }
    stopReason="semaphore initial resource ownership unknown";
    event("blocked_read",a,n,0xa5a5,stopReason);return 0xa5a5;
  }
  if(opaque && symbolicInit) {
    auto v=get(a,n);
    if(!fastMmio) event("read",a,n,v,"INVALID one-shot sample; machine bit-provenance guard rejects first decision/new-device use");
    return v;
  }
  if (exploratoryDisplayClock && a==0x1f205e78 && n==1 && (scBank()==1 || scBank()==3) && masked && provenConsumed==1) {
    if (scaler_.configured()) {
      if(auto state=scaler_.outputVsync(tick)) {
        ++outputSyncReads_;
        if(lastOutputSync_ && *lastOutputSync_!=*state) {
          ++outputSyncTransitions_;
          event("exploratory_output_vsync_edge",a,n,*state,"virtual scan counter edge, not read-driven; exact Titania4 monitor polarity remains unverified");
        }
        lastOutputSync_=*state;
        auto value=(get(a,n)&~1u)|*state;
        if(!fastMmio) event("read",a,n,value,"EXPLORATORY output-VSYNC bit only; known clock gate, guest-programmed geometry, explicit clock-rate assumption");
        return value;
      }
    }
    stopReason="exploratory output sync requires complete guest timing and enabled display clock";
    event("blocked_read",a,n,0xa5,stopReason); return 0xa5;
  }
  if(exploratoryDlcTimeout && a==0x1f205e10 && n==1 && scBank()==0x1a && masked && provenConsumed==8) {
    auto v=get(a,n)&~8u;
    if(!fastMmio) event("read",a,n,v,"EXPLORATORY DLC completion held low to exercise stock timeout, not hardware completion");
    return v;
  }
  if (candidateChipId && a == 0x1f003d98 && n == 2) {
    if (!fastMmio) event("read", a, n, 0x18, "candidate Titania4 immutable chip identity inferred from original HAL check at 8054CDC4; silicon capture unverified");
    return 0x18;
  }
  if (candidateSpi && n == 2 && a >= 0x1f001000 && a < 0x1f001100) {
    auto value = spi_.read(a - 0x1f001000, mask, tick);
    if(std::getenv("MANTA_DBG_SPI") && a==0x1f001014)std::fprintf(stderr,"SPIDBG pc=%08x mask=%x pending=%d known=%x tick=%llu has=%d\n",pc,mask,int(spi_.pending()),spi_.dataKnown(),(unsigned long long)tick,int(value.has_value()));
    if (value) {
      if (!fastMmio) event("read", a, n, *value,
            "SPI ISP command/read FIFO state; only statically proven consumed bits returned; "
            "configured " + std::string(spi_.nor.name()));
      return *value;
    }
  }
  if (candidateUtmi && n == 1 && (a == 0x1f207578 || a == 0x1f207478) && mask == 2) {
    auto done = utmi_[a == 0x1f207478].done(tick);
    auto value = (get(a, 1) & ~2u) | (done ? 2u : 0u);
    if (!fastMmio) event("read", a, n, value,
          "only CA_END consumed; derived from guest clock/start/hold/release sequence; analogue "
          "calibration data unknown");
    return value;
  }
  if (virtualRtc && n == 2 &&
      (a == 0x1f002420 || a == 0x1f002424 || a == 0x1f002620 || a == 0x1f002624)) {
    auto v = rtc_[a >= 0x1f002600].snapshot((a & 255) == 0x24);
    if (v) {
      if (!fastMmio) event("read", a, n, *v,
            "RTC snapshot from guest divider/control commands; virtual clock pacing");
      return *v;
    }
    stopReason = "RTC counter read before guest snapshot command";
    event("blocked_read", a, n, 0xa5a5, stopReason);
    return 0xa5a5;
  }
  if (candidateMiu && (a == 0x1f202400 || a == 0x1f200c00) && miuArmed_[a == 0x1f200c00]) {
    auto index = unsigned(a == 0x1f200c00);
    auto v = get(a, n) & ~0x8000u;
    if (tick >= miuReady_[index])
      v |= 0x8000;
    if (!fastMmio) event("read", a, n, v,
          "MIU initialization completion after observed 0/8/C/E/1F sequence; provisional timing");
    return v;
  }
  if (candidateMiu && a == 0x1f2025c0 && bistPending_) {
    auto v = get(a, n) & ~0xe000u;
    if (tick >= bistReady_)
      v |= bistResult_;
    if (!fastMmio) event("read", a, n, v,
          "BIST completion and failure derived from bounded guest DRAM write/read comparison");
    return v;
  }
  if (gpioI2c && n == 1) {
    uint8_t known;
    auto levels = gpio_.input(a, known);
    if (known && mask && (known & mask) == mask) {
      auto v = (get(a, 1) & ~uint32_t(known)) | levels;
      if (!fastMmio) event("read", a, n, v,
            "GPIO input resolved from guest OEN/output, pull-ups and external low driver; no "
            "attached I2C slave");
      return v;
    }
  }
  if (uartEnabled_ && a == 0x1f201328 && n == 1) {
    uint32_t status = tick >= uartReady_ ? 0x60 : 0;
    if (!fastMmio) event("read", a, n, status,
          "candidate UART LSR: THRE/TEMT follows guest TX writes; no RX source");
    return status;
  }
  if (candidateBdma && a == 0x1f201204 && n == 1) {
    if (bdmaPending_ && tick >= bdmaComplete_) {
      if(!bdmaCopyBytes_.empty()) {
        try { dramWrite(bdmaCopyDestination_,bdmaCopyBytes_); }
        catch(const std::exception& error) { stopReason=error.what();return get(a,1); }
        event("bdma_flash_copy_complete",bdmaCopyDestination_,unsigned(bdmaCopyBytes_.size()),0,
              "programmed flash bytes committed to shared guest MIU0 before DONE; 64-tick latency remains provisional");
        bdmaCopyBytes_.clear();
      }
      put(a, 1, 8);
      bdmaPending_ = false;
    }
    auto v = bytes_.contains(a) ? get(a, 1) : 0;
    if (!fastMmio) event("read", a, n, v, "candidate BDMA busy/done status");
    return v;
  }
  uint32_t kbAll = knownBits(a, n);
  bool known = kbAll == (n == 4 ? 0xffffffffu : (1u << (n * 8)) - 1);
  const bool runtimeRmw = pc == 0x8055b578 || pc == 0x8055b584 || pc == 0x803bd6f4 ||
                          pc == 0x803bd754 || pc == 0x803bd2e4 || pc == 0x8053bbdc ||
                          pc == 0x8053bc08 || pc == 0x8053bd18 || pc == 0x8053bc84 ||
                          pc == 0x8053bcb0 || pc == 0x8060a780 || pc == 0x8060a784;
  const bool rmw = pc == 0xbfc00c60 || pc == 0xbfc02804 || pc == 0xbfc02818 || pc == 0xbfc0282c ||
                   pc == 0xbfc02858 || pc == 0x81000408 || runtimeRmw;
  auto v = get(a, n);
  if(candidateAudioIdma && n==1 && (a==0x1f225a00 || a==0x1f225c00))
    v&=~audioIdma_[a==0x1f225c00].statusKnown();
  // Keep the usual one-shot consumed-mask and same-origin RMW guards.
  // A live IDMA field must not turn unrelated unknown control bits into
  // valid data, nor reject an original masked configuration restore.
  if (candidateGamma && a == 0x1f205fb4 && n == 1 && get(0x1f205e00, 1) == 0x10) {
    auto before = gamma_.commits;
    auto &b = bytes_[storageKey(a)];
    b.value = uint8_t((b.value & ~0xe0) | gamma_.status(tick)); b.known |= 0xe0;
    v = b.value;
    if (gamma_.commits != before)
      event("gamma_commit", a, 1, uint32_t(gamma_.commits), "original guest-programmed gamma RAM transaction committed");
  }
  if (masked) {
    if ((kbAll & provenConsumed) == provenConsumed) {
      if (!fastMmio) event("read", a, n, v, "only known bits consumed by byte-verified immediate destructive ANDI; other bits remain unknown");
      return v;
    }
  }
  if (candidateMiu && symbolicInit && (pc == 0xbfc01bc4 || pc == 0xbfc01b70) && n == 4 &&
      (a == 0x1f221adc || a == 0x1f221bdc) && (kbAll & 255) == 255) {
    if (!fastMmio) event("read", a, n, v,
          "only guest-programmed low byte of DDR phase seed is consumed; BFC01C3C/1C74 masks "
          "discard unknown upper bits");
    return v;
  }
  if ((pc == 0x8053bd80 || pc == 0x8053bde4) && n == 1 && bytes_.contains(a) &&
      (bytes_.at(a).known & mask) == mask) {
    if (!fastMmio) event("read", a, n, v, "only guest-masked GPIO bits are consumed and all are known");
    return v;
  }
  if (symbolicInit && runtimeRmw)
    pendingRmw_[a] = pc == 0x803bd2e4                         ? 0x800
                     : (pc == 0x8060a780 || pc == 0x8060a784) ? mask & 65535
                                                              : mask & 255;
  if (symbolicInit && pc == 0xbfc00c60)
    pendingRmw_[a] = mask & 255;
  if (!known && symbolicInit && (rmw || (!pendingRmw_.empty() && pendingRmw_.contains(a)))) {
    if (!fastMmio) event("read", a, n, v,
          "SYMBOLIC unknown bits preserved by verified configuration RMW; mask=" +
              std::to_string(mask));
    return v;
  }
  if (!known && zeroUnknownReads) {
    ++zeroUnknownTotal;
    if (auto it = zeroUnknownLog.find(a); it != zeroUnknownLog.end()) ++it->second;
    else if (zeroUnknownLog.size() < 4000) zeroUnknownLog.emplace(a, 1);
    uint32_t zv = 0, lineValue = 0;
    if (zeroUnknownKeepsKnown) zv = v & kbAll;   // unverified firmware: bytes the guest itself wrote keep their value inside a partly unknown word read
    // The PM IR FIFO model owns EMPTY (bit 1) and RPT (bit 0) of status byte 1F007B59. The blanket zero must not override them: a forced 0 there reads as
    // "FIFO not empty", so every 108 ms IR poll popped a phantom raw 00 key, which closed any open menu page.
    if (candidatePmIrFifo_ && a <= 0x1f007b59 && uint64_t(a) + n > 0x1f007b59) { unsigned sh = 8 * (0x1f007b59 - a), kb = knownBits(0x1f007b59, 1) & 3; zv = (zv & ~(kb << sh)) | (v & (kb << sh)); }
    // The file-input queue model owns the count/full/empty bits: a forced 0 reads as "idle", so the player overruns the queue.
    if (tspFileInPacket && a == 0x1f202afc && n == 2) zv = v & kbAll;
    if (auto reg = usbLineStateRegister(a, n, &lineValue)) { zv &= ~(0xc0u << (8 * (reg - a))); zv |= lineValue << (8 * (reg - a)); }   // the guest-powered-PHY line-state hypotheses still apply
    if(zeroUnknownKeepsKnown && mayHaveHypothesis(a,n))for(const auto& h:hypothesisBits_)   // unverified firmware: explicit --exploratory-mmio-bits hypotheses still decide the bits they name (the rest of the word stays the blanket zero)
      if(a<=h.address && uint64_t(a)+n>h.address && hypothesisApplies(h)){auto sh=8*(h.address-a);zv=(zv&~(uint32_t(h.mask)<<sh))|(uint32_t(h.value)<<sh);}
    if (!fastMmio) event("read", a, n, zv, "HYPOTHESIS (diagnostic): unknown register read returns 0 (USB line-state bits from their own hypothesis); not a measurement");
    return zv;
  }
  if (!known) {
    stopReason = "unmodeled MMIO read";
    event("blocked_read", a, n, v, "unknown reset/status bits; value is poison, execution stops");
    return v;
  }
  if (!fastMmio) event("read", a, n, v, "write latch only; hardware side effects unverified");
  return v;
}
// EXPLORATORY file input: moves queued blocks at the assumed input rate while the decoders have room.
void Riu::tspFileInService(uint64_t cycles) {
  while(tspFileIn.due(cycles) && (!tspFileInRoom || tspFileInRoom())) {
    const auto [address,size,stride]=tspFileIn.queue.front();
    std::vector<uint8_t> data;data.reserve(size);
    for(uint32_t at=0;at<size;at+=0x4000){auto part=dramRead(address+at,std::min<uint32_t>(0x4000,size-at));data.insert(data.end(),part.begin(),part.end());}
    if(data.size()!=size)throw std::runtime_error("TSP file-in source unavailable");
    tspFileIn.queue.pop_front();
    tspFileIn.block(data,stride,tspFileInPacket);
  }
}
void Riu::write(uint32_t a, unsigned n, uint32_t v, uint32_t pc, uint32_t mask, uint64_t tick) {
  if(exploratoryAudioDsp)advanceAudioDsp(tick);
  if(dvbtPollTimer.divider)dvbtTimerClock=tick;
  if(miu1DoneCycles && a==0x1f203104u && (n==2 || n==4)){
    bool start=(v&0x10u)!=0;
    if(start && !miu1.armed){miu1.armed=true;miu1.start=tick;++miu1.starts;}
    if(!start)miu1.armed=false;
  }
  if(mstarTimerCyclesPerTick && a>=0x1f006040u && a<0x1f006050u && (a&3)==0){
    if(n!=4)throw std::runtime_error("EXPLORATORY MStar timer: only 32-bit accesses are modelled");
    auto& t=mstarTimer;
    if(a==0x1f006040u){t.ctrl=v;if(v&2){t.armed=true;t.hit=false;t.start=tick;}}
    else if(a==0x1f006048u)t.maxLo=v&0xffffu;
    else if(a==0x1f00604cu)t.maxHi=v&0xffffu;
    else throw std::runtime_error("EXPLORATORY MStar timer: the status register is read-only here");
    event("exploratory_mstar_timer_write",a,n,v,"EXPLORATORY one-shot delay timer register write (assumed layout, not verified hardware)");
    return;
  }
  if (tick >= writeLogFrom && (writeLog.size() < 6000 || writeLog.count(storageKey(a)))) { auto& s = writeLog[storageKey(a)]; if (!s.count) s.firstPc = pc; ++s.count; s.last = v; s.width = n; }
  if(irqModel && a>=0x1f2033f0u && a+n<=0x1f2033f8u){
    for(unsigned i=0;i<n;++i){ unsigned off=a+i-0x1f2033f0u, reg=off>>2, byte=off&3; if(byte<2) irqPending0&=~(((v>>(8*i))&255u)<<(16*reg+8*byte)); }
    if(fiqChanged)fiqChanged();
    return;
  }
  if(fiqModel && a>=0x1f2033b0u && a+n<=0x1f2033c0u){
    for(unsigned i=0;i<n;++i){
      unsigned off=a+i-0x1f2033b0u, reg=off>>2, byte=off&3;
      if(byte<2 && reg<4) fiqPending[(reg>>1)?3:1]&=~(((v>>(8*i))&255u)<<(16*(reg&1)+8*byte));   // write 1 to clear
    }
    ++fiqStatusWrites;
    event("fiq_status_write",a,n,v,"EXPLORATORY MIPS FIQ controller model: write-1-to-clear (not verified hardware)");
    if(fiqChanged)fiqChanged();
    return;
  }
  if(usbHost.enabled() && UsbHost::inRange(a,n) && usbHost.owns(a,n)){usbHost.write(a,n,v,tick);return;}
  if(candidateAvdMcuProgram && a<=0x1f206bf8 && uint64_t(a)+n>0x1f206bf8)
    throw std::runtime_error("AVD event-byte acknowledgement semantics unsupported; a guest store cannot manufacture pending events");
  for(const auto& h:hypothesisBits_)
    if(a<=h.address && uint64_t(a)+n>h.address && hypothesisApplies(h)){
      // A read-modify-write that carries the hypothesised bits back unchanged (PM byte 1F001CD0 via 804F1320; any hypothesis declared +rmw, e.g. GOP register 1F203FE0 via 8053A210) cannot
      // manufacture the hypothesised bits; any store that changes them is still refused.
      if(h.ack)continue;   // peer-acknowledged mailbox byte: the guest writes it normally (armed below)
      bool carriedBack=(h.rmw || h.address==0x1f001cd0u) && (((v>>(8*(h.address-a)))&h.mask)==h.value);
      if(!carriedBack)throw std::runtime_error("hardware-owned status byte under a bit hypothesis; guest writes cannot manufacture it");
    }
  if(exploratoryAvdNoise_>=0 && a<=0x1f206a04 && uint64_t(a)+n>0x1f206a04)
    throw std::runtime_error("AFEC noise magnitude is hardware-owned; guest writes cannot manufacture it");
  if(exploratoryAvdHtotal_>=0 && ((a<=0x1f206b8d && uint64_t(a)+n>0x1f206b8d) || (a<=0x1f206b90 && uint64_t(a)+n>0x1f206b90)))
    throw std::runtime_error("published HTotal is hardware/AVD-owned; guest writes cannot manufacture it");
  if(diagnosticVifCrLock_>=0 && a<=0x1f224471 && uint64_t(a)+n>0x1f224471)
    throw std::runtime_error("VIF carrier-recovery lock status is hardware-owned; guest writes cannot manufacture it");
  for(auto observed:{0x1f224644u,0x1f224650u,0x1f224651u,0x1f22465du})
    if(a<=observed && uint64_t(a)+n>observed)
      throw std::runtime_error("VIF live AGC observation is hardware-owned; guest writes cannot manufacture measurements");
  // Also invalidate if an observer ever performs a nested controller write.
  for(auto& h:hypothesisBits_)if(h.ack && a<=h.address && uint64_t(a)+n>h.address){h.pending=true;++h.reads;
    event("exploratory_mailbox_ack_armed",h.address,1,h.value,"HYPOTHESIS, not a measurement: a peer coprocessor acknowledges this mailbox byte; the next guest read returns the acknowledge value");}
  tspBurstMappingActive_=false;
  if (exploratoryGopVsyncLatch && ((gopUpdate_.pending() && tick >= gopEdgeValidUntil_) || gopAckDirty_)) advanceGopUpdate(tick); // latch the old shadow state before this timestamped write
  advancePm(tick);
  advanceTsp(tick);
  advanceVd(tick);
  advanceAvd(tick);
  // Original whole-chip reset (803BD160, called after a successful USB update): password 0x5168 in 1F001D40/1D44, 1F001CA4 |= 0xC0, then 0x79 to
  // 1F001CB8 and an endless `j .` waiting for the hardware. The reset itself is not modelled: the machine stops here with an explicit reason.
  if(a<=0x1f001cb8 && uint64_t(a)+n>0x1f001cb8 && ((v>>(8*(0x1f001cb8-a)))&0xff)==0x79 && get(0x1f001d40,2)==0x5168 && get(0x1f001d44,2)==0x5168){
    event("whole_chip_reset_request",0x1f001cb8,1,0x79,"original reset sequence (password 5168, 1CA4 |= C0, 1CB8 = 79); the SoC reset is not modelled");
    stopReason="the firmware requested a whole-chip reset (reboot)";
  }
  if(exploratoryPm51Standby && !pm51Standby && a<=0x1f001ca5 && uint64_t(a)+n>0x1f001ca5){
    pm51KickSeq_=((pm51KickSeq_<<8)|((v>>(8*(0x1f001ca5-a)))&0xff))&0xffffff;
    if(pm51KickSeq_==0x010010){   // the original standby handoff: 1, 0, 0x10 to 1F001CA5 (then the firmware polls 1F001C48 for 2)
      pm51Standby=true;
      event("exploratory_pm51_standby",0x1f001c48,2,2,"HYPOTHESIS, not a measurement: the PM51 standby program is not emulated; its handshake word 1F001C48 answers 2 and the main SoC counts as powered off");
    }
  }
  if(candidatePmIrFifo_ && a<=0x1f007b59 && uint64_t(a)+n>0x1f007b59)
    throw std::runtime_error("PM IR FIFO status is hardware-owned, not writable storage");
  if(candidatePmIrFifo_ && a<=0x1f007b51 && uint64_t(a)+n>0x1f007b51)
    throw std::runtime_error("PM IR FIFO key-data port is read-only");
  if(exploratoryCiDetectHigh && a<=0x1f206891 && uint64_t(a)+n>0x1f206891)
    throw std::runtime_error("CI detect-input register write unsupported; external line is not guest-controlled storage");
  if(candidateVdMcuProgram && a<=0x1f206920 && uint64_t(a)+n>0x1f206920)
    throw std::runtime_error("VD MCU program read port is not writable");
  if(candidateAvdMcuProgram && a<=0x1f2068e0 && uint64_t(a)+n>0x1f2068e0)
    throw std::runtime_error("AVD MCU program readback port is not writable");
  if(a<=0x1f003c05 && uint64_t(a)+n>0x1f003c05 && exploratoryFetchRevisionByte_>=0)
    throw std::runtime_error("Write overlaps hypothetical immutable fetch revision byte; register writability remains unsupported");
  if(a<=0x1f003d9d && uint64_t(a)+n>0x1f003d9d && exploratoryVifRevision_>=0)
    throw std::runtime_error("Write overlaps hypothetical immutable VIF chip revision; register write semantics unsupported");
  if(exploratoryAfecIndirect_>=0 && n==1 && (a==0x1f206b39 || a==0x1f206b3c) && afecIndirectActive()){
    // data pair while the indirect window is open: updates the indirectly addressed register only
    afecIndirectValue_=a==0x1f206b39?uint16_t((afecIndirectValue_&0x00ff)|((v&255)<<8)):uint16_t((afecIndirectValue_&0xff00)|(v&255));
    ++afecIndirectWrites_;
    event("exploratory_afec_indirect_write",a,n,v,
      "HYPOTHESIS: byte written to the indirectly addressed AFEC register 6A3C; the plain 119D/119E storage is not modified");
    return;
  }
  if(pqSram_.advance(tick))event("pq_sram_commit",0x1f205f04,2,uint32_t(pqSram_.commits),"original five-byte coefficient payload stored in SRAM; deterministic provisional transfer latency elapsed");
  if(a<=0x1f001cdd && uint64_t(a)+n>0x1f001cdd && pmBoot_.cause())
    throw std::runtime_error("PM PowerOnMode writer unsupported under external AC-on boundary; mode not silently changed or acknowledged");
  if (n != 1 && n != 2 && n != 4)
    throw std::runtime_error("Unsupported RIU access width");
  auto previousTspControl=candidateTsp && a==0x1f202be8?get(a,n):0;
  auto previousTspKnown=candidateTsp && a==0x1f202be8?knownBits(a,n):0;
  bool closingComb=false;
  if(combRestore_) {
    auto &c=*combRestore_;
    if(combBank()!=c.bank || a!=c.address ||
       (!c.written && (n!=2 || pc!=c.pcWrite || (v&255)!=((v>>8)&255))) ||
       (c.written && (n!=1 || pc!=c.pcRestore || uint8_t(v)!=c.low))) {
      stopReason="COMB paired-write experiment requires original duplicate then exact low-byte restore";
      event("blocked_write",a,n,v,stopReason);return;
    }
    if(!c.written) {
      // Unlike a same-origin RMW, this transfers unknown bits into previously
      // known low bits. They must become invalid, never poison marked known.
      bytes_[storageKey(a)].known &= uint8_t(~c.unknown);
      c.written=true;
    } else closingComb=true;
  }
  if(candidateSemaphore && HardwareSemaphore::aperture(a)) {
    if(!semaphore_.write(a,n,uint16_t(v))) {
      stopReason="semaphore acquire cannot decide unknown initial ownership";
      event("blocked_write",a,n,v,stopReason);return;
    }
    event("semaphore_write",a,n,v,"zero releases; acquire retains occupied owner; original guest must read back resource ID");
    return;
  }
  // Straight-line RMW updates retain unknown-bit masks. No status poll is
  // guessed.
  if(auto it=preservedUnknownWrite_.find(a);it!=preservedUnknownWrite_.end()) {
    for(unsigned i=0;i<n;++i)bytes_[storageKey(a+i)].known &= uint8_t(~(it->second>>(i*8)));
    preservedUnknownWrite_.erase(it);
  }
  if (symbolicInit && pendingRmw_.contains(a)) {
    auto forced = pendingRmw_.at(a);
    for (unsigned i = 0; i < n; ++i) {
      auto &b = bytes_[storageKey(a + i)];
      b.value = uint8_t(v >> (i * 8));
      b.known |= uint8_t(forced >> (i * 8));
    }
    pendingRmw_.erase(a);
  } else if (symbolicInit && pc == 0xbfc00c7c && n == 1) {
    auto &b = bytes_[a];
    b.value = uint8_t(v);
    b.known |= uint8_t(mask);
  } else if (symbolicInit && (pc == 0xbfc02810 || pc == 0xbfc02824 || pc == 0xbfc02838 ||
                              pc == 0xbfc02864 || pc == 0x81000410)) {
    uint32_t forced = pc == 0xbfc02810   ? 0x800
                      : pc == 0xbfc02824 ? 0x400
                      : pc == 0xbfc02838 ? 0x80
                      : pc == 0xbfc02864 ? 0x80
                                         : 0x1000;
    for (unsigned i = 0; i < n; ++i) {
      auto &b = bytes_[a + i];
      b.value = uint8_t(v >> (8 * i));
      b.known |= uint8_t(forced >> (8 * i));
    }
  } else
    put(a, n, v);
  if(dvbtPollTimer.divider){const auto control=*dvbtSharedAddress(0x23f0);
    if(a<=control && uint64_t(a)+n>control)dvbtTimerControl({uint8_t(get(control,1)),uint8_t(knownBits(control,1)),0x23f0},tick);}
  if(fiqModel && fiqChanged && a<0x1f2033a0u && uint64_t(a)+n>0x1f203390u)fiqChanged();   // guest changed an FIQ mask word
  if(coproNotify && ((a<0x1f206800u && uint64_t(a)+n>0x1f206700u) || (a<=0x1f201fe0u && uint64_t(a)+n>0x1f201fe0u))) coproNotify(a,n,v);
  if(vifZeroInput_.enabled())for(auto config:VifZeroInput::configuration)
    if(a<=config && uint64_t(a)+n>config){updateVifZeroInput(tick);break;}
  if(candidatePmIrFifo_ && a<=0x1f007b45 && uint64_t(a)+n>0x1f007b45 &&
     (knownBits(0x1f007b45,1)&0x80) && (get(0x1f007b45,1)&0x80)){
    pmIrFifo_.clear();bytes_[storageKey(0x1f007b45)].known&=0x7f;
    event("pm_ir_fifo_clear",0x1f007b45,1,0x80,"original documented FIFO_CLR command emptied actual queue; pulse readback/timing remains unknown");
  }else if(candidatePmIrFifo_ && a<=0x1f007b45 && uint64_t(a)+n>0x1f007b45 && !(knownBits(0x1f007b45,1)&0x80)){
    pmIrFifo_.uncertainMutation();
    event("pm_ir_fifo_uncertain_control",0x1f007b45,1,0,"INVALID possible clear; nonempty queue state invalidated rather than guessed");
  }
  if(candidatePmIrFifo_ && a<=0x1f007b60 && uint64_t(a)+n>0x1f007b60 &&
     (knownBits(0x1f007b60,1)&1) && (get(0x1f007b60,1)&1)){
    pmIrFifo_.pop();bytes_[storageKey(0x1f007b60)].known&=0xfe;
    event("pm_ir_fifo_pop",0x1f007b60,1,1,"original write-one read pulse advances actual FIFO; key reads do not pop; pulse readback remains invalid");
  }else if(candidatePmIrFifo_ && a<=0x1f007b60 && uint64_t(a)+n>0x1f007b60 && !(knownBits(0x1f007b60,1)&1)){
    pmIrFifo_.uncertainMutation();
    event("pm_ir_fifo_uncertain_control",0x1f007b60,1,0,"INVALID possible read pulse; queue observation remains guarded");
  }
  if(candidateAudioIdma && a>=0x1f225a00 && a<0x1f225d00){
    auto base=a>=0x1f225c00?0x1f225c00u:0x1f225a00u;auto& port=audioIdma_[base==0x1f225c00];auto offset=a-base;
    if((offset==8 || offset==0x10) && n==2){
      if(knownBits(a,n)!=65535)throw std::runtime_error("audio IDMA address contains unknown bits");
      port.address(offset==0x10,uint16_t(v));
      event("audio_idma_address",a,n,v,offset==0x10?"original guest readback word address":"original guest upload word address");
    }else if(n==1 && (offset==8 || offset==9 || offset==0x10 || offset==0x11)){
      const bool read=offset>=0x10;const auto address=base+(read?0x10:8);
      if(knownBits(address,2)==65535)port.address(read,uint16_t(get(address,2)));
      else port.invalidateAddress(read);
      event("audio_idma_address_byte",a,n,v,
        "original low/high address latch write; cursor installed only when both bytes known; encoded memory-selection bit retained");
    }else if((offset==4 || offset==5) && n==1){
      if(knownBits(a,n)!=255)throw std::runtime_error("audio IDMA payload contains unknown bits");
      const auto committed=port.writeAddress();
      if(port.data(offset-4,uint8_t(v)) && exploratoryAudioDsp && base==0x1f225a00 && committed && *committed==0)seDspBootPending_=true;
      if(port.writeAddress()!=committed)event("audio_idma_word_upload",a,3,v,"original four byte-port phases committed one 24-bit word; no DSP execution or readiness");
    }else if(offset==0 && n==1 && port.command(uint8_t(v),uint8_t(knownBits(a,n)),
        decDspMemory && base==0x1f225c00 && port.readAddress()?decDspMemory(*port.readAddress()):std::nullopt)){
      event("audio_idma_read_request",a,n,v,"original request copied addressed uploaded word to readback lanes; unwritten data remains unknown");
    }
  }
  if(decDspWrite && a>=0x1f225c00 && a<0x1f225e00)decDspWrite(a-0x1f225c00,n);
  if(candidateAvdMcuProgram && (a==0x1f2068c1 || a==0x1f2068c5 || a==0x1f2068c8 || a==0x1f2068c9 || a==0x1f2068d8)){
    if(n!=1)throw std::runtime_error("AVD MCU programming requires byte access");
    auto cursor=avdMcuProgram_.cursor();
    auto start=avdMcuProgram_.write(a-0x1f2068c0,uint8_t(v),uint8_t(knownBits(a,n)));
    if(exploratoryAvdHostResetEmpty && a==0x1f2068c1 && avdMcuProgram_.held()){
      auto& command=bytes_[storageKey(0x1f206bb8)];
      command.value=uint8_t(command.value&~0x0c);command.known|=0x0c;++avdHostRequestLatchResets;
      event("exploratory_avd_host_request_reset",0x1f206bb8,1,command.value,
        "UNVERIFIED nonretained host-request latch reset tied to actual guest MCU hold; only bits 0C become reset-empty; bank/payload untouched; no request serviced or ready/completion generated");
    }
    if(a==0x1f2068d8)event("avd_mcu_program_write",a,n,v,"actual original MIPS program-port upload; address="+std::to_string(cursor));
    if(start){
      event("avd_mcu_start_request",a,n,v,exploratoryAvdMcuStartup?
        "original guest releases uploaded program; bounded standard 8052 startup experiment, no ready/ack/status inferred":
        "original guest releases program execution; auxiliary AVD CPU/hardware not yet executing, no ready/ack/status response inferred");
      if(exploratoryAvdMcuStartup){
        avdMcuSuspended_=false;avdMcuBoundaryReason_.clear();
        avdMcuCpu_.instructionText=avdInstructionText;
        avdMcuCpu_.instruction=[this](uint16_t pc,uint8_t opcode,const std::string& text){
          // Without a trace/replay the event has no observable effect except the side-effect generation counter: skip the string work.
          if(!avdInstructionText){if(orSideEffects)orSideEffects(1);return;}
          event("avd_mcu_instruction",pc,1,opcode,"original AVD uploaded code: "+text);
        };
        avdMcuCpu_.external=[this](uint16_t address,bool write,uint8_t value){
          event("avd_mcu_external_unresolved",address,1,value,
            std::string(write?"write":"read")+" from original AVD MCU; PC="+std::to_string(avdMcuCpu_.pc())+"; XDATA wiring/effects unverified, no transaction completed");
        };
        avdMcuCpu_.specialRegister=[this](uint8_t address,bool write,uint8_t value){
          event("avd_mcu_sfr_unresolved",address,1,value,std::string(write?"write":"read")+"; original AVD nonstandard SFR remains unmodeled");
        };
        if(exploratoryAvdSharedRun){
          if(!avdDispatchDivider || !avdInstructionBudget)throw std::runtime_error("invalid AVD diagnostic scheduler configuration");
          avdMcuBus_.event=[this](const auto& k,auto a,auto n,auto v,const auto& d){
            if(atvSignalNow()&&k=="avd_event_ack_clear_only")atvEventByte_&=uint8_t(v);
            event(k,a,n,v,d);};
          avdMcuBus_.sharedRead=[this](uint32_t a){
            if(atvSignalNow())if(auto signal=atvSharedRead(a))return *signal;
            VdByte v{uint8_t(get(a,1)),uint8_t(knownBits(a,1)),0};
            if(exploratoryAvdNoSyncEvents_ && !atvSignalNow() && a==0x1f206bf8){v.value&=uint8_t(~0x05);v.known|=0x05;}
            if(diagnosticAvd11dbBit7_>=0 && a==0x1f206bb5){v.value=uint8_t((v.value&~0x80)|(diagnosticAvd11dbBit7_<<7));v.known|=0x80;}
            return v;};
          avdMcuBus_.sharedWrite=[this](uint32_t a,VdByte v){bytes_[storageKey(a)]={v.value,v.known};};
          if(diagnosticAvdDeferredStartup)avdMcuBus_.configureDeferredStartup();
          avdMcuCpu_.busRead=[this](uint16_t a){return avdMcuBus_.read(a);};
          avdMcuCpu_.busWrite=[this](uint16_t a,VdByte v){return avdMcuBus_.write(a,v);};
          avdMcuCpu_.unsupportedSfrWrite=[this](uint8_t a,VdByte v){return avdMcuBus_.deferSfr(a,v);};
          avdMcuCpu_.standardInterrupts=true;
          avdMcuCpu_.symbolicCodeTables=diagnosticAvdSymbolicCodeTables;
          avdMcuBus_.symbolicTableConfiguration=diagnosticAvdSymbolicCodeTables;
        }
        avdMcuCpu_.resetProgram(avdMcuProgram_);avdTick_=tick;
        if(!exploratoryAvdSharedRun)try{
          // Bounded startup diagnostic only: no unsupported clock ratio or
          // peripheral reset value is installed. Stop at the first boundary.
          for(unsigned i=0;i<10000;++i)avdMcuCpu_.step();
          throw std::runtime_error("AVD startup diagnostic budget exhausted");
        }catch(const VdHardwareBoundary& boundary){
          avdMcuBoundaryReason_=boundary.what();
          if(!exploratoryAvdSuspendedBoundary)throw;
          avdMcuSuspended_=true;
          event("exploratory_avd_boundary_suspension",0,0,avdMcuCpu_.pc(),
            "original AVD CPU stopped with no peripheral side effect/acknowledgment: "+avdMcuBoundaryReason_);
        }
      }
    }
  }
  // HYPOTHESIS (Blaupunkt OKbin scan start, 2026-12-06): releasing the demodulator MCU reset (0x1F206900 written 0; original 805DEDE8 asserts 1 first) lets the
  // internal DVB MCU boot, after which its mailbox command byte (0x1F224C00) reads 0xFF (idle/acknowledged) - the value 805E24E0 polls for.
  if(dtvDemodModel && a==0x1f206900 && n==1 && v==0)livePut(0x1f224c00,0xff);
  if(candidateVdMcuProgram && (a==0x1f206900 || a==0x1f206901 || a==0x1f206905 ||
      a==0x1f206908 || a==0x1f206909 || a==0x1f206918)){
    if(n!=1 || knownBits(a,n)!=255)throw std::runtime_error("VD MCU program control/data requires fully known byte access");
    auto cursor=vdMcuProgram_.cursor();auto irqs=vdMcuProgram_.interruptRequests;
    auto start=vdMcuProgram_.write(a-0x1f206900,uint8_t(v));
    if(vdMcuProgram_.interruptRequests!=irqs){
      event("mcu_mailbox_doorbell",a,n,v,"original mailbox command precedes high/low interrupt request pulse; pending request retained; MCU routing/acknowledgment not fabricated");
      if(exploratoryVdSharedRun && vdMcuCpu_.running() && (vdFiqMask_.known&4) && !(vdFiqMask_.value&4))
        vdMcuCpu_.requestInt0();
    }
    if(a==0x1f206918)event("vd_mcu_program_write",a,n,v,"original guest program-port upload; address="+std::to_string(cursor));
    if(start){
      event("vd_mcu_start_request",a,n,v,exploratoryVdMcuStartup?
        "original program readback complete; bounded original 8051/8052 startup experiment; no ready response fabricated":
        "original DVB-T program readback complete; auxiliary CPU execution disabled; no ready response fabricated");
      if(exploratoryVdMcuStartup && !dtvDemodModel){   // the DVB-T mailbox model answers instead of the original 8051
        bindVdCallbacks();
        vdMcuSuspended_=false;vdMcuBoundaryReason_.clear();
        try{
          if(exploratoryVdSharedRun){
            // A CPU reset does not write external RAM. In particular, the
            // original driver resets the MCU again after loading DSP parameters.
            // Retain guest-written bytes and their validity; a fresh board's
            // XRAM is still wholly unknown, never a fabricated zero default.
            vdMcuCpu_.standardInterrupts=true;vdFiqMask_={};
            vdMcuCpu_.resetProgram(vdMcuProgram_);vdTick_=tick;
          }else vdMcuCpu_.startup(vdMcuProgram_);
        }
        catch(const VdHardwareBoundary& boundary){
          if(!exploratoryVdSuspendedBoundary)throw;
          vdMcuSuspended_=true;vdMcuBoundaryReason_=boundary.what();
          event("exploratory_vd_boundary_suspension",a,n,v,
            "EXPLORATORY stalled auxiliary device: pending transaction has no effect/completion/reply; original MIPS store can retire; "+vdMcuBoundaryReason_);
        }
      }
      if(!vdMcuSuspended_ && !exploratoryVdSharedRun)throw std::runtime_error("MCU reset released after genuine program upload/readback; original auxiliary CPU execution unsupported");
    }
  }
  if((exploratorySarFullscale_ || exploratoryScartIdGrounded_) && (a==0x1f002800 || a==0x1f002801 || a==0x1f002804)){
    sar_.configure(uint8_t(get(0x1f002800,1)),uint8_t(knownBits(0x1f002800,1)),
      uint8_t(get(0x1f002801,1)),uint8_t(knownBits(0x1f002801,1)),
      uint8_t(get(0x1f002804,1)),uint8_t(knownBits(0x1f002804,1)),tick);
  }
  if(a==0x1f204b10 && n==2)scart_.configure(uint16_t(get(a,n)),uint16_t(knownBits(a,n)));
  if(exploratoryIrDmaReset_ && a==0x1f206e3d && n==1 && knownBits(a,1)==255 && v==0x82){
    for(auto field:{0x1f206e70u,0x1f206e71u,0x1f206e74u,0x1f206e75u,0x1f206e78u})
      if(knownBits(field,1)!=255)throw std::runtime_error("IR DMA descriptor contains unknown bits");
    if(!(knownBits(0x1f206e39,1)&1))throw std::runtime_error("IR DMA MIU selection unknown");
    uint32_t address=(get(0x1f206e70,1)|(get(0x1f206e71,1)<<8)|(get(0x1f206e74,1)<<16))<<3;
    address+=(get(0x1f206e39,1)&1)?0x08000000:0;
    unsigned capacity=get(0x1f206e75,1)|(get(0x1f206e78,1)<<8);
    irDma_.configure(address,capacity);
    event("exploratory_ir_dma_configure",address,48,capacity,"original buffer fields committed; HYPOTHETICAL command 82h starts/reset-empty capture ring; no captured pulses or keys invented");
  }
  if(candidateTsp && n==2) {
    if(a==0x1f202be8 && (knownBits(a,2)&4) && (v&4) &&
       (previousTspKnown&4) && !(previousTspControl&4)) {
      if(knownBits(0x1f202be0,2)!=0xffff || knownBits(0x1f202be4,2)!=0xffff ||
         (knownBits(0x1f202c1c,2)&15)!=15 || !dramRead)
        throw std::runtime_error("TSP firmware DMA descriptor/address high bits or DRAM backend unknown");
      tspDownloadSource_=(get(0x1f202be0,2)<<tspDmaShift)|((get(0x1f202c1c,2)&15)<<(tspDmaShift+16));
      auto length=get(0x1f202be4,2)<<2;
      auto payload=dramRead(tspDownloadSource_,length);
      if(payload.size()!=length)throw std::runtime_error("TSP firmware DMA source unavailable");
      tspDownload_.start(payload,tick);
      event("tsp_firmware_download_request",tspDownloadSource_,length,0,
          "original start edge; source[21:6]+high[25:22], NUM[17:2]; bounded guest RAM payload captured for QMEM transfer, no completion fabricated");
    }
    if(a==0x1f202be8 && (knownBits(a,2)&1) && (v&1) &&
       (previousTspKnown&1) && !(previousTspControl&1))
      {
        if(!exploratoryTspCpu_)throw std::runtime_error("TSP OpenRISC auxiliary CPU execution/address mapping unsupported; no alive/firmware response fabricated");
        if(!tspDownload_.done() || (knownBits(a,2)&0x3002)!=0x3002 || (v&0x3000) || !(v&2))
          throw std::runtime_error("OpenRISC enable before download/reset/endianness configuration");
        tspCpu_.reset(0x100);tspCpuTick_=tick;
        event("exploratory_or1k_enable",a,n,v,"HYPOTHETICAL reset PC 100, SR 8001, zero unprogrammed QMEM fields, little-endian buses, configured auxiliary dispatch divider; no alive response supplied");
      }
    if(exploratoryTspCpu_ && a==0x1f202be8 &&
       (((knownBits(a,2)&1)&&!(v&1)) || ((knownBits(a,2)&2)&&!(v&2))))tspCpu_.halt();
    if(a==0x1f202b20 && (knownBits(a,2)&0xff)==0xff && (v&1)) {
      auto command=v&0xff;
      if(command!=0x21 && command!=0x23)
        throw std::runtime_error("TSP indirect command unsupported; no borrowed Titania3 opcode response");
      if(!tsp_.known() || tsp_.held())throw std::runtime_error("TSP indirect access before known experimental reset release");
      auto target=tspSelectedTarget();
      if(stcRunning && command==0x21 && (target==0x420488 || target==0x420490)) {
        const uint64_t ticks=stc(tick);const auto word=uint32_t(target==0x420488?ticks:(ticks>>32)&1);
        for(unsigned i=0;i<4;++i)bytes_[tspPayloadKey(target,i)]={uint8_t(word>>(8*i)),255};
      }
      std::optional<OrWord> packetRead;
      if(candidateTspPackets && command==0x21)packetRead=tspTransport.read(target/2);
      for(unsigned lane=0;lane<4;++lane) {
        auto key=tspPayloadKey(target,lane);
        auto port=(command==0x21?0x1f202b34u:0x1f202b2cu)+(lane>=2?4:0)+(lane&1);
        if(command==0x21) {
          if(packetRead)bytes_[port]={uint8_t(packetRead->value>>(8*lane)),uint8_t(packetRead->known>>(8*lane))};
          else{auto it=bytes_.find(key);bytes_[port]=it==bytes_.end()?RiuByte{}:it->second;}
        } else bytes_[key]=bytes_[port];
      }
      if(stcRunning && command==0x23 && (target==0x420488 || target==0x420490)) {
        const uint64_t now=stc(tick),word=tspRawWord(target/2).value;
        stcBase_=target==0x420488?(now&~0xffffffffull)|word:(now&0xffffffffull)|(word&1)<<32;stcSetAt_=tick;
      }
      if(candidateTspPackets && command==0x23)tspTransport.write(target/2,tspRawWord(target/2));
      if(command==0x21){tspReadTarget_=target;++tspIndirectReads_;}
      else ++tspIndirectWrites_;
      event(command==0x21?"tsp_indirect_read":"tsp_indirect_write",target,4,
        get(command==0x21?0x1f202b34:0x1f202b2c,2)|(get(command==0x21?0x1f202b38:0x1f202b30,2)<<16),
        "original address>>1 and 21h/23h command transport; unknown filter bits retain internal-register provenance; no filter reset values invented");
    }
    if(a==0x1f202be8 && tsp_.control(uint16_t(v),uint16_t(knownBits(a,2))))
      event("exploratory_tsp_reset",a,n,v,"HYPOTHETICAL active-low engine control bit1 reset coupling; queue emptied by original reset write, not by status reads");
    if(a==0x1f202bfc && tsp_.commandReset(uint16_t(v),uint16_t(knownBits(a,2)))) {
      tspFileIn.reset();
      event("tsp_cmdq_reset",a,n,v,"original HAL command-queue reset bit11 asserted; pending work discarded by reset, not completed");
    }
    if(a==0x1f202af8 && (knownBits(a,2)&1) && (v&1)) {
      auto address=get(0x1f202ae8,2)|(get(0x1f202aec,2)<<16);
      auto size=get(0x1f202af0,2)|(get(0x1f202af4,2)<<16);
      if((knownBits(0x1f202ae8,2)|(knownBits(0x1f202aec,2)<<16))!=0xffffffffu ||
         (knownBits(0x1f202af0,2)|(knownBits(0x1f202af4,2)<<16))!=0xffffffffu)
        throw std::runtime_error("TSP file-in descriptor contains unknown bits");
      if(tspFileInPacket) {   // EXPLORATORY file input: blocks wait in the command queue until the decoders have room; the player reads the queue count (0x83360, 0x8B214)
        if(!tsp_.known() || tsp_.held() || !dramRead || !size || address>=0x10000000u || size>0x10000000u-address)
          throw std::runtime_error("TSP file-in block outside DRAM or before the TSP reset was released");
        const unsigned stride=(knownBits(0x1f202b14,1)&1) && (get(0x1f202b14,1)&1)?get(0x1f202c20,1)+1:188;
        if(stride<188)throw std::runtime_error("TSP file-in packet size below 188 bytes");
        if(tspFileIn.queue.size()<TspQueue::capacity)tspFileIn.queue.push_back({address,size,stride});
        else { ++tspFileIn.refused; event("tsp_filein_refused",address,stride,size,"command queue full: block lost, hardware behaviour unknown"); }
        put(0x1f202af8,2,v&~1u);
        event("tsp_filein_block",address,stride,size,"EXPLORATORY file input: packets go through the guest's PID filters");
        tspFileInService(tick);
        return;
      }
      tsp_.submit({address,size,uint16_t(v),tick});
      event("tsp_filein_submit",address,4,size,"guest descriptor retained pending; TS DMA/demux execution unsupported");
      tsp_.execute(tick);
    }
  }
  if(candidateGe && GeQueue::aperture(a)) {
    if(n!=2 || (a&3))throw std::runtime_error("GE controller requires corroborated halfword register lanes");
    if(a==0x1f20501c)throw std::runtime_error("GE queue status is hardware-owned, not a writable latch");
    if(a==0x1f205000){geReg0Writes.push_back({pc,uint16_t(v)});if(geReg0Writes.size()>12)geReg0Writes.pop_front();}
    if(a==0x1f205004 && (knownBits(a,2)&2) && (v&2))
      throw std::runtime_error("GE virtual command memory transport unsupported; no fabricated VCmd completion");
    std::function<void()> raster;
    std::optional<GeI2Glyph> glyph;
    GeBlendCopy copyPlan;
    if(candidateGeBitBlt && exploratoryGeI2Glyph && a==0x1f205180 && v==0x0040 && knownBits(a,2)==0xffff){
      try{
        glyph=GeI2Glyph::decode(0x0040,[&](unsigned index){auto address=0x1f205000+4*index;
          return geRegPair(address);},dramRead,exploratoryGeHeight5Full);
      }catch(const std::exception&){glyph.reset();}   // not this request class: the ordinary guarded path decides
    }
    if(glyph){
      raster=[this,g=*glyph]{
        g.execute(dramRead,dramWritable,dramWrite);
        ++geI2Glyphs;
        auto count=g.left>g.right?0u:(g.right-g.left+1)*(g.bottom-g.top+1);
        geI2GlyphPixels+=count;
        event("exploratory_ge_i2_glyph_retired",g.destination,g.destinationPitch,count,
          "EXPLORATORY, NOT TITANIA4-VERIFIED: I2 glyph, hypotheses H1..H5 (ARGB8888 palette low-half-first, MSB-first 2-bit packing, RGB key range, source-over alpha with rounding to nearest, height-5 rows blank)");
      };
    }else if(candidateGeBitBlt && exploratoryGeBlendCopy && a==0x1f205180 && v==0x0040 && knownBits(a,2)==0xffff && [&]{
        try{
          copyPlan=GeBlendCopy::decode(0x0040,[&](unsigned index){auto address=0x1f205000+4*index;
            return geRegPair(address);},dramRead,exploratoryGeHeight5Full,exploratoryGeCopySnapshot,exploratoryGePitchWrap);
          return true;
        }catch(const std::exception& error){copyRefusal_=error.what();return false;}
      }()){
      raster=[this,g=copyPlan]{
        // Animation/presentation trace: what this guest copy changes, measured against the destination before the write.
        uint64_t changed=0,nonBlack=0;
        std::string fb1,fb2;
        if(g.left<=g.right){
          try{
            uint32_t width=(g.right-g.left+1)*2;
            for(uint32_t y=0;y<=g.bottom-g.top;++y){
              auto old=dramRead(g.destination+(g.top+y)*g.destinationPitch+g.left*2,width);
              const auto& row=g.sourceRows[y];
              for(uint32_t x=0;x<width;x+=2){
                uint16_t o=uint16_t(old[x]|(old[x+1]<<8)),w=uint16_t(row[x]|(row[x+1]<<8));
                changed+=o!=w;nonBlack+=(w&0x7fff)!=0;
              }
            }
          }catch(const std::exception&){changed=nonBlack=UINT64_MAX;}
        }
        g.execute(dramWritable,dramWrite);
        try{
          auto surface=[&](uint32_t base,uint32_t pitch){
            std::vector<uint8_t> all;all.reserve(size_t(pitch)*248);
            for(uint32_t y=0;y<248;++y){auto row=dramRead(base+y*pitch,pitch);all.insert(all.end(),row.begin(),row.end());}
            return sha256(all);
          };
          fb1=surface(g.source-g.srcY*g.sourcePitch,g.sourcePitch);
          fb2=surface(g.destination,g.destinationPitch);
        }catch(const std::exception&){fb1=fb2="unavailable";}
        if(geBlendCopyLog.size()<256)
          geBlendCopyLog.push_back("{\"index\":"+std::to_string(geBlendCopies+1)+",\"source\":"+std::to_string(g.source)+",\"destination\":"+std::to_string(g.destination)+
            ",\"src_xy\":["+std::to_string(g.srcX)+","+std::to_string(g.srcY)+"],\"dest_rect\":["+std::to_string(g.left)+","+std::to_string(g.top)+","+std::to_string(g.right)+","+std::to_string(g.bottom)+
            "],\"changed_words\":"+std::to_string(changed)+",\"non_black_words\":"+std::to_string(nonBlack)+",\"fb1_sha256\":\""+fb1+"\",\"fb2_sha256\":\""+fb2+"\"}");
        ++geBlendCopies;if(g.wrapped)++geBlendCopyPitchWraps;
        auto count=g.left>g.right?0u:(g.right-g.left+1)*(g.bottom-g.top+1);
        geBlendCopyPixels+=count;
        event("exploratory_ge_blend_copy_retired",g.destination,g.destinationPitch,count,
          "EXPLORATORY, NOT TITANIA4-VERIFIED: ARGB1555->C copy with blend coefficient ONE read as replace (reg 11 low byte 0 = ONE, Marlon numbering); word unchanged; hidden height-5 rows verified to leave the destination unchanged"+
          std::string(g.wrapped?"; HYPOTHESIS B5: rectangle ends past the destination pitch, row tails written linearly into the next row":""));
      };
    }else if(candidateGeBitBlt && exploratoryGeUniformStretch>=0 && a==0x1f205180 && (v==0x8040 || v==0xc040)){
      if(knownBits(a,2)!=0xffff)throw std::runtime_error("GE command contains unknown bits");
      auto registers=[&](unsigned index){auto address=0x1f205000+4*index;
        return geRegPair(address);};
      GeStretchRequest request;
      try{request=GeStretchRequest::decode(uint16_t(v),registers);}
      catch(const std::exception& error){
        // Observation only (the thrown text below is a tested contract): keep why the decoder refused and the programmed GE registers in the summary.
        guardedStretchDetail_=std::string("stretch decode refused (cmd ")+std::to_string(unsigned(v&0xffff))+"): "+error.what()+"; GE registers (index=value, known mask if partial):";
        char buffer[48];
        for(unsigned index=0;index<0x80;++index){
          auto address=0x1f205000+4*index;auto value=get(address,2),known=knownBits(address,2);
          if(!known)continue;
          if(known==0xffff)snprintf(buffer,sizeof buffer," %02X=%04X",index,value&0xffff);
          else snprintf(buffer,sizeof buffer," %02X=%04X/k%04X",index,value&0xffff,known&0xffff);
          guardedStretchDetail_+=buffer;
        }
        event("ge_stretch_request_guarded",a,n,v,"GUARDED, not executed: "+guardedStretchDetail_);
        throw std::runtime_error("GE BitBlt stretch/filter/mode unsupported");
      }
      if(exploratoryGeYuvStretch && request.sourceFormat==0x0e && (request.destinationFormat==0x0e || request.destinationFormat==0x0c)){
        GeYuvStretch yuv;
        try{yuv=GeYuvStretch::decode(request,dramRead);}
        catch(const std::exception& error){
          guardedStretchDetail_=request.describe()+"; exploratory YUV stretch refused: "+error.what();
          event("ge_stretch_request_guarded",a,n,v,"GUARDED, not executed: "+guardedStretchDetail_);
          throw std::runtime_error("GE BitBlt stretch/filter/mode unsupported");
        }
        raster=[this,yuv]{
          yuv.execute(dramWritable,dramWrite);
          ++geYuvStretches;
          auto count=yuv.empty?0u:(yuv.right-yuv.left+1)*(yuv.bottom-yuv.top+1);
          geYuvStretchPixels+=count;
          event("exploratory_ge_yuv_stretch_retired",yuv.destination,yuv.pitch,count,
            "EXPLORATORY, NOT TITANIA4-VERIFIED: packed YUV422 (Y0 U Y1 V assumed) nearest stretch; chroma pair from the nearest source pair of the pair's first pixel; no dither/blend/key");
        };
      }else{
      GeUniformStretch plan;
      try{
        plan=GeUniformStretch::decode(request,exploratoryGeUniformStretch==0?GeUniformStretch::Alpha::OpaqueSource:GeUniformStretch::Alpha::AlphaBit,dramRead,exploratoryGeNearestStretch);
      }catch(const std::exception& error){
        guardedStretchDetail_=request.describe()+"; exploratory uniform model refused: "+error.what();
        event("ge_stretch_request_guarded",a,n,v,"GUARDED, not executed: "+guardedStretchDetail_);
        throw std::runtime_error("GE BitBlt stretch/filter/mode unsupported");
      }
      raster=[this,plan]{
        plan.execute(dramWritable,dramWrite);
        ++geUniformStretches;if(plan.sampled)++geNearestStretches;
        auto count=plan.empty?0u:(plan.right-plan.left+1)*(plan.bottom-plan.top+1);
        geUniformStretchPixels+=count;
        event("exploratory_ge_uniform_stretch_retired",plan.destination,plan.pitch,count,
          "EXPLORATORY, NOT TITANIA4-VERIFIED: single-colour source (sampling/filter cannot matter); alpha hypothesis "+
          std::string(exploratoryGeUniformStretch==0?"opaque-source (alpha bit ignored, constant alpha FF)":"alpha-bit (clear = transparent)")+"; dither assumed no-op; pixel "+std::to_string(plan.pixel));
      };
      }
    }else if(candidateGeBitBlt && a==0x1f205180 && (v&0x70)==0x40){
      if(knownBits(a,2)!=0xffff)throw std::runtime_error("GE command contains unknown bits");
      if(v==0x8040 || v==0xc040){
        // Guarded: report what the original library programmed, without executing or guessing any pixel.
        std::string detail;
        try{
          detail=GeStretchRequest::decode(uint16_t(v),[&](unsigned index){auto address=0x1f205000+4*index;
            return geRegPair(address);}).describe();
        }catch(const std::exception& error){
          detail=std::string("stretch decode refused: ")+error.what()+"; GE registers (index=value, known mask if partial):";
          char buffer[48];
          for(unsigned index=0;index<0x80;++index){
            auto address=0x1f205000+4*index;auto value=get(address,2),known=knownBits(address,2);
            if(!known)continue;
            if(known==0xffff)snprintf(buffer,sizeof buffer," %02X=%04X",index,value&0xffff);
            else snprintf(buffer,sizeof buffer," %02X=%04X/k%04X",index,value&0xffff,known&0xffff);
            detail+=buffer;
          }
        }
        // The exact boundary text is a tested contract; the decode travels in a trace event instead.
        guardedStretchDetail_=detail;
        event("ge_stretch_request_guarded",a,n,v,"GUARDED, not executed: "+detail);
        throw std::runtime_error("GE BitBlt stretch/filter/mode unsupported");
      }
      GeBitBlt plan;
      try{
        plan=GeBitBlt::decode(uint16_t(v),[&](unsigned index){auto address=0x1f205000+4*index;
          return geRegPair(address);},exploratoryGeYuvStretch,exploratoryGeHeight5Full,exploratoryGePitchWrap);
      }catch(const std::exception& error){
        // Observation only: the exact exception text is a tested contract; the register file travels in the summary.
        guardedStretchDetail_=std::string("plain-BitBlt decode refused (cmd ")+std::to_string(unsigned(v&0xffff))+"): "+error.what()+(copyRefusal_.empty()?"":"; exploratory blend-copy refused: "+copyRefusal_)+"; GE registers (index=value):";
        char buffer[40];
        for(unsigned index=0;index<0x80;++index){
          auto address=0x1f205000+4*index;auto value=get(address,2),known=knownBits(address,2);
          if(!known)continue;
          if(known==0xffff)snprintf(buffer,sizeof buffer," %02X=%04X",index,value&0xffff);
          else snprintf(buffer,sizeof buffer," %02X=%04X/k%04X",index,value&0xffff,known&0xffff);
          guardedStretchDetail_+=buffer;
        }
        throw;
      }
      raster=[this,plan]{
        plan.execute(dramRead,dramWritable,dramWrite);++geBitBlts;if(plan.wrapped)++geBitBltPitchWraps;if(plan.inverted)++geBitBltInvertedSkips;
        auto count=plan.empty?0u:(plan.right-plan.left+1)*(plan.bottom-plan.top+1);
        geBitBltPixels+=count;
        event("ge_bitblt_retired",plan.destination,plan.pitch,count,
          plan.bpp==1 ? "original command 0040: I8 indices copied unchanged; MIU selector decoded; height-minus-five may use the explicitly enabled full-height hypothesis; no palette conversion or GOP enable assumed" :
          "original command 0040: known plain same-format RGB565/ARGB8888 copy; no stretch, format C or GOP enable assumed");
      };
    }else if(candidateGeRectFill && exploratoryGeLine && a==0x1f205180 && v==0x10){
      if(knownBits(a,2)!=0xffff)throw std::runtime_error("GE command contains unknown bits");
      GeLine plan;
      try{
        plan=GeLine::decode(uint16_t(v),[&](unsigned index){auto address=0x1f205000+4*index;
          return geRegPair(address);},exploratoryGeFillIgnoredReg00);
      }catch(const std::exception& error){
        guardedStretchDetail_=std::string("line decode refused (cmd 16): ")+error.what()+"; GE registers (index=value):"+geRegisterFile()+geReg0History();
        throw;
      }
      raster=[this,plan]{
        plan.execute(dramWritable,dramWrite);
        ++geLines;
        auto count=plan.empty?0u:(plan.x1-plan.x0+1)*(plan.y1-plan.y0+1);
        geLinePixels+=count;
        event("exploratory_ge_line_retired",plan.destination,plan.pitch,count,
          "EXPLORATORY, NOT TITANIA4-VERIFIED: axis-aligned one-pixel line (command 0x10), colour quantized like the exploratory format-C fill; slopes, patterns, blending and gradients are not modeled");
      };
    }else if(candidateGeRectFill && a==0x1f205180){
      if(knownBits(a,2)!=0xffff)throw std::runtime_error("GE command contains unknown bits");
      GeRectFill plan;
      try{
        plan=GeRectFill::decode(uint16_t(v),[&](unsigned index){auto address=0x1f205000+4*index;
          return geRegPair(address);},exploratoryGeI8Fill,exploratoryGeFillIgnoredReg00,exploratoryGeGradientFill);
      }catch(const std::exception& error){
        guardedStretchDetail_=std::string("rect-fill decode refused (cmd ")+std::to_string(unsigned(v&0xffff))+"): "+error.what()+"; GE registers (index=value):"+geRegisterFile()+geReg0History();
        throw;
      }
      raster=[this,plan]{
        plan.execute(dramWritable,dramWrite);
        if(plan.gradient){
          ++geGradientFills;
          event("exploratory_ge_gradient_fill_retired",plan.destination,plan.pitch,plan.empty?0u:(plan.right-plan.left+1)*(plan.bottom-plan.top+1),
            "EXPLORATORY, NOT TITANIA4-VERIFIED: 7.12 per-channel steps from the original delta routine; accumulation origin, truncation and ARGB1555 quantization assumed");
          return;
        }
        if(plan.indexed){
          ++geI8Fills;
          auto cnt=plan.empty?0u:(plan.right-plan.left+1)*(plan.bottom-plan.top+1);
          geI8FillPixels+=cnt;
          event("exploratory_ge_i8_fill_retired",plan.destination,plan.pitch,cnt,
            "EXPLORATORY, NOT TITANIA4-VERIFIED: destination format 4 is 1 byte/pixel (original format table 80525E28); the index is assumed to be the low byte of colour registers 70/71; palette not applied");
          return;
        }
        ++geRectangles;
        auto count=plan.empty?0u:(plan.right-plan.left+1)*(plan.bottom-plan.top+1);
        geRasterPixels+=count;
        event("ge_rectangle_retired",plan.destination,plan.pitch,count,
          "original command 0030: known plain RGB565/ARGB8888 rectangle written to guest RAM; no GOP enable or UI generated");
      };
    }
    if(!ge_.submit(uint16_t((a-0x1f205000)/4),uint16_t(v),tick,std::move(raster))) {
      stopReason="GE submission requires known initial occupancy and available queue capacity";
      event("blocked_write",a,n,v,stopReason);return;
    }
    event("ge_queue_submit",a,n,v,a==0x1f205180?
      "validated original raster request queued; no completion until actual guest RAM effects":
      "guest parameter register submission; two experimental timed stages; no raster operation retired");
  }
  if(exploratoryGopResetWindows_ && a==0x1f203e00 && n==2 &&
      (gopBank()==0 || gopBank()==3) && (knownBits(a,n)&1)){
    unsigned plane=gopBank()/3;
    if(v&1){
      if(!gopResetHeld_[plane]){
        ++gopResetPulses_;auto bank=plane?4u:1u;auto windows=plane?2u:4u;
        for(unsigned w=0;w<windows;++w){auto &b=bytes_[0x80000000u+(bank<<10)+w*0x80];
          b.value&=0xfe;b.known|=1;
          if(exploratoryGopVsyncLatch){auto &active=gopActive_[0x80000000u+(bank<<10)+w*0x80];active.value&=0xfe;active.known|=1;}}
        event("exploratory_gop_reset_windows",gopBank(),2,v,"HYPOTHETICAL original top-bank bit0 reset pulse disables corresponding GWIN enable bits only; format/address/IRQ/other reset fields remain unknown");
      }
      gopResetHeld_[plane]=true;
    }else gopResetHeld_[plane]=false;
  }
  if(exploratoryGopPaletteDma && candidateGopPalette && a==0x1f203fe0 && n==2 &&
      gopBankKnown() && (gopBank()==0 || gopBank()==3) && (v&3)==3) {
    auto mode=get(0x1f203e14,2);
    if((knownBits(0x1f203e14,2)&0x3000)!=0x3000)throw std::runtime_error("GOP palette DMA mode unknown");
    if((mode&0x3000)==0x1000) {
      if(knownBits(0x1f203e18,2)!=0xffff || knownBits(0x1f203e1c,2)!=0xffff || !dramRead)
        throw std::runtime_error("GOP palette DMA descriptor unknown");
      auto descriptor=get(0x1f203e18,2);
      if(get(0x1f203e1c,2)>255)throw std::runtime_error("GOP palette DMA address exceeds MIU bank");
      auto source=0x08000000u|((descriptor&0xfe00)<<3)|(get(0x1f203e1c,2)<<19);
      auto length=((descriptor&0x1ff)+1)*8;
      auto bytes=dramRead(source,length);
      if(bytes.size()!=length)throw std::runtime_error("GOP palette DMA incomplete source");
      palette_.loadDma(gopBank(),bytes);
      event("exploratory_gop_palette_dma",source,length,gopBank(),
        "EXPLORATORY original eight-byte BGRA/index records; MIU1 source and immediate transfer timing assumed; no status or IRQ fabricated");
    }
  }
  if(candidateGopPalette && a==0x1f203e14 && n==2 && (gopBank()==0 || gopBank()==3)) {
    auto color=get(0x1f203e0c,2)|(get(0x1f203e10,2)<<16);
    auto known=knownBits(0x1f203e0c,2)|(knownBits(0x1f203e10,2)<<16);
    // Native cold boot: the interpreter recognises the original read-modify-write of register 5 (8053A210) and keeps the unwritten bits
    // unknown, so its palette model ignores the write; the native engine has no such provenance. A commit whose colour registers were never
    // written cannot define an entry: the entry stays undefined (no colour is invented) instead of stopping the machine.
    if(nativeColdBoot && (v&0x100) && known!=0xffffffffu){event("native_gop_palette_unknown_color_ignored",a,n,v,"native cold boot: palette pulse with never-written colour registers; entry left undefined");}
    else
    if(palette_.pulse(gopBank(),uint16_t(v),uint16_t(knownBits(a,2)),color,known))
      event("gop_palette_commit",gopBank()*256+(v&255),4,color,"original guest color/index and full register5 write pulse; no invented palette reset values");
  }
  if(a<=0x1f205e10 && a+n>0x1f205e10 && scBank()==0x1a) {
    // A command write does not prove the asynchronous capture completion.
    // Keep status bit 3 invalid until a real producer is established.
    bytes_[storageKey(0x1f205e10)].known &= uint8_t(~8u);
    if((knownBits(0x1f205e10,1)&4) && (get(0x1f205e10,1)&4))
      event("dlc_capture_request",0x1f205e10,1,v,"original capture-range request; completion/latch domain unverified");
  }
  // Bank-select writes do not manufacture interrupt or hardware write-ack
  // status. These fields have no producer model yet and remain unknown.
  if (a <= 0x1f203ffd && a + n > 0x1f203ffc) {
    for (unsigned i=0; i<n; ++i)
      if (a+i == 0x1f203ffc || a+i == 0x1f203ffd)
        bytes_[a+i].known &= 0x0f;
    if(exploratoryGopVsyncLatch){
      auto before=gopUpdate_.requests;
      bool force=gopUpdate_.write(uint16_t(get(0x1f203ffc,2)),uint16_t(knownBits(0x1f203ffc,2)),gopSyncEdge(tick));
      gopAckDirty_=true;
      if(gopUpdate_.requests!=before)
        event("exploratory_gop_update_request",0x1f203ffc,2,0x100,"original complete100h pulse; pending actual shadow-register latch; ACK bits are hardware-owned; global scope/sync domain provisional");
      if(force)latchGopRegisters(tick,"original complete200h force pulse");
      publishGopAck();
    }
  }
  if(a>=0x1f203e00 && a<0x1f203ffc && gopBankKnown() && gopLog.size()<12000)
    gopLog.push_back({tick,pc,'W',unsigned(gopBank()),unsigned(a-0x1f203e00),v,n});
  event("write", a, n, v, "recorded register storage; not a complete device");
  if(closingComb) {
    ++combRestoreCount_;
    event("exploratory_comb_restore_end",a,1,v,
      "original low snapshot restored; high preserved bits remain unknown; analogue side effects of intermediate write not validated");
    combRestore_.reset();
  }
  if(exploratoryDisplayClock && ((a>=0x1f205e04 && a<0x1f205e44) || a==0x1f20174c))
    updateOutputTiming(tick);
  if(a<=0x1f205f05 && uint64_t(a)+n>0x1f205f05 && scBank()==0x23 && pqSram_.known() &&
     (v&(1u<<(8*(0x1f205f05-a))))){
    if((knownBits(0x1f205f04,2)&3)!=3)
      throw std::runtime_error("PQ SRAM write-enable selection unknown");
    auto mode=get(0x1f205f04,2)&3;
    // Original 803C83BC disables both CPU write ports after the last entry,
    // retaining the sampled busy bit. No selected port means no NEW write;
    // the payload already captured by the preceding request stays pending.
    if(!mode){
      event("pq_sram_port_disable",a,n,v,"original write-enable clear; retained busy field does not submit another SRAM transaction; previously captured payload continues");
    }else{
    // The C writer updates only FFh, but that does not prove the preserved
    // ninth address bit irrelevant. Require it known too; upper C banks
    // remain unsupported rather than silently truncating their selector.
    constexpr auto addressMask=0x1ffu;
    if((knownBits(0x1f205f08,2)&addressMask)!=addressMask ||
       knownBits(0x1f205f0c,2)!=0xffff || knownBits(0x1f205f10,2)!=0xffff ||
       (knownBits(0x1f205f14,2)&255)!=255)
      throw std::runtime_error("PQ SRAM command contains unknown mode/address/payload");
    // Inspect bank00 reg03 without changing the guest bank selector.
    auto gate=bytes_.find(0x8100000d);
    if(gate==bytes_.end() || !(gate->second.known&0x10) || (gate->second.value&0x10))
      throw std::runtime_error("PQ SRAM write without known CPU port enable");
    auto lo=get(0x1f205f0c,2),hi=get(0x1f205f10,2),last=get(0x1f205f14,2);
    auto address=get(0x1f205f08,2)&addressMask;
    pqSram_.submit(mode,address,{uint8_t(lo),uint8_t(lo>>8),uint8_t(hi),uint8_t(hi>>8),uint8_t(last)},tick);
    event("pq_sram_submit",address,5,(lo|(hi<<16)),"original bank23 reg41 write strobe; fifth payload byte="+std::to_string(last&255)+"; plane="+std::to_string(mode==1?0:1));
    }
  }
  if (candidateGamma && a == 0x1f205fb4 && n == 1 && get(0x1f205e00, 1) == 0x10) {
    auto command = v & 0xe0;
    if ((knownBits(a, 1) & 0xe0) != 0xe0)
      throw std::runtime_error("gamma command contains unknown channel bits");
    if (command) {
      auto channel = command == 0x20 ? 0 : command == 0x40 ? 1 : 2;
      auto dataAddress = 0x1f205fb8u + channel * 4;
      if ((knownBits(0x1f205fb0, 2) & 0x3ff) != 0x3ff || (knownBits(dataAddress, 2) & 0xfff) != 0xfff)
        throw std::runtime_error("gamma transfer address/sample contains unknown bits");
      gamma_.write(uint8_t(command), get(0x1f205fb0, 2) & 0x3ff, get(dataAddress, 2) & 0xfff, tick);
      event("gamma_write", get(0x1f205fb0, 2) & 0x3ff, channel, get(dataAddress, 2) & 0xfff,
            "original channel strobe captured original 12-bit sample; RAM completion pending");
    }
  }
  if (candidateSpi && n == 2 && a >= 0x1f001000 && a < 0x1f001100) {
    auto off = a - 0x1f001000;
    if (off == 0 || off == 4 || (spi_.nor.writeSupport && (off == 8 || off == 0xc)) || off == 0x10 || off == 0x18 || off == 0x20 || off == 0x30 ||
        off == 0xa8) {
      spi_.flashByte = [this](uint32_t offset) { return flashRead(offset, 1).at(0); };
      spi_.nor.flashProgram = flashProgram;
      spi_.nor.flashErase = flashErase;
        spi_.busEvent = [this, a, n](const std::string &kind, uint32_t value) {
          event(kind, a, n, value, "CS-framed MSB-first SPI bus; CF output unknown unless explicit exploratory electrical input configured");
        };
      spi_.write(off, uint16_t(v), tick);
      event("spi_command", a, n, v,
            "original guest ISP FIFO/control command; delayed readiness, no invented response to "
            "unsupported opcodes");
      if (!spi_.error.empty())
        stopReason = spi_.error;
    }
  }
  if (candidateUtmi && n == 1) {
    if (a == 0x1f200e00 || a == 0x1f200f00)
      utmi_[a == 0x1f200f00].clock(uint8_t(v));
    if ((a == 0x1f207578 || a == 0x1f207478) && (knownBits(a, 1) & 1)) {
      utmi_[a == 0x1f207478].command(v & 1, tick);
      event(
          "utmi_calibration", a, n, v & 1,
          "guest CA_START transition; requires programmed clock and held start before completion");
    }
  }
  if (virtualRtc && n == 1 && (a == 0x1f002400 || a == 0x1f002600)) {
    auto index = unsigned(a == 0x1f002600);
    auto divider = get(a + 4, 2) | (get(a + 8, 2) << 16);
    auto load = get(a + 12, 2) | (get(a + 16, 2) << 16);
    bool dividerKnown = knownBits(a + 4, 2) == 0xffff && knownBits(a + 8, 2) == 0xffff;
    bool loadKnown = knownBits(a + 12, 2) == 0xffff && knownBits(a + 16, 2) == 0xffff;
    auto control = rtc_[index].command(uint8_t(v), tick, divider, dividerKnown, load, loadKnown);
    put(a, 1, control);
    if (!rtc_[index].error.empty())
      stopReason = rtc_[index].error;
    if (v & 16)
      event("rtc_snapshot", a, 1, control,
            "counter latched by original guest READ_EN command; no host wall clock");
  }
  if (candidateMiu && (a == 0x1f202400 || a == 0x1f200c00)) {
    auto index = unsigned(a == 0x1f200c00);
    constexpr uint32_t sequence[] = {0, 8, 12, 14, 31};
    if (v == 0) {
      miuSequence_[index] = 1;
      miuArmed_[index] = false;
    } else if (miuSequence_[index] < 5 && v == sequence[miuSequence_[index]]) {
      if (++miuSequence_[index] == 5) {
        miuArmed_[index] = true;
        miuReady_[index] = tick + 64;
        event("miu_init", a, n, v,
              "stock DRAM initialization command sequence accepted; ideal digital DRAM, no analog "
              "PHY timing model");
      }
    } else {
      miuArmed_[index] = false;
      miuSequence_[index] = 0;
    }
  }
  if (candidateMiu && a == 0x1f2025c0) {
    bistPending_ = false;
    if (v & 1) {
      auto mode = v & 0x1fff;
      if (mode != 3 && mode != 0x93 && mode != 0x95 && mode != 0x9b && mode != 0x99 &&
          mode != 0x97) {
        stopReason = "unsupported MIU BIST pattern command " + std::to_string(v);
        return;
      }
      for (auto field : {0x1f2025c4u, 0x1f2025c8u, 0x1f2025ccu, 0x1f2025d0u})
        if (knownBits(field, 2) != 0xffff) {
          stopReason = "MIU BIST requires guest-programmed address, length and pattern";
          return;
        }
      if (!(knownBits(0x1f2025e0, 2) & 0x8000)) {
        stopReason = "MIU BIST bank selection unknown";
        return;
      }
      uint64_t start = uint64_t(get(0x1f2025c4, 2)) * 4096;
      uint64_t length = (uint64_t(get(0x1f2025c8, 2)) | (uint64_t(get(0x1f2025cc, 2)) << 16)) * 16;
      bool second = (get(0x1f2025e0, 2) & 0x8000) != 0;
      if (start >= 0x08000000 || !length || length > 0x08000000 - start || !miuArmed_[second]) {
        stopReason = "MIU BIST range or initialized bank invalid";
        return;
      }
      auto address = uint32_t(start) + (second ? 0x08000000 : 0);
      auto pattern = uint16_t(get(0x1f2025d0, 2));
      // All five calibration commands perform destructive write/read tests.
      // This functional digital-memory model tests the programmed pattern and
      // its complement; exact silicon pattern generators/PHY eye are unresolved.
      bool pass = dramTest(address, size_t(length), pattern);
      if (mode != 3)
        pass = dramTest(address, size_t(length), uint16_t(~pattern)) && pass;
      bistResult_ = 0x8000 | (pass ? 0 : 0x2000);
      bistReady_ = tick + 64;
      bistPending_ = true;
      event("bist_compare", address, unsigned(length), pattern,
            pass ? "guest DRAM write/read passed; calibration uses functional pattern/complement "
                   "approximation, analog PHY not modeled"
                 : "guest DRAM comparison failed");
    }
  }
  if (gpioI2c) {
    gpio_.event = [this](auto &kind, auto address, auto value, auto &detail) {
      event(kind, address, 1, value, detail);
    };
    for (unsigned i = 0; i < n; ++i)
      gpio_.write(a + i, bytes_[a + i].value, bytes_[a + i].known);
  }
  if (exploratoryTspPvr && a <= 0x1f202b10 && a + n > 0x1f202b10) {   // EXPLORATORY PVR: FLUSH is a pulse (805d6f04 sets then clears it)
    const uint32_t c = get(0x1f202b10, 1), k = knownBits(0x1f202b10, 1);
    if ((k & 0x10) && (c & 0x10)) pvrRestart_ = true;
    if ((k & 2) && !(c & 2)) pvrActive_ = false;
  }
  if (a == 0x1f201300 && (n == 1 || n == 4)) {
    if (!uartEnabled_)
      uart.push_back(char(v & 255)); // raw candidate UART write capture only
    else if (!(get(0x1f201318, 1) & 0x80)) {
      uart.push_back(char(v & 255));
      uartReady_ = tick + 16;
      event("uart_tx", a, n, v, "guest byte emitted; 16 dispatch ticks provisional TX latency");
    }
  }
  if (candidateBdma && a == 0x1f201200 && n == 1 && (v & 1)) {
    auto mode = get(0x1f201208, 2);
    auto src = get(0x1f201210, 2) | (get(0x1f201214, 2) << 16);
    auto len = get(0x1f201220, 2) | (get(0x1f201224, 2) << 16);
    auto poly = get(0x1f201228, 2) | (get(0x1f20122c, 2) << 16);
    auto seed = get(0x1f201230, 2) | (get(0x1f201234, 2) << 16);
    if(mode==0x3035) {
      auto destination=get(0x1f201218,2)|(get(0x1f20121c,2)<<16);
      // Original T4 transfer routine selects source device FLASH(5), destination
      // MIU0(0), and programs byte addresses/length. Width fields are retained
      // exactly as observed; other SoC variants' width constants are not used.
      if(bdmaPending_ || !dramWrite || !flashRead || !len || src>=0x800000 || len>0x800000-src ||
         destination>=0x08000000 || len>0x08000000-destination || poly!=destination || seed!=0 ||
         get(0x1f20120c,2)!=0x400) {
        stopReason="unsupported BDMA flash-to-MIU0 framing or bounds";return;
      }
      bdmaCopyBytes_=flashRead(src,len);
      if(bdmaCopyBytes_.size()!=len) {bdmaCopyBytes_.clear();stopReason="incomplete BDMA flash source";return;}
      bdmaCopyDestination_=destination;
      if(bdmaLog.size()<512)bdmaLog.push_back({uint32_t(src),uint32_t(len),destination,tick});
      put(0x1f201204,1,1);bdmaPending_=true;bdmaComplete_=tick+64;
      event("bdma_flash_copy",src,len,destination,
            "original FLASH-to-MIU0 command 3035; bounded byte addresses; pending memory transfer, provisional 64-tick latency");
      return;
    }
    // 0x3030 (MStar MSD309 USB updater, 8054685x): source code 0x30 = MIU0 in the low byte, like the destination byte of the original flash copy 0x3035.
    if (exploratoryBdmaMemCopy && (mode == 0x4040 || mode == 0x3030) && dramRead && dramWrite) {
      // EXPLORATORY (other-board firmware): device code 0x40 in both fields = MIU0 -> MIU0 byte copy, framed like the original flash copy 0x3035
      // (destination repeated in the poly field, seed 0). Inferred from that layout only; not hardware-verified.
      auto destination = get(0x1f201218, 2) | (get(0x1f20121c, 2) << 16);
      // EXPLORATORY (--exploratory-bdma-kseg-addr): during REC the original PVR path (MSD309, callers of the 8054685x copy) programs
      // KSEG0/KSEG1 CPU addresses (0x8xxxxxxx / 0xaxxxxxxx) instead of MIU byte addresses. Hypothesis: the engine decodes only the low
      // 29 bits, like the CPU's own segment mapping. Unverified; without the option such a command still stops the run.
      // Source and destination are decoded independently (the REC path mixes a KSEG1 source with a physical destination).
      if (exploratoryBdmaKsegAddr && poly == destination) {
        const auto kseg = [](uint64_t x) { return (x >> 29) == 4 || (x >> 29) == 5; };
        if (kseg(src) || kseg(destination)) {
          if (kseg(src)) src &= 0x1fffffffu;
          if (kseg(destination)) destination &= 0x1fffffffu;
          poly = destination; ++bdmaKsegCopies;
        }
      }
      if (bdmaPending_ || !len || src >= 0x08000000 || len > 0x08000000 - src || destination >= 0x08000000 || len > 0x08000000 - destination ||
          poly != destination || seed != 0) {
        stopReason = "unsupported BDMA memory-copy framing or bounds";
        return;
      }
      std::vector<uint8_t> source;
      source.reserve(size_t(len));
      for (uint64_t at = 0; at < len; at += 0x4000) {
        auto part = dramRead(uint32_t(src + at), size_t(std::min<uint64_t>(0x4000, len - at)));
        source.insert(source.end(), part.begin(), part.end());
      }
      if (source.size() != len) {stopReason = "incomplete BDMA memory-copy source"; return;}
      bdmaCopyBytes_ = std::move(source);
      bdmaCopyDestination_ = destination;
      put(0x1f201204, 1, 1);
      bdmaPending_ = true;
      bdmaComplete_ = tick + 64;
      event("bdma_mem_copy", src, len, destination,
            mode == 0x3030 ? "EXPLORATORY MIU0-to-MIU0 copy (mode 0x3030 inferred from the original 0x3035 field layout); provisional 64-tick latency"
                            : "EXPLORATORY MIU0-to-MIU0 copy (mode 0x4040 inferred from the original 0x3035 field layout); provisional 64-tick latency");
      return;
    }
    if (exploratoryBdmaCrcMiu && mode == 0x330 && poly == 0x04c11db7 && dramRead && len && src < 0x08000000 && len <= 0x08000000 - src) {
      // EXPLORATORY: the original update code programs device 0 (MIU0) as source and the CRC32 sink (the same
      // destination code 3 as the stock flash CRC 0x335) with 0x330. Mode 0x330 is inferred from the field layout of
      // the two original commands (0x335 flash->CRC, 0x3035 flash->MIU0); not hardware-verified.
      // dramRead is the bounded (<=16 KiB) validity-checking reader of the TSP DMA; chunks keep its checks (unknown bits stop the run).
      std::vector<uint8_t> source;
      source.reserve(size_t(len));
      for (uint64_t at = 0; at < len; at += 0x4000) {
        auto part = dramRead(uint32_t(src + at), size_t(std::min<uint64_t>(0x4000, len - at)));
        source.insert(source.end(), part.begin(), part.end());
      }
      auto crc = crcMsb(source, poly, seed);
      put(0x1f201230, 2, crc & 65535);
      put(0x1f201234, 2, crc >> 16);
      put(0x1f201204, 1, 1);
      bdmaPending_ = true;
      bdmaComplete_ = tick + 64;
      event("bdma_crc_miu", src, len, crc,
            "EXPLORATORY MIU0-source CRC32 (mode 0x330 inferred from the original field layout); provisional 64-tick latency");
      return;
    }
    if (mode != 0x335 || poly != 0x04c11db7 || src > 0x7fffff || len > 0x800000 - src) {
      stopReason = "unsupported BDMA command or bounds";
      return;
    }
    auto crc = crcMsb(flashRead(src, len), poly, seed);
    put(0x1f201230, 2, crc & 65535);
    put(0x1f201234, 2, crc >> 16);
    put(0x1f201204, 1, 1);
    bdmaPending_ = true;
    bdmaComplete_ = tick + 64;
    event("bdma_crc", src, len, crc,
          "stock programmed polynomial/seed and bounded flash source; "
          "candidate completion latency 64 dispatch ticks");
  }
}

// EXPLORATORY TSP PVR record engine ("str2mi", --exploratory-tsp-pvr). Field layout from the T3-family TSP register header (kogan-tv-gpl
// mhal_tsp_reg.h), matched against what this firmware's own HAL writes (805d6d84 PVR enable, 805d6ee0 write-pointer read):
//   Hw_Config4 0x1f202b10 bit1 PVR_ENABLE, bit4 FLUSH (write address <- head; a pulse, seen at the register write), bit6 PAUSE
//   TsRec_Head 0x1f202b40/44 and TsRec_Tail 0x1f202b50/54 (buffer 0), 0x1f202a04/08 and 0x1f202a14/18 (buffer 1), 8-byte units
//   TsRec_WPtr 0x1f202b58/5c (8-byte units, read by the firmware's recorder through MApi_DMX_Pvr_WriteGet)
//   reg15b4 0x1f202b68/6c: bit16 PINGPONG, bit17 PVR_PID (record PIDs of filters with bit26 PVR_ENABLE), bit6 PVR_ALL
// Record format: 192-byte units, a 4-byte header then the 188-byte packet. Evidence: the firmware's own recorder (80408f68) checks for the
// 0x47 sync byte at offset 4 of every 6144-byte (32 x 192) block of its buffer and restarts the recording when it is missing. The firmware never
// writes the TS_HEADER/PVR_ALL/ENDIAN bits, so they keep reset values this check implies but does not show directly.
// Hypotheses (unverified): the header is the arrival time in 90 kHz ticks of the virtual clock, little-endian (the real timestamp source and
// byte order are unknown); every input packet is checked once on arrival; at a buffer's tail the stream continues at the other ping-pong
// buffer's head. The PVR buffer-ready interrupts are NOT raised (the recorder polls the write pointer). Other configurations are refused.
void Riu::pvrRecord(std::span<const uint8_t> ts, uint64_t cycles) {
  if (!exploratoryTspPvr || ts.size() != 188) return;
  auto field = [this](uint32_t lo, uint32_t hi, uint32_t& out) {
    if (knownBits(lo, 2) != 0xffff || (knownBits(hi, 2) & 0xff) != 0xff) return false;
    out = ((get(lo, 2) | (get(hi, 2) & 0xff) << 16)) << 3; return true; };
  const uint32_t cfgKnown = knownBits(0x1f202b10, 1), cfg = get(0x1f202b10, 1);
  const bool enable = (cfgKnown & 2) && (cfg & 2) && !((cfgKnown & 0x40) && (cfg & 0x40));
  auto refuse = [this](const char* why) { if (pvrLastRefusal != why) { pvrLastRefusal = why; event("tsp_pvr_refused", 0x1f202b10, 0, 0, why); } ++pvrSkipped; };
  if (!enable) return;
  uint32_t head0, tail0, head1, tail1;
  if (!field(0x1f202b40, 0x1f202b44, head0) || !field(0x1f202b50, 0x1f202b54, tail0)) return refuse("EXPLORATORY PVR: buffer 0 head/tail not fully defined by the guest");
  if ((knownBits(0x1f202b6c, 1) & 0x03) != 0x03) return refuse("EXPLORATORY PVR: PINGPONG/PVR_PID bits unknown");
  // PVR_ALL (bit6) is never written by this firmware (its HAL only read-modify-writes other bits of reg15b4), so it holds its unknown reset
  // value. HYPOTHESIS of this option: 0, consistent with the firmware selecting PVR_PID. Counted in pvrAssumedResetBits.
  const uint32_t lowKnown = knownBits(0x1f202b68, 1);
  if (!(lowKnown & 0x40)) ++pvrAssumedResetBits;
  const uint32_t mode = get(0x1f202b6c, 1), low = get(0x1f202b68, 1) & (lowKnown | ~0x40u);
  const bool pingpong = mode & 1;
  if (pingpong && (!field(0x1f202a04, 0x1f202a08, head1) || !field(0x1f202a14, 0x1f202a18, tail1))) return refuse("EXPLORATORY PVR: buffer 1 head/tail not fully defined by the guest");
  if (!pingpong) { head1 = head0; tail1 = tail0; }
  if (tail0 < head0 + 192 || tail1 < head1 + 192) return refuse("EXPLORATORY PVR: empty record buffer");
  if (!pvrActive_ || pvrRestart_) { if (!pvrActive_) ++pvrEnables; else ++pvrFlushes; pvrActive_ = true; pvrRestart_ = false; pvrWrite_ = head0; }
  // Which packets: PVR_ALL records the whole input; PVR_PID records PIDs held by an enabled filter slot with bit26 set.
  if (!(low & 0x40)) {
    if (!(mode & 2)) return refuse("EXPLORATORY PVR: neither PVR_ALL nor PVR_PID selected");
    const uint32_t pid = uint32_t(ts[1] & 31) << 8 | ts[2];
    bool hit = false;
    for (unsigned i = 0; i < 48 && !hit; ++i) {
      const auto w = tspRawWord(0x210000 + 4 * i);
      if ((w.known & 0x1fff) != 0x1fff || (w.value & 0x1fff) != pid) continue;
      if (!(w.known & 0x04000000)) return refuse("EXPLORATORY PVR: PID filter PVR bit unknown");
      hit = (w.value & 0x04000000) != 0;
    }
    if (!hit) return;
  }
  std::array<uint8_t, 192> unit{};
  const uint32_t stamp = uint32_t(cycles * 90000 / 312000000);   // HYPOTHESIS: 90 kHz arrival time on the virtual 312 MHz clock
  for (int i = 0; i < 4; ++i) unit[i] = uint8_t(stamp >> (8 * i));
  std::copy(ts.begin(), ts.end(), unit.begin() + 4);
  // A byte stream into MIU: a unit that crosses a buffer tail continues at the other buffer's head.
  for (size_t done = 0; done < unit.size();) {
    const bool inFirst = pvrWrite_ >= head0 && pvrWrite_ < tail0;
    const bool inSecond = pvrWrite_ >= head1 && pvrWrite_ < tail1;
    if (!inFirst && !inSecond) { pvrWrite_ = head0; ++pvrWraps; continue; }
    const uint32_t tail = inFirst ? tail0 : tail1;
    const size_t n = std::min<size_t>(unit.size() - done, tail - pvrWrite_);
    if (!dramWritable || !dramWritable(pvrWrite_, n)) return refuse("EXPLORATORY PVR: record buffer is not guest RAM");
    dramWrite(pvrWrite_, std::span<const uint8_t>(unit).subspan(done, n));
    done += n; pvrWrite_ += uint32_t(n);
    if (pvrWrite_ == tail) { pvrWrite_ = inFirst ? head1 : head0; ++pvrWraps; }
  }
  ++pvrPackets; pvrBytes += unit.size();
  put(0x1f202b58, 2, (pvrWrite_ >> 3) & 0xffff);
  put(0x1f202b5c, 2, (pvrWrite_ >> 19) & 0xff);
}
} // namespace manta
