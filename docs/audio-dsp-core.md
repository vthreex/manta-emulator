# MStar MSD309 audio DSP core and speaker gain (EXPLORATORY, v1.4.0)

Two opt-in models, both labelled EXPLORATORY and reported in the run summary:

| Option | What it does | Cost |
|---|---|---|
| `--exploratory-output-gain` | Applies the ORIGINAL firmware's own speaker volume/mute writes to the emulator's sound output (`--exploratory-dtv-audio`, `--exploratory-source-sound`). VOL+, VOL- and MUTE are heard. | none measurable |
| `--exploratory-audio-dsp` | Runs the firmware's own sound-effects (SE) DSP program on an interpreted 24-bit core. Needs `--candidate-audio-idma`. | ~70% slower on native DTV playback (55 s vs 32 s for the same 1.6 G dispatches) |

## Where the volume really happens

The firmware's absolute-volume routine (switch at 804FECC0 / 804FEE0C) has six output paths. Path 5, the speaker, writes:

- `1F225B18` bits 6:0 = "vol1" (mask 7F), bit 7 = mute;
- `1F225B50` bits 6:4 = "vol2" (`vol2 << 4`, mask 70).

VOL+, VOL- and MUTE change exactly these two bytes. Every DSP program the firmware can load (both DEFLATE streams in flash, every codec and effect segment of the loader's code table) was scanned: **none reads the mailbox registers behind them** (DM 0x7036 / 0x7044). The SE DSP only reads paths 0 and 1 (DM 0x7003 / 0x7006), which the firmware pins at 0x0C at boot. So the speaker gain is applied by the output hardware after the DSPs, and the gain stage is modelled there, not inside the DSP.

### Gain law (`src/audio/output_gain.hpp`)

- vol1: 1 dB attenuation per step, 0x0C = 0 dB, 0x00 = +12 dB.
- vol2: adds 1/8 dB steps.
- vol1 = 0x7F, or the mute bit: silence.
- Changes ramp linearly over 5 ms (the real ramp is unknown).
- Until the firmware has written `1F225B18` the gain is unity (no claim).

Evidence: the firmware's speaker volume curve at 0x80673C24 (101 entries, volume 0..100) runs from 0x7F00 (volume 0) down to 0x0700 (volume 100), and the low byte only takes values 0..7. Volume 70 is 0x0C00 (0 dB) and volume 10 is 0x3206 (-38.75 dB). The dB law is inferred from the table's shape and from the vol1/vol2 split. It is not measured on a set.

Consequence: the law is faithful to the digital signal, and a real TV has an analog amplifier after it that the host does not have. At low TV volumes the output is very quiet. The live save state sits at volume 10 (about -39 dB), so turn the TV volume up with VOL+.

Verified 2026-12-13 (native, `site/live/state.snap`, SOURCE, UP x5, OK to DTV, then VOL- x5, MUTE, MUTE). The summary's `exploratory_output_gain.changes` lists the firmware's writes:

- 0x32/6 (volume 10), then 0x34/4, 0x36/3, 0x38/1, 0x3A/0, 0x3A/6 after the five VOL- presses;
- 0xBA (mute bit) after MUTE, then 0x3A/6 again after the second MUTE.

The WAV shows the level stepping down and a clean silence between the two MUTE presses. Without the option the WAV is unchanged from 1.3.x.

## The DSP core (`src/audio/mstar_dsp.*`)

### Hardware

- Two DSPs sit behind IDMA ports: `1F225A00` (logical 2Dxx) is the SE DSP and `1F225C00` (2Exx) is the decoder (DEC) DSP.
- The MIPS loader (804FF690 write, 804FF49C verify) uploads segments 0/1 of a code-table entry through IDMA and copies segments 2/3 into DRAM at `extBase + 3*word`. The extBase table at 806FE8AC is [0xB10800 DEC, 0xA10800 SE].
- The loader writes PM word 0 (the reset vector) last.

### ISA

The ISA is the Analog Devices ADSP-218x set, widened to a 24-bit data path. The core was cross-checked against MAME's BSD-3 adsp2100 core. These MStar differences are established from the code itself:

- Short JUMP/CALL/DO targets are PC-relative (14-bit signed offset from the instruction's own address). Vector 1's context save at 0x56 and restore at 0x5D only line up that way.
- With a 0x0780XX prefix the target is absolute (`P << 14 | field`). Every such call lands right after an RTS.

These are hypotheses. Each is counted in the summary, and every unknown form stops the core with a reason:

- **Immediates:** 0x0780XX also supplies bits 23:16 of a 16-bit data immediate. Unprefixed immediates are zero-extended.
- **DM direct:** forms 0x8xxxxx/0x9xxxxx carry a 16-bit address (bits 19:4). The prefix 0x07CG00 selects register group G for the next direct access.
- **0x3xxxxx:** an I register <-> DM direct move (bit 3 = store, bits 2:0 = I0..I7).
- **0x0400xx:** stack-control bits 5..8 are unknown and only counted.

### Machine integration (`Riu::advanceAudioDsp`)

- **Start.** The core starts when the loader commits PM word 0 on port 0. After a state load it restarts from the uploaded program, because DSP state is not saved; this is reported as `restarts`.
- **PM.** PM 0..3FFF holds the IDMA words. PM 4000+ is read from guest DRAM at extBase, which comes from the firmware's own table at 806FE8B0. The hardware register that holds extBase is not identified.
- **Mailbox.** DM 7000+n maps to RIU `1F225A40+4n` (low byte) and `+1` (high byte). The DSP sees the 16-bit register MSB-aligned: `(high << 16) | (low << 8)`. Evidence:
  - The E3 load ack is written as 0x00E300, and the MIPS reads E3 at 2D5A.
  - The SE DSP compares 0x700C with 0x00F300 after the MIPS writes F3 to 2D38.
  - The DEC DSP masks 0xFF0000 and compares 0xF30000 after the MIPS writes F3 to the high byte at 2E3D.
  - The SE heartbeat at 0x701A steps by 0x100.
- **DMA.** The channel ctl registers (DM 6076/607A/607E/6082) have a busy bit, bit 5. A start completes at once and **moves no data**, because the external address encoding is unresolved (`dma_starts_completed_without_data`).
- **IO.** Writes latch. Reads return the latch, or 0, which is counted as `io_unknown_reads`.
- **Clock.** The core runs one instruction per 16 cycles of the 312 MHz timebase (`audioDspDivider`). The DSP clock is not measured.

### What a run shows

From the live state the SE program:

- writes its config IO registers;
- sends the E3 load ack;
- completes the F3 handshake;
- programs IMASK and a DMA;
- installs its function pointers;
- settles in its main loop, polling 0x700C/0x7005 with the heartbeat at 0x701A.

1.56 G DSP instructions ran in a DTV run without a stop.

### Not done

- The DEC DSP is not run. For mp3 files and movie sound a register-level model stands in for it ([file-audio-model](file-audio-model.md)). It acks and handshakes on the core (tool test), then calls through an I4 function pointer that its own code never sets, so it needs state the MIPS or a DMA provides.
- `--exploratory-audio-no-ack` is still needed for the DEC ack.
- No PCM flows through either DSP. The sound you hear is still decoded on the host, then passed through the output gain stage.

### Diagnostics

- `--diagnostic-audio-idma-dump PREFIX` writes `PREFIX-port-N.bin` (addr16 + 3 bytes per uploaded word).
- `tools/mstar_dsp_probe.cpp` runs a dumped program standalone. Build it with `g++ -O2 -std=c++20 -Isrc tools/mstar_dsp_probe.cpp src/audio/mstar_dsp.cpp`.
- The probe's environment variables are `DSP_TRACE`, `DSP_F3` and `DSP_DMA`.
