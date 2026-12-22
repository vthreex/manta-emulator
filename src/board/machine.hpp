#pragma once
#include "video/mpeg2_video.hpp"
#include "audio/mpeg_audio.hpp"
#include "audio/file_audio.hpp"
#include "audio/source_sound.hpp"
#include "video/input_picture.hpp"
#include <chrono>
#include <functional>
#include "video/pal_cvbs.hpp"
#include <array>
#include "snapshot/archive.hpp"
#include "video/gop_preview.hpp"
#include "input/remote_queue.hpp"
#include "input/front_panel.hpp"
#include <memory>
#include "cpu/engine.hpp"
#include "peripherals/riu.hpp"
#include "peripherals/copro.hpp"
#include "peripherals/hvd.hpp"
#include "peripherals/copro_media.hpp"
#include "peripherals/mvd_copro.hpp"
#include "storage/flash.hpp"
#include "board/unknown_observations.hpp"
#include "board/preserved_bits.hpp"
#include "board/audio_no_ack.hpp"
#include "board/pm_activity_scenario.hpp"
#include "board/virtual_time.hpp"
#include "board/opaque_read_policy.hpp"
#include "board/zui_flow.hpp"
#include <deque>
#include <filesystem>
#include <fstream>
#include <set>
#include <unordered_map>
namespace manta { class Msd309Machine; }
struct NativeAccess;   // native port helper with access to the machine's internals (native/runtime/native_runner.cpp)
int nativeRun(manta::Msd309Machine&);   // defined only in the native port (native/runtime/native_runner.cpp)
void webStart(manta::Msd309Machine&);   // browser build only (MANTA_WEB): take over from the snapshot, then run in slices via manta_step()
namespace manta {
struct Options {
  std::string opaqueReadPolicy;
  uint64_t opaquePolicyWaitMs=0;
  int exploratoryScBank = -1;
  int exploratoryGammaEnable = -1;
  int exploratorySubwindowEnable = -1;
  int exploratoryDlcPending = -1;
  int exploratoryCombBank = -1;
  int exploratoryGopBank = -1;
  NorModel flashModel = NorModel::W25Q64BV;
  SpiUnknownInput spiUnknownInput = SpiUnknownInput::Stop;
  bool stage2 = false, initPrefix = false, symbolicInit = false, candidateBdma = false,
       candidateUart = false, gpioI2c = false, candidateMiu = false, traceInstructions = false,
       i2cSdaStuck = false, deferDiagnosticReads = false, virtualRtc = false, cp0Timer = false,
       candidateUtmi = false, candidateSpi = false, candidateChipId = false, candidateGamma = false;
  uint64_t limit = 1000000;
  uint64_t exploratoryDisplayClock = 0;
  bool exploratoryDlcTimeout=false;
  bool exploratoryCombRestore=false;
  bool candidateSemaphore=false, exploratorySemaphoreIdle=false;
  bool candidateGe=false, candidateGeRectFill=false, candidateGeBitBlt=false, exploratoryGeReset=false;
  bool candidateGopPalette=false;
  bool exploratoryGopPaletteDma=false;
  bool candidateTsp=false, exploratoryTspResetLow=false;
  bool exploratoryTspCpu=false;
  bool deferPlatformIdentity=false;
  bool exploratoryPmAcOn=false;
  bool exploratoryPm51SpiStartup=false;
  bool exploratoryPmPowerGood=false;
  bool candidatePm51Uart=false;
  bool explorePmNonresumeBranch=false;
  uint64_t exploratoryCpi=1;
  uint64_t exploratoryOskTestAt=0;   // EXPLORATORY, native CPU only: open the on-screen keyboard page once at this dispatch (diagnostic)
  std::function<bool(const std::string&)> remoteFilter;   // native build: sees every virtual-remote function first; true = consumed (on-screen keyboard)
  bool exploratoryMenuNoAutoexit=false;   // EXPLORATORY, native CPU only: ignore the menu page handler's exit request (ZUI mode 5, 804F0724(0x17,5) called from 804CA098) so an open menu stays open
  bool exploratorySkipZuiTimers=false;   // EXPLORATORY, native CPU only: skip the original ZUI software-timer service 804A0770 (no ZUI timer ever expires: menus do not time out)
  uint64_t exploratoryCpiAfterLoad=0;   // EXPLORATORY time dilation applied right after --load-state (0 = off): cycles per instruction from then on
  bool coproProbes=false;
  bool noOrQmemTrace=false;
  bool orIdlePollChanges=false;
  bool orRegisterLogChanges=false;
  bool exploratoryGopVsyncLatch=false;
  uint64_t pm51Divider=32;
  bool exploratorySarFullscale=false,orFirstVisits=false;
  bool exploratoryIrDmaReset=false;
  bool exploratoryIrCapturePresent=false;
  bool candidatePmIrFifo=false,exploratoryPmIrResetEmpty=false;
  bool exploratoryGopResetWindows=false;
  bool exploratoryScartGrounded=false;
  bool exploratoryScartIdGrounded=false;
  bool graphicsProbes=false;
  bool osdProbes=false;
  bool zuiFlowProbes=false;
  int exploratoryScmiFormat=-1;
  int exploratoryFetchRevisionByte=-1;
  bool exploratoryAnalogDisconnected=false;
  bool exploratoryAvdNoHsync=false;
  int exploratoryVifRevision=-1;
  uint64_t exploratoryVifZeroInputSettlingCycles=0;
  bool exploratoryAvdNoSyncEvents=false;
  int diagnosticAvd11dbBit7=-1;
  bool diagnosticAvdInvalidPublication=false;
  bool diagnosticRestoreByIdentityBranch=false;   // DIAGNOSTIC: branch whose two arms both rewrite the tested bit to its tested value
  bool exploratoryGeCopySnapshot=false;   // HYPOTHESIS B4: overlapping GE blend copies are read-before-write snapshots
  bool exploratoryGePitchWrap=false;   // HYPOTHESIS B5: blend-copy rows that end past the destination pitch are addressed linearly (tail lands in the next row)
  bool exploratoryGeHeight5Full=false;   // HYPOTHESIS B3': GE copies cover every destination row (6F = height-5 is an encoding artefact)
  unsigned exploratoryGeFillIgnoredReg00=0;   // EXPLORATORY: GE reg00 bits (other than bit 0) assumed not to affect a solid fill
  bool exploratoryCopro=false;          // EXPLORATORY: run the original resource-61 multimedia coprocessor image (OpenRISC, peripherals/copro.hpp) once the guest releases it
  uint32_t exploratoryCoproSeqLo=0, exploratoryCoproSeqHi=0;   // diagnostic: ordered coprocessor access sequence for this RIU-window range
  uint32_t exploratoryCoproCapture=0;    // diagnostic: capture the value sequence written by the coprocessor to this RIU-window address
  std::vector<uint32_t> diagnosticCoproWatchPc;   // diagnostic, read-only: log coprocessor registers when these PCs execute
  uint32_t exploratoryCoproWatch=0;      // diagnostic: report writes to this coprocessor-DRAM word
  std::string exploratoryCoproDumpStart; // write DRAM and the mailbox bytes to FILE / FILE.mail when the coprocessor is released (offline harness input)
  bool exploratoryCoproMedia=false;      // EXPLORATORY: the coprocessor's movie player reaches the TSP model and the media decoder model
  bool exploratoryCoproRealtime=false;   // EXPLORATORY: post-boot coprocessor keeps its tick interrupt and runs 1:1 (Copro::slice)
  bool exploratoryCoproUartPace=false;   // EXPLORATORY: coprocessor UART TX takes one character time (16 x divisor x 10 core instructions, hypothesis)
  int exploratoryCoproMipsIrq=-1;       // EXPLORATORY: hardware interrupt index (FIQ bank 1/3: 32..63, 96..127) raised toward the MIPS when the coprocessor fires its reply mailbox; -1 = none
  bool exploratoryGeYuvStretch=false;   // EXPLORATORY: nearest stretch for packed YUV422 (GE format 0xE -> 0xE); needs --exploratory-ge-uniform-stretch
  bool exploratoryBdmaCrcMiu=false;     // EXPLORATORY: BDMA CRC32 with a DRAM source (mode 0x330, inferred)
  bool nativeCpu=false;   // native build only (manta_native_full): run the statically recompiled firmware instead of the interpreter (needs --load-state)
  bool fastMmio=false;    // EXPLORATORY performance mode: skip per-read symbolic provenance/event logging when running with zero-unknown reads
  std::optional<std::array<uint16_t,7>> exploratoryInputTiming;   // EXPLORATORY: HPERIOD,VTOTAL,SYNC[,VSTART,HSTART,VEND,HEND] for the scaler IP1 mode detector (main window)
  bool exploratoryPllTuner = false;
  bool exploratoryDtvDemod = false;
  bool exploratoryDtvAudio = false;    // EXPLORATORY: decode the MPEG audio PID the firmware routes to its audio decoder (src/audio/mpeg_audio.hpp); output only
  bool exploratoryAudioDsp = false;   // EXPLORATORY: run the firmware's own SE audio DSP program on the interpreted core (src/audio/mstar_dsp.hpp); needs --candidate-audio-idma
  bool exploratoryOutputGain = false;  // EXPLORATORY: apply the firmware's speaker volume/mute (1F225B18/1F225B50) to the audio output models (src/audio/output_gain.hpp)
  bool exploratoryFileAudio = false;   // EXPLORATORY: decoder DSP model for MPEG audio files, the MUSIC tab (src/audio/file_audio.hpp)
  bool exploratorySourceSound = false; // EXPLORATORY: play a host sound for the source the firmware selects and unmutes (src/audio/source_sound.hpp); output only
  std::string audioIdmaDump;           // diagnostic: write each audio IDMA port's uploaded words (addr16 + 3 bytes LE) to PREFIX-port-N.bin
  std::string audioWav;                // output: write the EXPLORATORY DTV / source sound (48 kHz stereo) to this WAV file
  std::string exploratoryDtvMuxes;     // EXPLORATORY: MHZ[|services],... (docs/dtv-demod-model.md)    // EXPLORATORY: DVB-T demodulator mailbox responder (docs/dtv-demod-model.md)
  std::string exploratoryAtvStations;   // EXPLORATORY: MHZ[=PICTURE.bmp][@LEVEL],... (docs/atv-tuner-model.md)    // EXPLORATORY: PLL tuner slave at 0xC0 on the tuner I2C bus (docs/atv-tuner-model.md)
  std::string exploratoryDtvStations; // ideal RF observations from MHz|bandwidth|FILE.ts; native TSP packet path remains separate
  bool candidateTspPackets=false; // unpaced post-FEC pin input, original TSP packet/section program
  bool exploratoryVdXramPoweronZero=false; // explicitly unverified initial SRAM contents, not a response/lock override
  uint64_t exploratoryDvbtTimerDivider=0;
  uint64_t exploratoryTspPacketCycles=0; // explicit input cadence; zero retains the unpaced diagnostic pin source
  std::string exploratoryYpbprSignal, exploratoryVgaSignal;   // EXPLORATORY: run-time ypbpr-signal= / vga-signal= modes, for the summary
  std::string exploratoryHdmiSignal;   // EXPLORATORY: the --exploratory-hdmi-signal mode text, for the summary
  std::string exploratoryHdmi2Signal;  // EXPLORATORY: cable on the HDMI2 connector (--exploratory-hdmi2-signal MODE / "hdmi-signal=2:MODE")
  std::string exploratoryHdmi2Picture; // EXPLORATORY: BMP of the HDMI2 cable (empty = built-in picture)
  std::string exploratoryInputPicture;   // EXPLORATORY: BMP shown as the video of the generated input signal (empty = built-in picture)
  bool nativeColdBoot=false;   // native build only: with --native-cpu and no --load-state, start at the reset vector (recompiled boot ROM, native/tools/gen_boot.py)
  bool exploratoryAtvPicture=false;     // EXPLORATORY preview only: decoded PAL test picture as the video plane (needs --exploratory-atv-signal pal)
  bool exploratoryAtvSignalPal=false;   // EXPLORATORY: PAL input signal for the AVD MCU (see docs/atv-signal-model.md); needs the AVD shared run and no absent-input hypotheses
  uint64_t diagnosticRiuWriteLogFrom=UINT64_MAX;   // diagnostic: list guest-written RIU addresses since this cycle count
  std::string diagnosticDramDumpFile; uint32_t diagnosticDramDumpAddr=0, diagnosticDramDumpSize=0;   // diagnostic (observation only): write this DRAM range to FILE when the summary is produced
  uint32_t pcLog=0;   // diagnostic (observation only, --pc-log ADDR): record the previous block, ra and s0..s7 at each of the first 40 visits to the block starting at ADDR
  uint64_t pcSampleEvery=0;   // diagnostic (observation only, --pc-sample N): record the guest PC of every Nth executed instruction in the summary
  std::vector<uint32_t> diagnosticRiuPeeks;   // diagnostic (observation only): report stored value/known bits of these RIU addresses in the summary
  bool exploratoryMvopPlane=false;      // EXPLORATORY: show the framebuffer the guest programs into the MVOP (RIU 0x1F202800 block) as a video plane behind the GOP layers
  std::string diagnosticUsbSaveImage;   // diagnostic (observation only): write the pendrive image including guest writes to this file when the summary is produced
  bool exploratoryRiuZeroUnknown=false;  // LABELLED HYPOTHESIS (diagnostic only): never-defined RIU registers read as 0 and are listed
  std::string exploratoryCoproJpdDump;  // diagnostic: write the JPD output picture (raw packed 4:2:2) to this file
  bool exploratoryCoproJpd=false;       // EXPLORATORY: model the coprocessor JPEG decoder block from its register programming (peripherals/jpd.hpp)
  bool exploratoryCoproZeroUnknown=false; // LABELLED HYPOTHESIS: coprocessor registers with unknown semantics read as 0 (listed in the summary)
  bool candidateCoproRiu=false;
  bool diagnosticCoproBoundaryStop=false;
  std::string exploratoryUsbExport;     // EXPLORATORY host output: copy NEW files the guest wrote on the stick here (folder sticks default to their folder); never overwrites
  std::string exploratoryUsbPendrive;   // EXPLORATORY: attach a USB mass-storage device (image file) to port 0 (peripherals/usb_host.hpp)
  bool exploratoryGeLine=false;   // EXPLORATORY: GE command 0x10 axis-aligned one-pixel line into format C (video/ge_line.hpp)
  bool exploratoryGeGradientFill=false;   // EXPLORATORY: GE command 0x2030 gradient rectangle fill into format C
  bool exploratoryGeI8Fill=false;   // EXPLORATORY: format-4 rectangle fill, index = low byte of the colour registers
  bool exploratoryGeBlendCopy=false;   // EXPLORATORY: ARGB1555->C surface copy, blend coefficient ONE read as replace
  bool exploratoryGeI2Glyph=false;   // EXPLORATORY: anti-aliased I2 glyph blit hypotheses
  bool exploratoryGeNearestStretch=false;   // EXPLORATORY: also execute NON-uniform ARGB1555->C stretches with nearest sampling (needs opaque-source)
  int exploratoryGeUniformStretch=-1;   // EXPLORATORY: 0 opaque-source, 1 alpha-bit (uniform-colour stretched BitBlt only)
  int exploratoryAfecIndirect=-1;   // HYPOTHESIS: content of the indirectly addressed AFEC register 6A3C (bracket it)
  struct BitHypothesis { uint32_t address; unsigned mask, value; int scBank = -1; bool rmw = false; bool init = false; bool ack = false; };
  std::vector<BitHypothesis> bitHypotheses;   // HYPOTHESIS: --exploratory-mmio-bits ADDR:MASK:VALUE (bit-scoped constants)
  int exploratoryAvdNoise=-1;   // HYPOTHESIS: AFEC noise-magnitude byte BF206A04 reads this constant (requires absent-HSYNC); bracket it
  int exploratoryAvdHtotal=-1;   // HYPOTHESIS: published AFEC HTotal reads this constant (requires absent-HSYNC); bracket it
  int diagnosticVifCrLock=-1;   // BRACKETING: VIF CR_LOCK_STATUS bit0 at 0x1F224471 (run 0 and 1)
  int diagnosticUsbUnpoweredDplus=-1;   // BRACKETING: line-state D+ of a guest-powered-down USB PHY (run 0 and 1)
  bool exploratoryUsbNoDevice=false;   // HYPOTHESIS: powered USB PHY, no device attached (SE0 line state)
  bool candidateSpiNorWrite=false;   // opt-in guest SPI NOR program/erase/WRSR into the copy-on-write overlay
  bool fastJit=false;                    // EXPLORATORY (--exploratory-fast-jit): no per-instruction hook; block-level time + the special-PC probes only; no unknown-bit provenance
  bool noLoopSkip=false;                 // disable exact busy-wait loop skipping (A/B testing; results are identical either way)
  bool diagnosticHtotalBranchJoin=false; // DIAGNOSTIC: conservative join of the HTotal comparison outcomes
  bool exploratoryPqSramIdle=false;
  bool exploratoryPqDisabledPorts=false;
  bool candidateVdMcuProgram=false;
  bool candidateAvdMcuProgram=false;
  bool candidateAudioIdma=false;
  bool exploratoryAudioNoAck=false;
  bool exploratoryAvdMcuStartup=false,exploratoryAvdSuspendedBoundary=false;
  bool exploratoryAvdSharedRun=false,diagnosticAvdDeferredStartup=false;
  bool diagnosticAvdSymbolicCodeTables=false;
  bool exploratoryAvdHostResetEmpty=false;
  uint64_t avdDivider=32,avdBudget=1000000;
  bool exploratoryVdMcuStartup=false;
  bool deferVdSfr8eWrite=false;
  bool deferVdResetKeyWrites=false;
  bool exploratoryVdSharedRun=false;
  bool exploratoryDvbtRegisters=false;
  uint64_t vdBudget=20000000; // diagnostic bound; original MCU instructions are never skipped
  uint64_t vdDivider=4; // explicit, uncalibrated diagnostic virtual-cycle ratio
  bool exploratoryVdSuspendedBoundary=false;
  bool exploratoryCiDetectHigh=false;
  bool exploratoryPm51Standby=false;   // EXPLORATORY standby handoff + POWER wake as a whole-chip reset (riu.hpp exploratoryPm51Standby)
  uint64_t orBudget=10000000;
  uint64_t orDivider=1;
  uint32_t breakpoint = 0, pauseMmio = 0;
  std::vector<std::pair<uint32_t,uint32_t>> watchData;   // read-only observation: guest physical (address,length) whose loads/stores are recorded per instruction
  std::vector<std::pair<uint32_t,uint32_t>> dumpRanges;   // read-only: guest physical (address,length) written to FILE_<addr>.bin after the run
  std::filesystem::path dumpPrefix;
  struct OffscreenSurface { uint32_t address = 0, width = 0, height = 0, pitch = 0; };
  std::vector<OffscreenSurface> offscreenInspector;   // DIAGNOSTIC read-only viewer of a guest surface that is NOT a GOP window (at most one)
  bool provenanceExtensions = false;   // opt-in: identity read-write-back RMW and INS bit-identity propagation (strict boot stays byte-identical when off)
  bool videoPlaneBlackKeyEdge = false;   // EXPLORATORY HYPOTHESIS refinement of the black key: only black connected to the frame border is see-through
  bool videoPlaneBlackKey = false;   // EXPLORATORY HYPOTHESIS: opaque RGB-black guest pixels are see-through to the video plane (colour key); requires videoPlane
  bool exploratoryGopIndexedPreview = false; // diagnostic mode-3000 palette interpreted as ARGB8888
  std::string videoPlane;   // EXPLORATORY presentation: "" (neutral checker), black, blue, setting (guest Blue Screen setting); never changes guest state
  std::filesystem::path gopFrameHistory;   // DIAGNOSTIC: directory receiving a BMP of the GOP preview whenever its content changes (bounded)
  uint32_t exploratoryMiu1Done = 0;        // --exploratory-miu1-done N: guest cycles until the assumed MIU1 done bit (1F203104 bit8) after bit4 starts (0 = off)
  uint32_t exploratoryMstarTimer = 0;      // --exploratory-mstar-timer N: guest cycles per tick of the assumed one-shot delay timer at 1F006040 (0 = off)
  std::vector<std::pair<uint32_t,uint8_t>> selfClearBits;   // --exploratory-self-clearing-bit ADDR:MASK (hex)
  bool exploratoryBdmaMemCopy = false;     // --exploratory-bdma-mem-copy
  bool exploratoryTspPvr = false;          // --exploratory-tsp-pvr: TSP PVR record engine writes firmware-selected PIDs into its ping-pong buffer (hypothesis)
  bool exploratoryBdmaKsegAddr = false;    // --exploratory-bdma-kseg-addr: KSEG0/1 addresses in MIU copies decode to their low 29 bits (hypothesis)
  unsigned tspDmaShift = 6;                // --exploratory-tsp-dma-shift N
  struct GopSurface { uint32_t address = 0, width = 0, height = 0, pitch = 0; bool on = false; uint32_t addrReg = 0; } gopSurface;   // addrReg != 0: address = ((reg+4 << 16) | reg) << 4 from the RIU (follows the firmware's framebuffer flips)   // --exploratory-gop-surface ADDR:WxH:PITCH
  std::map<std::string, std::string> sarKeyMap;   // host function -> "CHANNEL.BIN[.HOLD]" (configs/input/sar-keymap.tsv); EXPLORATORY local-keypad injection
  uint64_t panelKeyHold = 8000000;               // --panel-key-hold: dispatches a side-panel button stays pressed (PANEL_* functions)
  uint64_t pm51Budget = 0;                 // --pm51-instruction-budget N (0 = the built-in diagnostic default of 1,000,000)
  bool exploratoryPm51Storage = false;     // --exploratory-pm51-register-storage
  int exploratorySpiStatus = -1;           // --exploratory-spi-status V: assumed value of the NOR status bits the model cannot know (-1 = unknown)
  uint64_t stuckPollLimit = 0;             // --stuck-poll-limit N: stop when one read keeps returning the same value N times (0 = off)
  bool unverifiedFirmware = false;        // --unverified-firmware: relaxes the stock-image hash guards (labelled exploratory)
  uint32_t miu1AliasBase = 0;             // EXPLORATORY (--exploratory-miu1-alias-at): a second bus alias of the MIU1 bank (the other-board firmware maps virtual 0 to physical 0x60000000 with a 128 MB page)
  uint32_t miu0Bytes = 0x08000000;        // --miu0-mb N (EXPERIMENT): size of the first DRAM bank that is MAPPED into the guest (2..128 MB); the backing layout stays 128 MB + MIU1 so addresses do not move
  uint32_t miu1Bytes = 0x08000000;        // size of the second DRAM bank (MIU1, bus 40000000..); MIU0 is fixed at 128 MB. Default = the stock board
  unsigned previewMinMs = 0;              // live preview: when non-zero, at most one frame every N ms of wall time (the check runs every previewMask+1 dispatches)
  uint64_t previewMask = 0xfffff;         // the live preview is published when (dispatches & previewMask) == 0 (frontend: finer, for a smooth picture); observation only
  unsigned gopHistoryLog2 = 14;           // DIAGNOSTIC: the frame-history sampler composes the preview every 2^N dispatches (default 14; each compose copies and blends every GOP layer)
  uint64_t gopTimelineFrom=0;   // DIAGNOSTIC: first tick of the GOP write/latch timeline printed in the summary
  std::vector<uint32_t> historyPcs;   // DIAGNOSTIC: also sample the GOP history when one of these original PCs executes
  // Virtual remote: host functions are mapped to raw IR bytes by an explicit table and delivered to the emulated PM IR FIFO.
  std::shared_ptr<RemoteQueue> remoteQueue;      // live host key presses (function names), drained on the emulator thread
  IrKeyMap irKeyMap;                            // function -> raw IR byte (evidence-labelled)
  std::vector<ScriptedKey> irScript;            // deterministic replay: inject at/after a dispatch count
  int exploratoryIrPeriodReceiver=-1;           // HYPOTHESIS (OKbin): --exploratory-ir-period-receiver CUSTOM16: remote keys arrive as NEC pulse periods on RIU 7B54/7B55
  bool exploratoryPmIrRptLatch=false;           // HYPOTHESIS: RPT latches the popped entry's repeat flag
  // Full-machine save state (see docs/save-state.md). saveState: write a snapshot at the first safe instruction boundary at or after dispatch
  // saveStateAt; loadState: construct the machine normally (same options), then resume from the snapshot instead of the reset vector.
  std::filesystem::path saveState, loadState;
  std::filesystem::path profile;   // DIAGNOSTIC: write an instruction-pointer sampling histogram of the emulation thread (Windows)
  bool stateDigest=false;        // add a per-section SHA-256 digest of the complete serialized machine state to the summary
  uint64_t saveStateAt=0;
  bool saveStateStop=false;      // stop the run right after the snapshot was written
  uint64_t saveStateMaxDefer=200000000;   // give up (fail closed) when no safe boundary occurs this many dispatches after saveStateAt
  std::string stateFingerprint, stateCanonical;   // canonical option lines (the fingerprint is their hash)
  bool loadAllowExtraOptions=false;   // accept a snapshot written under a SUBSET of the current options (extra hypotheses apply only after the load; reported)  // hash of the run configuration, set by main(); a snapshot only loads under the identical configuration
  std::vector<uint32_t> watchPcRegs;   // read-only probe: record registers/stack words at these original PCs
  std::filesystem::path trace, replay, summary, coverage, exportGopFrame;
  std::shared_ptr<GopPreviewStore> previewStore;   // DIAGNOSTIC GOP preview hand-off to the native window (filled on the emulator thread)
  std::filesystem::path tspFirmwareDump;
  std::filesystem::path pm51History;
};
class Msd309Machine {
  friend void ioClass(snap::Ar&, Msd309Machine&);
  friend int ::nativeRun(Msd309Machine&);
  friend struct ::NativeAccess;
  struct Poll;
  struct Instruction;
  friend void ioClass(snap::Ar&, Poll&);
  friend void ioClass(snap::Ar&, Instruction&);
  std::vector<uint8_t> dramBacking_; // outlives CPU mappings, shared MIU aliases
  Engine cpu_;
  Flash flash_;
  Riu riu_;
  cvbs::DecodedFrame atvPicture_;   // EXPLORATORY: the generated PAL waveform decoded by the software decoder model (preview video plane only)
  cvbs::Measurement atvMeasurement_;   // EXPLORATORY ATV model: what the signal-only front end measured (not serialized; deterministic from the option)
  Options options_;
  VirtualTime virtualTime_;
  Copro copro_;
  mutable uint64_t movieShown_ = 0;
  Hvd coproHvd_;                         // EXPLORATORY --exploratory-copro-media: H.264 decoder of the movie player
  CoproMedia coproMedia_;                // EXPLORATORY --exploratory-copro-media
  MvdCopro mvdCopro_;   // EXPLORATORY MPEG-2 decoder commands of the movie player
  void startCopro(uint32_t riuAddress);
  void attachCopro();
  bool coproMediaRead(uint32_t off, unsigned n, uint32_t& v);    // EXPLORATORY --exploratory-copro-media
  bool coproMediaWrite(uint32_t off, unsigned n, uint32_t v);
  void wireUsbBus();
  mutable InputPicture inputPicture_;
  mutable std::vector<uint32_t> processedPicture_;   // inputPicture_ after the firmware-programmed colour pipeline (cache)
  mutable uint64_t processedKey_ = 0;
  mutable GopComposeCache gopComposeCache_;   // live preview: skip recomposing unchanged GOP layers (presentation only)
  mutable std::string loadedPicture_;
  void setAtvStations(const std::string& spec);
  void vbiFeed();
  void dtvMailbox();
  Options::GopSurface currentGopSurface() const;   // register-driven mode: address, height and pitch follow the firmware's GOP window 4 registers
  void setDtvMuxes(const std::string& spec);
  void mvdCommand(uint8_t cmd);   // EXPLORATORY MVD command responder
  std::pair<bool, bool> tspDecoderRoute(uint32_t pid) const;
  void onMoviePacket(std::span<const uint8_t> ts);   // EXPLORATORY --exploratory-copro-media: TSP file input
  void movieTick();
  bool movieAudio_ = false;
  uint64_t movieSerial() const;
  InputPicture moviePicture() const;
  void mvdTick();                 // EXPLORATORY MVD "frame shown" interrupt while a DTV multiplex plays
  std::unique_ptr<Mpeg2Video> dtvVideo_; mutable uint64_t dtvVideoShown_ = 0; uint32_t dtvVideoPid_ = 0x1fff;   // EXPLORATORY MVD output model (src/video/mpeg2_video.hpp)
  void onDtvPacket(std::span<const uint8_t> ts);
  std::unique_ptr<MpegAudio> dtvAudio_; uint32_t dtvAudioPid_ = 0x1fff; std::string dtvAudioFormat_; uint64_t dtvAudioFormatFrames_ = 0;   // EXPLORATORY MAD output model (src/audio/mpeg_audio.hpp)
  struct WavOut; std::unique_ptr<WavOut> wav_;
  std::unique_ptr<SourceSound> sourceSound_;   // EXPLORATORY source sound (src/audio/source_sound.hpp); source-sound=SRC[=FILE|tone|off]
  std::unique_ptr<FileAudio> fileAudio_; uint64_t fileAudioReported_ = 0;   // EXPLORATORY decoder DSP file playback (src/audio/file_audio.hpp)
  void serviceFileAudio();
  std::vector<int16_t> audioMix_;              // host read scratch (audioRead)
  std::string audibleSource() const;          // the source the firmware has routed to its unmuted speaker ("" = none); docs/source-sound-model.md
  std::string soundSource() const;            // the source routed to the audio input mux, muted or not ("" = not identified)
  std::string hdmiAudibleSource() const;      // HDMI part of soundSource() (audio input mux = HDMI); "" until an HDMI audio model is added
  void serviceSourceSound();
  float outputGainNow() const;                // EXPLORATORY output gain stage target from the firmware's speaker registers
  struct GainChange { uint64_t dispatch; int vol1, vol2; float gain; };
  mutable std::vector<GainChange> gainChanges_;   // first 64 changes of the output gain stage's inputs (run summary)
  mutable int lastGainVol1_ = -2, lastGainVol2_ = -2;                  // every 16 K instructions while the model is on
  bool mvdPlaying_ = false; uint64_t mvdNextFrame_ = 0; uint16_t mvdStatus_ = 0; uint64_t mvdFrames_ = 0;             // EXPLORATORY DVB-T demodulator mailbox (docs/dtv-demod-model.md)
  std::map<uint16_t, uint8_t> dmdRegs_;                 // EXPLORATORY teletext slicer (docs/atv-teletext-model.md)
  uint64_t vbiLast_ = 0; uint32_t vbiSeq_ = 0; bool vbiClockStarted_ = false;   // EXPLORATORY: video of the generated input signal
  void insertUsbImage(const std::string& path);
  void attachUsbStick(const std::string& path);
  void ejectUsbStick();
  void exportUsbFiles() const;
  static constexpr uint64_t kUsbFolderStickMiB = 2048;   // EXPLORATORY folder sticks: capacity the guest sees (free tail is sparse)
  std::string usbFolder_;
  mutable std::string usbExportError_;               // export runs from the (const) summary too
  mutable std::vector<std::string> usbExported_;
  uint64_t usbStickFiles_ = 0, usbStickBytes_ = 0;
  void updateIrqLines();
  uint32_t irqLinesApplied_=0;
  uint64_t coproLoadInspections_=0;
  std::string coproLoadedSha_;
  uint64_t suppressedOrQmemTrace_=0;
  uint64_t suppressedOrIdlePolls_=0;
  uint32_t lastOrIdlePollPc_=UINT32_MAX;
  uint64_t orLogEpoch_=0;   // real changes of the OpenRISC log-filter memory (derived; lets the auxiliary-CPU idle skip prove an iteration side-effect free)
  void setOrIdlePollPc(uint32_t v){if(lastOrIdlePollPc_!=v){++orLogEpoch_;lastOrIdlePollPc_=v;}}
  uint64_t suppressedOrStoredReads_=0;
  std::map<uint64_t,std::pair<uint32_t,uint32_t>> lastOrStoredRead_;
  std::ofstream trace_;
  std::ifstream replay_;
  std::set<uint32_t> coverage_;
  mutable std::unordered_map<uint32_t, uint64_t> pcHits_;   // canonical counts; the hot path counts in pcHitsFast_ and flushStats() merges
  struct Poll {
    uint32_t value = 0;
    uint64_t epoch = 0, count = 0;
  };
  std::unordered_map<uint64_t, Poll> polls_;
  uint64_t lastPollKey_ = UINT64_MAX;
  Poll* lastPoll_ = nullptr;
  uint64_t writeEpoch_ = 0, maxPoll_ = 0;
  mutable std::deque<uint32_t> history_;
  struct Instruction {
    uint64_t tick;
    uint32_t pc, word, ra, sp;
  };
  mutable std::deque<Instruction> recentInstructions_;
  // ---- hot-path statistics (identical observable results; see flushStats/importStats) ----
  static constexpr uint32_t kFastBase = 0x803b0180u, kFastEnd = 0x806b8ce0u;
  // Second lean region: the stage-2 loader / decompressor (kseg0 0x81000000..). Same bookkeeping as the full hook, without its constant-address probes.
  static constexpr uint32_t kFast2Base = 0x81000000u, kFast2End = 0x81010000u, kFastWords1 = (kFastEnd - kFastBase) / 4;
  static bool inFast1(uint32_t a) { return a >= kFastBase && a < kFastEnd; }
  static bool inFast2(uint32_t a) { return a >= kFast2Base && a < kFast2End; }
  static uint32_t fastIndex(uint32_t a) { return inFast1(a) ? (a - kFastBase) >> 2 : kFastWords1 + ((a - kFast2Base) >> 2); }
  mutable std::vector<uint64_t> pcHitsFast_;           // one counter per word of [kFastBase,kFastEnd)
  mutable std::array<uint32_t, 64> histRing_{};        // last 64 executed PCs
  mutable uint64_t histPushes_ = 0;                    // PCs pushed since the last import
  mutable std::vector<Instruction> recentRing_;        // last 4096 instructions in [kFastBase,kFastEnd)
  mutable uint64_t recentPushes_ = 0;
  std::vector<uint8_t> specialPc_;                     // bitmap over [kFastBase,kFastEnd): instruction addresses the full hook must see
  bool allSlow_ = false;                               // an option needs every instruction in the full hook
  uint64_t hookLimit_ = UINT64_MAX;                    // dispatch budget enforced by the hook (replaces Unicorn's per-instruction count hook)
  bool budgetStop_ = false;
  uint32_t shadowRa_ = 0, shadowSp_ = 0, prevWord_ = 0;   // RA/SP as seen before the current instruction
  bool shadowValid_ = false;
  uint64_t shadowGen_ = 0;
  void flushStats() const;                             // hot-path containers -> canonical containers
  void importStats();                                  // canonical containers -> hot-path containers (after a restore)
  void buildSpecialPcs();
  // ---- batched CP0 Count ticks (exactly equivalent to one tick call per instruction) ----
  uint64_t pendingTicks_ = 0, tickRemaining_ = 0;   // ticks not yet given to the engine; ticks until the next Compare crossing
  bool tickSynced_ = false, tickOff_ = false;       // tickRemaining_/tickOff_ valid; Cause.DC set
  void resyncTicks();
  void flushTicks() { if (pendingTicks_) { cpu_.tickCount(uint32_t(pendingTicks_)); pendingTicks_ = 0; } }
  void tickInstr(uint32_t w);
  // ---- exact busy-wait loop skipping (see loopSkipVisit) ----
  struct LoopCand {
    uint32_t pc = 0, period = 0, conf = 0, cooldown = 0, fails = 0;
    uint64_t lastDispatch = 0, gen = 0, flashReads = 0;
    bool haveRegs = false;
    std::array<uint32_t, 34> regs{};
  };
  std::array<LoopCand, 256> loopTab_{};
  uint64_t sideEffectGen_ = 0;   // bumped by everything that could make an otherwise register-identical iteration differ (stores, CP0/FP ops, events, special PCs)
  uint32_t prevPc_ = 0;
  uint64_t skippedInstructions_ = 0;
  bool loopSkipVisit(uint32_t a);
  void recordPc(uint32_t a);
  void pushRecent(uint32_t a, uint32_t w);
  static bool observeBlock(Msd309Machine &m, uint64_t a, uint32_t w);
  uint32_t lastHistoryPc() const { return histPushes_ ? histRing_[(histPushes_ - 1) & 63] : (history_.empty() ? 0 : history_.back()); }
  bool historyEmpty() const { return !histPushes_ && history_.empty(); }
  static void codeHookFull(uc_engine *, uint64_t, uint32_t, void *);
  mutable std::deque<std::string> recentMmio_;   // canonical "recent MMIO" lines; rebuilt from recentMmioBase_ + mmioRing_ by flushStats()
  std::deque<std::string> recentMmioBase_;        // lines imported from a snapshot (older than anything in mmioRing_)
  struct MmioRecord { uint64_t tick = 0; uint32_t pc = 0, address = 0, value = 0, ra = 0, sp = 0; unsigned width = 0; EvStore kind, detail; };
  mutable std::vector<MmioRecord> mmioRing_ = std::vector<MmioRecord>(256);   // last 256 recorded MMIO events, formatted lazily
  mutable uint64_t mmioPushes_ = 0;
  UnknownObservations unknownObservations_;
  PreservedBits preservedBits_;
  AudioNoAck audioNoAck_;
  PmActivityScenario pmActivityScenario_;
  unsigned deferredReads_ = 0;
  uint64_t timerEntries_ = 0, gopEvents_ = 0, geEvents_ = 0, geBlockedEvents_=0;
  bool gopInitializerEntered_ = false;
  uint64_t gopInitializerEntries_ = 0;
  uint64_t gopWindowProgramEntries_=0,gopWrite32Entries_=0;
  uint64_t fetchPatchEnabled_=0,fetchPatchDisabled_=0;
  std::map<uint32_t,uint64_t> osdProbeEntries_;
  ZuiFlow zuiFlow_;
  uint64_t scalerInitializerEntries_=0, scalerInitializerReturns_=0, dlcInitializerReturns_=0;
  bool spiJedecRead_ = false, spiDescriptorSelected_ = false;
  std::array<uint8_t,3> spiJedec_{};
  std::array<uint8_t,40> spiDescriptor_{};
  uint64_t dispatches_ = 0, mmio_ = 0, flashReads_ = 0, dramWrites_ = 0;
  // Save-state support: shadow of the CP0 MMU registers written by MTC0 and the guest's TLBWI installs (Unicorn exposes no TLB read-back);
  // the installs are replayed on load before the CPU context is restored.
  struct TlbInstall { uint32_t index, pageMask, entryHi, entryLo0, entryLo1; };
  std::array<uint32_t,32> cp0Shadow_{};
  std::vector<TlbInstall> tlbInstalls_;
  bool tlbwrSeen_=false, replayingTlb_=false;
  std::string snapshotOptionDelta_;   // options present now but not when the snapshot was written (only with loadAllowExtraOptions)
  bool snapshotWritten_=false;
  uint64_t snapshotDeferrals_=0, snapshotFirstWanted_=0;
  uint32_t resumePc_=0;
  bool resumed_=false;
public:
  struct SnapSection { std::string name; std::vector<uint8_t> bytes; };
private:
  std::vector<SnapSection> captureSections(uint32_t pc);
  bool snapshotBoundaryOk(uint32_t pc);
  void writeSnapshot(uint32_t pc);
  void restoreSnapshot(const std::filesystem::path& path);
  bool stopped_ = false;
  bool joinResume_ = false;
  bool restoreBranchSeen_ = false;
  uint32_t joinResumePc_ = 0;
  uint64_t htotalJoins_ = 0;
  bool applyHtotalBranchJoin();
  uint32_t blockingPc_ = 0, blockingAddress_ = 0;
  std::string reason_;
  bool stage2Reached_ = false, decompressReached_ = false, runtimeReached_ = false;
  std::string guestDecompressedSha_;
  bool preparingPrefix_ = false;
  uint64_t opaquePolicyReads_=0;
  std::string opaquePolicyRules_;
  bool observePolicyRead(uint32_t pc,uint32_t address,unsigned width);
  uint32_t proveImmediateRmw(uint32_t pc, uint32_t address, unsigned width);
  bool rmwIdentity_ = false;   // set by proveImmediateRmw: the proven read-modify-write writes every sampled bit back to its own position (no bit defined)
  bool proveDiagnosticCache(uint32_t pc, uint32_t address, unsigned width);
  void stop(std::string why, uint32_t address = 0);
  void event(EvText kind, uint32_t address, unsigned width, uint32_t value, EvText detail);
  static void formatEventLine(std::string &out, uint64_t tick, uint32_t pc, std::string_view kind, uint32_t address, unsigned width, uint32_t value,
                              uint32_t ra, uint32_t sp, std::string_view detail, bool cycles, uint64_t cycleCount);
  static void codeHook(uc_engine *, uint64_t, uint32_t, void *);
  static void blockHook(uc_engine *, uint64_t, uint32_t, void *);
  static void pcHook(uc_engine *, uint64_t a, uint32_t, void *p);
  uint32_t fastPc_ = 0;                                   // fast mode: PC of the instruction being executed (the engine register is only exact at block ends)
  uint32_t guestPc() const { return options_.fastJit ? fastPc_ : cpu_.reg(UC_MIPS_REG_PC); }
  static void memoryHook(uc_engine *, uc_mem_type, uint64_t, int, int64_t, void *);
  static bool invalidHook(uc_engine *, uc_mem_type, uint64_t, int, int64_t, void *);
  static void interruptHook(uc_engine *, uint32_t, void *);
  static uint64_t mmioRead(uc_engine *, uint64_t, unsigned, void *);
  static void mmioWrite(uc_engine *, uint64_t, unsigned, uint64_t, void *);

public:
  Msd309Machine(Flash flash, Options options);
  ~Msd309Machine();
  MpegAudio* dtvAudio() { return dtvAudio_.get(); }   // EXPLORATORY DTV audio output (null unless --exploratory-dtv-audio); host backends read() from it
  SourceSound* sourceSound() { return sourceSound_.get(); }   // EXPLORATORY source sound (null unless --exploratory-source-sound)
  bool hasAudioOutput() const { return dtvAudio_ || sourceSound_ || fileAudio_; }
  void setAudioHost(bool output, bool pace);   // a host backend starts (or stops) reading: keep PCM for audioRead(), pace the producer to it
  size_t audioRead(int16_t* stereo, size_t frames);   // host side: every EXPLORATORY sound output mixed, 48 kHz stereo int16; returns frames written
  int run();
  std::string summary() const;
  void exportGopFrames() const;
  void dumpGuestRanges() const;
  struct WatchHit { uint64_t dispatch; uint32_t reg[32]; uint32_t stack[8]; };
  std::map<uint32_t, std::pair<uint64_t, std::vector<WatchHit>>> watchHits_; // pc -> (count, first 6 + last 18 hits)
  std::vector<uint8_t> watchSet_;   // bitmap over code addresses (empty = off)
  std::string exceptionRegs_;   // general registers at the last engine CPU exception (observation only)
  std::vector<std::string> pcLogHits_;
  uint64_t irNextIrq_=0;
  uint64_t pcSampleTick_=0;std::unordered_map<uint32_t,uint64_t> pcSamples_;   // --pc-sample
  struct DataAccess { uint64_t count = 0, firstDispatch = 0; uint32_t ra = 0, firstValue = 0, lastValue = 0, address = 0; };
  std::map<uint64_t, DataAccess> dataAccess_;   // (pc<<1 | isStore) -> counters; observation only
  std::vector<GopLayer> collectGopLayers() const;
  void publishPreview() const;
  std::vector<std::pair<uint64_t, unsigned>> sarReleases_;   // pending SAR key releases (dispatch, channel)
  void publishPreviewLive() const;   // live window/front end: composes only when the GOP memory (or a plane input) changed since the last frame
  mutable uint64_t liveSignature_ = 0;
  mutable bool bootLogoDone_ = false;
  mutable uint64_t bootLogoJpdCount_ = 0;
  bool previewDue() const {   // live-preview throttle (observation only)
    if (!options_.previewMinMs) return true;
    auto now = std::chrono::steady_clock::now();
    if (now - lastPreview_ < std::chrono::milliseconds(options_.previewMinMs)) return false;
    lastPreview_ = now;
    return true;
  }
  mutable std::chrono::steady_clock::time_point lastPreview_{};
  struct IrLogEntry { uint64_t dispatch; std::string function; int raw; bool accepted; std::string note; };
  std::vector<IrLogEntry> irLog_;
  std::deque<std::pair<std::string,uint64_t>> irWaiting_;   // accepted host events not yet deliverable (receiver not enabled yet)
  void serviceVirtualRemote();
  void deliverIrFunction(const std::string& function, uint64_t requestedAt);
  mutable uint64_t historyChecksum_ = 0, historyFrames_ = 0;
  mutable std::string historyIndex_;
  const std::string &uart() const { return riu_.uart; }
};
} // namespace manta
