# Documentation index

**Start with [STATUS.md](STATUS.md)**: what works today, how, and what is missing. If another page disagrees with it, STATUS is right.

There are two kinds of pages:

- **Current pages** are updated in the same pull request as the code they describe.
- **Dated research logs** record what was found on a given day and stay as written. They carry a note at the top. Their register evidence is still the source for the models; their "still stops at..." lines are history.

## Current pages

### Status and use

- [Status (2026-12-22, v1.5.0)](STATUS.md)
- [Manta control centre (Qt front end)](frontend.md)
- [Android app (`android/`)](android-app.md)
- [The MStar firmware in the browser (WebAssembly)](web-build.md)
- [TV browser (EXPLORATORY, native Linux/ISO build)](browser.md)
- [On-screen keyboard (EXPLORATORY, native CPU build only)](osk.md)
- [LCD4214 preset image (`firmware/manta-lcd4214-preset.bin`)](firmware-preset.md)
- [Bring-up of other firmware images (`--unverified-firmware`)](other-board-bringup.md)

### Signals, sound and media (mostly EXPLORATORY models)

- [Generated HDMI / DVI input signal (EXPLORATORY)](hdmi-input-model.md)
- [Generated YPbPr / VGA input signal (EXPLORATORY)](analog-input-model.md)
- [Line inputs: AV1, AV2, S-Video, SCART (EXPLORATORY)](line-input-model.md)
- [ATV tuner and station model (EXPLORATORY)](atv-tuner-model.md)
- [ATV signal model (exploratory): PAL CVBS waveform generator + measurement front end](atv-signal-model.md)
- [ATV names: broadcast identity versus teletext text](atv-channel-identification.md)
- [ATV teletext (VBI slicer) model - EXPLORATORY](atv-teletext-model.md)
- [DVB-T demodulator mailbox + multiplex model (EXPLORATORY)](dtv-demod-model.md)
- [REC to a USB stick (original firmware PVR)](pvr-record.md)
- [Virtual USB pendrive (`--exploratory-usb-pendrive IMAGE\|FOLDER`)](usb-pendrive.md)
- [Movies from USB (`--exploratory-copro-media`)](usb-movie.md)
- [MP3 playback in the MUSIC tab (`--exploratory-file-audio`)](file-audio-model.md)
- [Source sound model (EXPLORATORY)](source-sound-model.md)
- [MStar MSD309 audio DSP core and speaker gain (EXPLORATORY, v1.4.0)](audio-dsp-core.md)
- [JPD (JPEG decoder) hardware — evidence from the multimedia coprocessor's own driver](jpd-registers.md)

### Keys, menus and sources

- [Remote key semantics recovered from the original firmware (session 8)](ir-key-semantics.md)
- [Manta LCD4214 side-panel buttons (local keypad)](front-panel-keys.md)
- [SOURCE and POWER keys — what is and is not established](ir-source-power.md)
- [Direct source switching through the original firmware](source-switching.md)
- [Factory Setting menu and Hotel Menu (original firmware), launch codes and status](factory-menu.md)
- [Blue Screen: what the original firmware does, and what is still missing](blue-screen-mechanism.md)

### Engine and platform

- [Native port: the firmware statically recompiled](native-port.md)
- [Native cold boot and the live page's Reboot](native-cold-boot.md)
- [Full-machine save state (schema 1)](save-state.md)
- [CPU engine and diagnostic limits](engine-limitations.md)
- [Front-end protocol (Qt control centre <-> emulator)](frontend-protocol.md)
- [Diagnostic GOP preview presenter (native window) and the display-chain inventory](gop-preview-presenter.md)
- [MStar ISP controller, SPI NOR write path and the flash routine at `8053C914`](spi-isp-nor-write.md)
- [Firmware and resource map](firmware-map.md)
- [GPIO/I2C cross-reference: original firmware and supplied schematic](gpio-cross-reference.md)
- [What does `Hello T4` mean?](platform-t4.md)
- [Research references](references.md)

### Sunplus SPHE8600

- [Sunplus SPHE8600 TV platform (Cultraview CV9202) — architecture notes](sunplus-sphe8600-architecture.md)
- [Sunplus SPHE8600 bring-up notes: boot kind, audio loop, GPU command FIFO](sunplus-boot-and-gpu-notes.md)

## Dated research logs

| From | Page |
|---|---|
| 2026-10-11 | [Observed boot flow](boot-flow.md) |
| 2026-10-11 | [Original display initialization continuation](display-sync-and-dlc.md) |
| 2026-10-11 | [POR, timer and SPI investigation](por-timer-spi-investigation.md) |
| 2026-10-11 | [SPI identification and display continuation from 4cf77a4](spi-and-display-continuation.md) |
| 2026-10-11 | [Evidence still needed](uncertainties.md) |
| 2026-10-11 | [Register evidence and model scope](verified-register-map.md) |
| 2026-10-12 | [Original PQ uploads and guarded application continuation](application-display-continuation.md) |
| 2026-10-12 | [COMB continuation and the graphics-engine boundary](comb-and-ge-continuation.md) |
| 2026-10-12 | [Original GE and GOP initialization reached; no OSD frame yet](ge-and-gop-continuation.md) |
| 2026-10-12 | [Optional HEVC pipeline: feasibility investigation](hevc-investigation.md) |
| 2026-10-12 | [Original TSP execution and application continuation](openrisc-continuation.md) |
| 2026-10-12 | [Original TSP startup continuation](tsp-continuation.md) |
| 2026-10-13 | [Audio IDMA and original AVD execution](audio-avd-continuation.md) |
| 2026-10-13 | [Manta revision, DVB-T MCU and CI continuation](revision-and-vd-mcu-continuation.md) |
| 2026-10-13 | [Original MCU mailbox execution and second programming port](shared-mcu-continuation.md) |
| 2026-10-14 | [Original audio failure-path investigation](audio-timeout-continuation.md) |
| 2026-10-14 | [Original multimedia program and startup-image investigation](multimedia-copro-startup.md) |
| 2026-10-14 | [PM startup and original logo-transfer investigation](pm-application-logo-transfer.md) |
| 2026-10-14 | [PM power-good cross-reference and original UART startup](pm51-power-good-and-uart.md) |
| 2026-10-14 | [Original PM51 on the shared machine bus](pm51-shared-continuation.md) |
| 2026-10-14 | [PM activity producer and unresolved startup status](pm51-status-producer.md) |
| 2026-10-14 | [Original ZUI entry and GOP update boundary](zui-gop-update.md) |
| 2026-10-15 | [MCU stack provenance and original VIF return paths](mcu-stack-vif-continuation.md) |
| 2026-10-15 | [Original VIF AGC input boundary](vif-agc-input-boundary.md) |
| 2026-10-16 | [Original AVD co-channel flag publication](avd-cochannel-publisher.md) |
| 2026-10-16 | [Original AVD polling after the HTotal comparison](avd-post-htotal-boundary.md) |
| 2026-10-16 | [AVD request-latch reset experiment and HTotal producer](avd-request-reset-experiment.md) |
| 2026-10-16 | [Original AVD shared-register execution](avd-shared-prefix.md) |
| 2026-10-16 | [Original AVD startup-field dependency study](avd-startup-selector-study.md) |
| 2026-10-16 | [Original AVD ROM data with unknown startup configuration](avd-symbolic-code-tables.md) |
| 2026-10-16 | [HTotal data provenance and original ZUI resource setup](htotal-provenance-and-zui-resources.md) |
| 2026-10-16 | [HTotal publication and sample interleavings](htotal-publication-interleavings.md) |
| 2026-10-16 | [Original OSD 3 painting reaches GE clipping in isolation](osd3-paint-and-ge-clipping.md) |
| 2026-10-16 | [VIF zero-energy input experiment](vif-zero-energy-experiment.md) |
| 2026-10-16 | [Original ZUI state and AVD event-consumer boundary](zui-flow-and-avd-events.md) |
| 2026-10-16 | [Original startup screen selection and the numeric-entry timeout](zui-startup-selection-and-timeout.md) |
| 2026-10-17 | [Connected bitmap provenance and isolated OSD 3 BitBlt](connected-graphics-and-original-bitblt.md) |
| 2026-10-17 | [Original GE destination binding and MIU address encoding](ge-destination-binding.md) |
| 2026-10-17 | [Original GE plain rectangles execute into guest RAM](ge-plain-rectangle-execution.md) |
| 2026-10-17 | [Original surface-clear raster request](original-ge-clear-command.md) |
| 2026-10-17 | [Original OSD 3 bitmap lookup and GE source programming](osd3-original-bitmap-source.md) |
| 2026-10-18 | [AVD register ownership map (corrected) and the host-assist mailbox](avd-register-ownership.md) |
| 2026-10-18 | [OSD 3 GE command `8040`: register-level specification and evidence limits](ge-8040-register-spec.md) |
| 2026-10-18 | [Original GE copies, scale encoding and the remaining OSD 3 boundary](ge-bitblt-copy-and-scale.md) |
| 2026-10-18 | [HTotal comparison: guarded diagnostic branch join, AVD no-sync hypothesis, and what they show](htotal-branch-join.md) |
| 2026-10-18 | [Original 1555 alpha helper is not a proven destination threshold](original-1555-alpha-register.md) |
| 2026-10-18 | [USB host state machine and the `BF200E10` / `BF200F10` line-state read](usb-state-machine-and-linestate.md) |
| 2026-10-19 | [AFEC indirect port, source-detect getters, and the complete 32-step SCART slide-in (exploratory)](afec-indirect-port-and-scart-animation.md) |
| 2026-10-19 | [`--exploratory-avd-htotal-constant N`: the connected ZUI main loop iterates (hypothesis, not a TV measurement)](avd-htotal-constant-hypothesis.md) |
| 2026-10-19 | [Connected OSD 3 surface clear and the enabled GOP window (diagnostic, not a displayed frame)](gop-scanout-export.md) |
| 2026-10-19 | [GWIN 5 handoff: page flip, intentional close, and the I8 / OSD 2 phase (exploratory run)](gwin5-handoff-page-flip-and-i8.md) |
| 2026-10-19 | [Remote-control input path (original firmware) and the virtual remote](ir-input-path.md) |
| 2026-10-19 | [NO SIGNAL — what the original firmware contains (static findings, session 7)](no-signal-osd-findings.md) |
| 2026-10-19 | [VIF `0x1F224471` (carrier-recovery lock status) and the `80509A94` dependency](vif-cr-lock-status.md) |
| 2026-10-19 | [The blocked 4x33 stretch is bitmap 146, a single-colour strip; exploratory uniform-stretch model](zui-bitmap146-and-uniform-stretch.md) |
| 2026-10-19 | [ZUI surface presentation, the I2 glyph request, and the first recognizable (exploratory) OSD content](zui-surface-presentation-and-glyphs.md) |
| 2026-10-20 | [GE format 9 stretched BitBlt after the first digit key (bitmap 142)](ge-format9-stretch-bitmap142.md) |
| 2026-10-20 | [Single-key connected sweep (session 8)](ir-key-sweep.md) |
| 2026-10-20 | [Why MENU and OK do nothing in the OSD Language popup (original firmware path)](language-popup-input-path.md) |
| 2026-10-20 | [BF204A3C bit 12 - two-outcome comparison (session 8)](scaler-poll-bf204a3c-bit12.md) |
| 2026-10-20 | [UI issues found while testing the live window (language text, Blue Screen, checkerboard, source)](ui-issues-language-bluescreen-checker-source.md) |
| 2026-10-21 | [Multimedia coprocessor (OpenRISC) — standalone execution and interrupt/mailbox findings](multimedia-copro-or1k.md) |
| 2026-11-06 | [DTV antenna implementation: original processors and unresolved hardware](dtv-native-hardware.md) |
| 2026-11-06 | [Original TSP transport input](dtv-tsp-transport.md) |

Older status pages, handoffs and session logs: [history/](history/).
