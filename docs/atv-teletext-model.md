# ATV teletext (VBI slicer) model - EXPLORATORY

The original firmware's own teletext driver, decoder and renderer display the
pages. The emulator only supplies what the VBI slicer hardware would write to
DRAM: 42-byte EN 300 706 packets in the driver's ring buffer. The slicer rate,
the write-index convention and the GE/GOP pixel paths below are explicit
hypotheses. TEXT opens a page with visible text drawn by the firmware
(see "Verified connected output").

Reviewed 2026-12-20 against the hash-validated original image (static
disassembly). Corrections from that review are listed at the end.

Station spec: `atv-stations=MHZ[=PIC][@LEVEL][|NAME][|TEXT~LINE2~...][|NETWORK_ID][|PACKET_FILE]`.

## Firmware decoder path (original code, statically checked)

`tools/teletext_layout_proof.py` pins every instruction quoted here
(39 words, plus the 16 Hamming 8/4 codes in the decode table at 806466C0;
report in `evidence/teletext-layout-proof.json`).

1. **Descriptor setup, 80527F48.** The ring address is written as address/8
   into 1F206E70/71/74. Bit 27 of the address (bit 24 of address/8) selects
   MIU1 through 1F206E39 bit 0. The slot count goes into 6E75/6E78, and
   6E3D = 0x82 enables the slicer. The firmware never writes 6E79/6E7C.
2. **Ring reader, 805277B8 with empty test 805276B0.** "Data present" is
   1F206E41 bit 7 (80527F0C). The hardware write index W is 6E79 | 6E7C<<8
   (80527F20). The reader keeps a 1-based count R at 806D87D8 and reads slot
   `base + (R-1)*48`. It consumes slots up to W-1; W == 1 after a wrap means
   up to the last slot, and W == 0 resets R to 0. A reader reset (80527C1C)
   fills the ring with 0x20 and sets R = W. When fewer than two free slots
   remain, the driver counts an overflow ("TTX packet overflow...").
3. **Slot consumer, 80455070.** It requires slot byte 5 = 0x27 and copies the
   44 bytes `slot[4..47]` into the teletext core's ring (806C0564). The core's
   packet decoder 805C31E4 reads MRAG at ring offsets 2/3 (805C10E0), so the
   42-byte packet starts at slot byte 6. It never reads ring byte 0 (slot byte 4).
4. **MRAG and header.** 805C10E0 takes the magazine from the low 3 bits of the
   first MRAG nibble and the packet number from the second nibble plus bit 3
   of the first. Hamming bytes decode through the standard table, so the bytes
   are not bit-reversed. The page header (packet 0) is decoded inline in
   805C31E4 from ring offset 4 onwards.
5. **Packet 8/30.** Magazine 8, packet 30 calls 805C1B80 on ring+5. This
   is the generic six-byte page-link decoder (it has three other callers),
   not the header decoder. M1 is bit 3 of the S2 byte, and M2/M3 are
   bits 2..3 of the S4 byte. Subcode 3F7F means "none". A designation code
   below 2 is format 1: 805C4140 copies 13 raw bytes from ring+11 (NI, time
   offset, MJD, UTC, reserved) to core offset 4A0. Only the two NI bytes
   (4A0/4A1, read by 805B66B8) are used again, and 804530F8 bit-reverses each
   one. Format 2 Hamming-decodes the same 13 bytes. Both formats copy the
   20-byte status display from ring+24 through the parity table at 806465C0.
6. **Unmodelled source.** When core mode 806C0554 == 1, the driver reads a
   different, callback-fed ring instead (805274A8 / 8052737C, state at
   806D87B4). The model does not provide that source. 1F206E20 bit 0 is
   toggled by a routine with no direct caller (80527FDC) and is not modelled.

## What the model writes (Msd309Machine::vbiFeed)

Once the tuner locks a station and 6E3D bit 7 is set, the model writes
12 packets every 2 M dispatches (ASSUMED rate). It caps each batch at
slots-4 so the driver's overflow check never trips. Each slot is written by
`writeVbiSlot` (src/video/vbi_slot.hpp): bytes 0..4 are zero, byte 5 is
0x27, and bytes 6..47 hold the packet. After a batch, the model sets
6E41 bit 7 and W.

* **Write index (ASSUMED convention).** W is the 1-based index of the last
  slot written. The driver reads only up to W-1, so the newest packet of
  each batch is consumed with the next batch. Real hardware may instead report
  the slot in progress. That would be equally consistent with the driver, and
  no evidence decides between the two. The producer position is taken from
  the W register itself, so it survives snapshots and ring reconfiguration.
  The field clock restarts on cold boot and on snapshot load, so loading a
  state does not dump a whole ring of catch-up packets.
* **Generated page.** Page 100: the header (name + "100 Manta"), a
  double-height name row (0x0D), a blank row 2 (the lower half of the double
  height) and one row per `~`-separated text line. Then 8/30 format 1:
  designation 0, initial page 100/0000, NI from the station spec (bit-reversed
  per byte, as 804530F8 expects), and the status display = name. The time
  offset/MJD/UTC/reserved bytes are filler; the firmware stores them but never
  reads them back. Hamming 8/4 and odd parity follow EN 300 706.
* **Packet files.** See below. The file's packets are looped unchanged and the
  generated page and 8/30 are suppressed.

Native example: `--exploratory-atv-stations "55.25|||0|capture.ttx"`.
Runtime `atv-stations=` uses the same syntax. Invalid station lists are parsed
before replacing the active list. `MANTA_VBI_LOG=1` logs the descriptor and
write index (read once at startup).

## Teletext packet files

The antenna controls accept `.ttx` / `.t42` files as an alternative to generated
text. Select **Teletext .ttx file…**, then **Connect antenna**. Tune the station
and press TEXT. **Use text fields** switches back to the generated page.
If the file contains other page numbers, select them with the remote digits.

Accepted formats are concatenated 42-byte teletext packets (two MRAG bytes and
40 coded payload bytes), or 45-byte packets prefixed with `55 55 27`. This
matches [VBIT2 t42/raw output](https://github.com/peterkvt80/vbit2/wiki/Manual-configuration).
Files must be non-empty, complete packets, and at most 16 MiB. This does not
parse TTI text, CEBRA containers, MPEG transport streams or bit-reversed captures.
The extension alone does not identify a container format.

The model strips only the optional framing, loops packets in file order, and
feeds the VBI ring while tuned. The original firmware decoder and renderer
handle the pages, colour codes, parity and Hamming codes. A file without
packet 8/30 does not receive a generated ID. Uploaded files stay in the
current browser page's memory; after restarting the emulator, connect the
antenna again.

`tools/teletext_test_stream.py` creates small deterministic page-100 streams.
`tests/teletext_file_web_regression.py` verifies 42/45-byte equivalence and a
different uploaded body through the actual WASM firmware and virtual remote.

## Rendering path (TEXT)

On 2026-11-05, TEXT from `atv-1p3B.snap` (original snapshot options, the
native binary of that time) stopped on GE fill 0030 at dispatch 1,404,995,712:
destination format 9 (register 34=0901), address 8368F000, 496x280, pitch 496.
`evidence/teletext-recovery-stop.json` records the request; see
[handoff.md](../handoff.md) for the recovered state. The fixes below took the
sequence past that stop to a displayed page.

### TEXT graphics fix

Native entry tracing shows 80455DF4 calling the destination binder with format
4, then 80455E88 explicitly rebinding that same buffer as format 9 for a zero
clear. The firmware address helpers at 80525DD0/DD8/DE8 extract logical bit 27,
mask the lower 27 bits and encode the selector as GE bit 31. Thus GE 8368F000
addresses MIU1 offset 0368F000 (backing offset 0B68F000), rather than a MIPS
virtual address. The static proof script pins these original instructions too.

The fill model now supports format-9 zero only (zero is invariant between
RGB555 and ARGB1555). The original 496x280 request has 496-byte pitch and
992-byte rows; writes overlap and cover 139,376 bytes. This is accepted for
this zero-clear format. Other format-9 colours stay guarded. Mapped-memory
callbacks now accept the configured MIU1 bank as well as MIU0 and reject the
hole left by a reduced MIU0 configuration. The full extent is validated before
the first write; absent or undersized MIU1 still refuses completion.

The following I8 copies now support both MIU banks and the original GE-init
register 59 value. Height-minus-five requests require the already existing
`--exploratory-ge-height5-full-copy` hypothesis. Command 1030 in I8 is accepted
only with the existing gradient/I8 hypotheses and zero index-channel deltas;
other indexed gradients still stop. The resumed TEXT sequence subsequently
reaches its 1.46B budget with enabled, latched GOP bank 1/window 0, format 4,
496x280 at MIU1 offset 0368F000. This is distinct from displayed pixels.

### Palette DMA and indexed preview (opt-in)

`--exploratory-gop-palette-dma`: main palette upload 805395B0 uses the
8053A540 record writer, not the previously modeled CPU write pulse. Records
are eight bytes: B,G,R,A,index,0,0,0. Original 8053779C..77DC splits the DMA
base between logical 1F0C bits 15:9 (address bits 18:12) and 1F0E (bits 34:19).
80539258..92B0 writes count-minus-one in 1F0C bits 8:0 and starts logical
1FF0 bits 1:0. Only mode 1000 is decoded. MIU1 selection and immediate transfer
timing are explicitly assumed. No IRQ, ACK or completion-status bits are set.
All records and source-memory provenance are checked before any palette change.
The option can be added on a superset snapshot load; palette content remains
part of the existing serialized palette state.

`--exploratory-gop-indexed-preview`: host-only diagnostic decoding of format-4
pixels through guest-uploaded mode-1000/3000 entries as ARGB8888 (assumed
palette interpretation). No palette defaults are supplied. A used undefined
entry prevents composition of that window. Mode 2000 remains undecoded.
`MANTA_GOP_PALETTE_DUMP=1` includes raw entries/modes in the diagnostic summary.

### Verified connected output

`tests/teletext_graphics_regression.py` runs two received text bodies with the
same station name. Both reach 2B dispatches without a GE stop and produce
different enabled-GOP frames (496x280 / 138,880 covered pixels). The captured
page visibly contains RECOVERY and ALPHA TEXT, drawn by the original firmware.
See `evidence/teletext-graphics-validation.json` and
`evidence/teletext-graphics-preview.png`. This uses the explicit hypotheses
above and is not a measurement of Titania4 pixel conversion or panel scaling.

The generator's initial-page field previously encoded 110, preventing the
page100 body from being selected. It now encodes units/tens 00 and magazine 1
in byte 10 bit 4, with subcode 0000, per table 18 of
[EN 300 706](https://www.etsi.org/deliver/etsi_en/300700_300799/300706/01.02.01_60/en_300706v010201p.pdf).
Body rows start at 3 to leave room for the double-height name. GOP blend-disabled
coefficient 3F is honored for indexed preview, so zero-alpha uploaded palette
entries can still be displayed with constant opacity. TV channel-name storage
remains unverified.

### GOP output size correction

Original 80539824 (horizontal) and 8053979C (vertical) program source/output
ratios with 12 fractional bits into logical 1F6A / 1F6C, engine-bank offsets D4/D8.
The connected TEXT request is 496/1920 and 280/1080, yielding 0422/0425. The
indexed diagnostic preview now samples the guest buffer using those known
ratios under its explicit nearest-sampling hypothesis. It no longer places the
496x280 source buffer unscaled in the panel corner. Connected native and WASM
tests now require 1920x1080 output and 2,073,600 covered pixels.

## Review corrections (2026-12-20)

* The "header page-number decode 805C1B80" note was wrong: 805C1B80 is the
  six-byte page-link decoder, used here for the 8/30 initial page.
* The comment that W is "as the driver reads it" overstated the evidence.
  The driver consumes through W-1; the convention is now labelled ASSUMED.
* The producer kept its slot position in an unsaved member. After a snapshot
  load it restarted at slot 0 while the restored driver's R pointed elsewhere,
  and the unsaved field clock produced a catch-up burst. The position now
  comes from the W register, and the clock restarts on load.
* The `MANTA_TTX_OFF` / `MANTA_TTX_REV` knobs were removed. The layout is
  pinned by the original instructions, the reverse option contradicted the
  verified Hamming table, and `MANTA_TTX_REV` was read with `getenv` on
  every slot write (hot path).
* Checked after the fixes on the Linux native build: from the live save state
  (`site/live/state.snap`), TEXT shows firmware-drawn page 100 with the station
  name and the body text, and two bodies give different frames
  (`evidence/teletext-review-validation.json`,
  `evidence/teletext-review-snapshot-resume.png`).
* The early investigation log claiming TEXT does not open a page is obsolete
  (see "Verified connected output"); its useful facts are folded into the
  decoder-path section above.

For TV-banner naming, see [ATV identification](atv-channel-identification.md).
