# Virtual USB pendrive (`--exploratory-usb-pendrive IMAGE|FOLDER`)

EXPLORATORY and opt-in. Strict mode is unchanged (the option is off by default and nothing here runs without it). Everything below that is not
read from the original firmware is a labelled assumption, **not** a Titania4/MSD309 measurement.

**What works now (1.5.0):** browsing, TEXT, photos (baseline JPEG), mp3 music, H.264 and MPEG-2 movies, DTV recordings, software update, folder sticks and
eject. Photos, movies and recordings need the coprocessor options, which the desktop app passes; the browser build does not, and the Android app has no way
to plug in a stick. Sections below are in the order the work was done. Related: [usb-movie.md](usb-movie.md), [file-audio-model.md](file-audio-model.md), [pvr-record.md](pvr-record.md).

## What the original driver tells us (static + dynamic evidence)

* Port 0 register bases come from the table at `0x80658000` (initialised data): UHC `BF204800`, UTMI `BF207500`, USBC `BF200E00`
  (port 1 of the firmware: UHC `BF201A00`, UTMI `BF207400`, USBC `BF200F00`). Registers are 16-bit RIU registers on a 4-byte stride
  (`803BD8F8` & co: byte index `i` lives at `base + (i & ~1) * 2 + (i & 1)`).
* The UHC register layout is the Faraday **FOTG210** EHCI layout (Linux `fotg210.h`): `CAPLENGTH = 0x10`, `USBCMD 0x10`, `USBSTS 0x14`,
  `USBINTR 0x18`, `FRINDEX 0x1C`, `PERIODICLISTBASE 0x24`, `ASYNCLISTADDR 0x28`, `PORTSC 0x30` (bit0 CCS, bit1 CSC, bit2 PE, bit8 PR).
  Evidence in the firmware: `UHC[0x10] & 0x20` (ASE) is cleared in a loop; `UHC[0x31] & 1` (PORTSC.PR) is polled after a port reset; the
  QH `info1` word is edited with `ins ..., 0xc, 2` (endpoint speed) and bit 7 is cleared (inactivate-on-next-transaction), i.e. standard EHCI
  queue heads built in DRAM.
* The driver programs **KSEG1 aliases** (`0xA070CCA0`) into `ASYNCLISTADDR`; the model masks the low 29 bits like the MIU does.
* The driver uses the **dummy-qTD technique**: it copies a new qTD *into* the qTD that `QH.qtd_next` already points at (inactive), so the
  controller must leave `QH.qtd_next` pointing at an inactive qTD instead of advancing past it.
* `UHC[0x41]` bits 2:1 are the detected host speed (`" Host type:%x"` log string); `2` selects the high-speed branch.
* `BF203D98` / `BF203D9D` are read by the init state machine (`8054E3C0` family) as chip id / revision; the project's existing inferred
  Titania4 chip id `0x18` (`BF003D98`, `--candidate-chip-id`) is supplied for the `BF203D98` mirror and revision `0` for `BF203D9D`
  (`--exploratory-mmio-bits 1f203d98:ff:18 --exploratory-mmio-bits 1f203d9d:ff:00`). Mirror assumption, unverified.

## What the model does

`src/peripherals/usb_host.hpp`:

* **Attach**: the device appears once the guest has powered the port-0 PHY (UTMI PWRCTRL bit 15 = 0); USBC+0x10 line state reports D+ (full-speed J),
  PORTSC.CCS/CSC set. The `--exploratory-usb-no-device` hypothesis is superseded for port 0 when a pendrive is attached.
* **Port reset**: `PORTSC.PR` completes after a provisional 20,000 guest ticks (or when the guest clears it); the device is then high-speed.
* **Host controller**: USBCMD/USBSTS/FRINDEX/PORTSC and the extension block `0x34..0x4F` (plain storage, reset 0 assumed). The asynchronous
  schedule is walked while `RUN && ASE`; qTDs (SETUP / IN / OUT, buffers across five pages, data-toggle bit, IOC, short-packet alternate pointer)
  are executed against the device and written back to DRAM. No periodic schedule, no interrupt line to the CPU (the firmware polls).
* **Device**: one bulk-only mass-storage function (standard descriptors, GET_MAX_LUN, BOT CBW/CSW) with SCSI TEST UNIT READY, INQUIRY,
  REQUEST SENSE, MODE SENSE(6/10), READ CAPACITY(10), READ FORMAT CAPACITIES, READ(10), WRITE(10), START STOP, PREVENT/ALLOW. Writes stay in
  memory (the image file is never modified) and are part of snapshots as dirty blocks.
* **Snapshots**: a `usb` section holds controller + device state; restoring checks an FNV-1a hash of the image file.

## Image tool

`python tools/make_pendrive_image.py OUT.img DIR [--size-mib 128] [--cluster-kib 1|2|4|8|16|32]` builds an MBR + FAT32 image (VFAT long names, 1 KiB
clusters by default) from a folder. The firmware's recorder refuses a 256 MiB stick ("No Disk Space"); use `--size-mib 1024 --cluster-kib 4` or a folder stick for REC.

## Results (original firmware, no patches)

From the NO SIGNAL checkpoint: SOURCE, DOWN x5, OK (USB). The firmware enumerates the stick (GET_DESCRIPTOR device/config/strings,
SET_ADDRESS, SET_CONFIGURATION, GET_MAX_LUN, INQUIRY, READ CAPACITY, READ(10) of the MBR, boot sector, FAT and directory) and the original
media player changes from "No Device" to **"USB 2.0"** with PHOTO / MUSIC / MOVIE / TEXT. OK on PHOTO shows the original drive page
("Return", "C", "1 / 1"): the firmware parsed the partition table and FAT32.

## Not verified / open

* Reset values of the MStar UHC extension registers, the port-reset duration, high-speed signalling, the chip-id mirror and every
  value above marked as assumed.
* Photo, movie and sound decoding were open here at first and are modelled now, see the sections below and the related pages.

## With the coprocessor and JPEG block (`--exploratory-copro --exploratory-copro-jpd ...`, IRQ-capable engine in `work/build-irq`)
The USB photo browser now runs end to end from a checkpoint saved at the drive page (`copro-drive.snap`, made with the pendrive attached from 1.3B): the original media player enumerates the stick,
shows C:\ with Return / PHOTO, and the file browser's thumbnail requests go through the coprocessor's STILLIMAGE path: Gradient.jpg (1280x720, scale 1) and Test_Pattern.jpg (640x480) are decoded by the
JPD model, and 250 YUV422 -> ARGB1555 GE stretches (`--exploratory-ge-yuv-stretch`, BT.601 full-range, nearest; all labelled assumptions) were retired in a 2.345B-dispatch run without a stop.
Note: `--diagnostic-riu-zero-unknown-reads` must keep the USB line-state hypothesis (fixed): without it the guest never saw the stick.

## Photo on screen (exploratory presentation, `--exploratory-mvop-plane`)
The original MVOP HAL (writes from `80545xxx`) programs RIU `0x1F202884/88` = frame base / 8 (`0x00646000` -> `0x03230000`, the framebuffer the GE stretch just filled), `0x1F202894` = width (1904), `0x1F202898` = height (1050).
The preview shows that framebuffer (assumed packed YUV 4:2:2, BT.601 full range, nearest scaled to the canvas) behind the GOP layers; with `--exploratory-video-plane black --exploratory-gop-black-colorkey` (a labelled hypothesis: opaque black OSD pixels are see-through)
the opened photo appears behind the browser: `evidence/usb-photo-mvop-plane-diagnostic.png` (Test_Pattern.jpg: JPEG decoded by the JPD model, stretched by the original GE commands). No MVOP enable bit is modelled, so a stale picture can remain after leaving the viewer.

## Videos on the stick (session 12, first probe, superseded)

Movies play since 2026-12-21, see [usb-movie.md](usb-movie.md).
Stick with `/MOVIE/*` clips (320x240, 3 s, ffmpeg test sources), media browser MOVIE tab, snapshot flow `copro-ns-vid2` -> `vid2-drivelist` (stick image is part of the snapshot fingerprint: a new stick needs new snapshots).
* All files are listed. Pressing OK on a file: **H.264/AAC `.mp4` is accepted** (red check mark, no popup); **XviD `.avi`, DivX `.avi`, H.264 `.mkv`, MPEG-2 `.mpg` (MP3/MP2 audio) show the firmware's own "Unsupported File" popup** (`804E4EA0`, called from `804E380C`).
* With watches on `MDrv_MVD_Init` (`8051145C`), `HAL_MVD_LoadCode` (`80513650`), `MDrv_MVD_SetCodecInfo` (`80512C10`) and "Enter Mvd Page" (`80461858`): **none runs** in any case, so the verdict is software only, before any decoder hardware. The mp4 mark also starts no decoder; the playback key (PLAY) is not identified, a second OK did nothing visible.
* Unknown: why the other containers/audio are refused (candidates: the MP3/MP2 audio, the probe reading the stick). Next cheap test: the same clips with AAC or no audio; then find the PLAY key.
* The firmware contains MVD (`MDrv_MVD_*`, own firmware via `HAL_MVD_LoadCode`) and HVD (H.264) drivers; neither decoder is modelled.

## Run speed note (session 12)
A profile of a 650M-dispatch headless run showed 97% of the time in the preview composer (`collectGopLayers` / `composeGopPreview` plus memcpy), because `--gop-frame-history` composes the full 1920x1080 preview every 2^14 dispatches. `--gop-history-interval-log2 N` (diagnostic, default 14 = unchanged output) makes it coarser; with N=20 the same run took 2.8 min instead of 32 min. Remaining top cost: `codeHook` 17%, preview 12%, OR1K core 6%, `pushRecent` 5%.

## Hot plug and the browser stick (2026-11-04)
* `usb-insert=IMAGE` (a remote-queue function, e.g. `--ir-script 1302000000:usb-insert=stick.img`, or the web page's **Plug in** button) inserts the same
  device model into a running machine: `Msd309Machine::insertUsbImage` attaches the image, wires the DMA/PHY bus and `UsbHost::adopt` takes over the UHC
  registers the guest had already programmed (USBCMD, USBINTR, port power, extension block) while no model was present. `usb-eject` came later, see "Folder sticks, eject and export".
* From the NO SIGNAL snapshot: insert, SOURCE (0x41), DOWN x5 (USB), OK. The original driver resets the port, enumerates (descriptors, SET_ADDRESS,
  SET_CONFIGURATION, BOT/SCSI) about 4-5 s of firmware time later, and the media player shows **USB 2.0** with PHOTO / MUSIC / MOVIE / TEXT; TEXT lists the
  files with their long names (`C:\`, folders, pages). Native run: 239 transactions, 86 SCSI commands, 59 blocks read.
* `site/live/pendrive.js` builds the image in the browser (same FAT32 layout as `tools/make_pendrive_image.py`, root directory may span several clusters;
  files up to 128 MB in total). The worker writes it to the in-memory file system, sends `usb-insert=/data/usb.img` and deletes the file after the device
  model has its copy. Photo/video decode need the coprocessor/JPD/MVOP options, which the browser profile does not include.
* Firmware updates from a stick also need the SPI NOR write candidate (`--candidate-spi-nor-write`), which the browser profile has.

## USB software update runs to "Success." (2026-11-04)
Path (original menus): SOURCE -> ATV, MENU, CHANNEL tab, `Software Update(USB)`, OK, LEFT/RIGHT. Native run from the NO SIGNAL snapshot with the stick hot-plugged prints:
`File size: 0x007E0000; Flash size: 0x007E0000 ...`, `Copying image from USB to DRAM`, `CRC32 Integrity Check pass !!`, `Comparing image...`, `Erasing...`, `Writing...`,
`Verifying...`, **`Success.`**, `Update Time: 9 sec` (3 block erases, 789 page programs into the copy-on-write flash overlay).
What the original code requires and what had to be modelled:
* `8045A128`: the file must be called `MERGE.BIN` and be at most `0x7E0000` bytes (flash minus its last 128 KiB); a full 8 MiB dump is refused silently.
* `80546ABC`: BDMA CRC32 (mode `0x330`, MSB-first, poly `04C11DB7`, seed 0) over the whole file must be **0**, i.e. the file ends with its own big-endian CRC32.
  A plain dump fails here. `site/live/pendrive.js makeMergeBin` (page checkbox) cuts a dump to `0x7E0000-4` bytes and appends that CRC; `scratchpad sign_merge.py` did the same natively.
* After the CRC pass the updater copies the 0x50-byte image header with BDMA mode **`0x3030`** (MIU0 -> MIU0, destination repeated in the poly field, seed 0):
  now accepted by `--exploratory-bdma-mem-copy` (same framing as the original `0x3035`; inferred, not hardware-verified).
* SPI ISP fix: the block-erase routine `8053CE50` sends WREN (`06`) through SPI_COMMAND, then `3333` to `+A8` and `D8` + three address bytes through WDATA.
  The model kept the WREN transaction open, so the flash saw `06 D8 a a a` and ignored the erase ("Error: Flash Blanking"). `SpiIsp` now ends a lone WREN
  transaction (CS rise, WEL latched) when data mode starts; the original sequence proves the boundary (D8 must begin a new command).
* Live profile adds `--exploratory-bdma-crc-miu` and `--exploratory-bdma-mem-copy`; both are allowed on snapshot load. Summary gains
  `spi_nor_blocked_by_protection` / `spi_nor_status_writes`.

## Folder sticks, eject and export (2026-12-20)
* `--exploratory-usb-pendrive FOLDER` and `usb-insert=FOLDER` accept a host folder. `src/storage/fat32_stick.hpp buildFolderStick` turns the whole tree
  into a **2 GiB** MBR + FAT32 disk in memory (partition at LBA 2048, 32 reserved sectors, two FATs, 16 KiB clusters, VFAT long names with unique 8.3
  aliases). Only metadata and file data are stored; the free tail is sparse (`UsbMassStorage(image, capacityBlocks)`): blocks there read as zero until the
  guest writes them, so a 2 GiB stick costs what its files cost. The capacity matters: the firmware's PVR checks free space before it records.
* `usb-eject` (remote function, Qt **Eject** button) unplugs the stick: PORTSC reports the disconnect (CCS 0, CSC 1, PE 0 with PEC, USBSTS port change) and
  the firmware's own driver sees it go. Another `usb-insert=` is accepted afterwards (the model keeps the UHC registers it already holds).
* Export: on `usb-eject`, and when the run summary is written while a stick is still in, `fat32::exportNewFiles` walks the FAT32 file system the guest
  left on the stick and copies every file that does **not** exist on the host yet: into `--exploratory-usb-export DIR` if given, otherwise back into the
  folder a folder stick was built from. Host files are never overwritten or deleted. This is how the firmware's recordings (`_MSTPVR/*.ts`) come out.
* Summary `exploratory_usb_pendrive` gains `plugged`, `host_folder`, `folder_files`, `folder_bytes`, `capacity_mib`, `exported` and `export_error`.
* Snapshots of a folder stick hash the built image, so they resume only with the same folder content (same rule as an image file).
* Qt Control Centre: **Choose folder…** + **Plug in** sends `usb-insert=FOLDER` (unless MERGE.BIN signing is needed, which still builds an image);
  **Eject** sends `usb-eject`. The web page still builds an image in the browser (no host folder there).
* Tests: `core_tests` covers the sparse tail, WRITE(10) into it, unplug/replug, and a folder -> stick -> export round trip (long names, sub-folders,
  multi-cluster file, no overwrite on a second export).

## Photos from the live profile: thumbnails and full screen (2026-12-21)
From the site/live NO SIGNAL snapshot, PHOTO thumbnails and the full-screen viewer now work for baseline JPEGs. Flags on top of the live profile
(the profile's mailbox-ack mmio-bits hypotheses `1f206700`/`1f206728`/`1f206729` must be dropped, as the Qt frontend already does with the real coprocessor):
`--exploratory-copro --exploratory-copro-jpd --exploratory-copro-zero-unknown-reads --exploratory-ge-yuv-stretch --exploratory-mvop-plane --exploratory-copro-mips-irq 104`
plus three new or extended EXPLORATORY options, each fixing one observed failure:

| Option | Failure without it (original firmware's own messages) | What it assumes |
|---|---|---|
| `--exploratory-copro-uart-pace` | copro UART: `[ImageDecoder] ERROR!! Version Nth Mis-Match (60; 0)`: the decoder's 16-try check of the shared-memory version word (0x8AC0F0) finished before the MIPS had written it, because UART prints took no time | the copro UART reports busy (LSR THRE/TEMT clear) for 160 x divisor core clocks after each byte (UART clocked like the core) |
| `--exploratory-copro-realtime` | job runs `INITED --> BEFORE WORKING --> WORKING`, then `WORKING --> STOPPED, error: 0x0002` and the TV shows "Unsupported File". MIPS `80438d58..80438dcc` reads shared word 3 (0x8AC00C, the copro heartbeat the copro bumps every 300 copro-ms at `6e40..74d0`) once per poll and sends stop (class 0x2B cmd 0x12) after 5 polls without change | the host's post-boot speed policy skipped the copro idle loop without servicing its tick interrupt, so the copro millisecond clock stood still. With this the idle loop runs 0x400 instructions per 0x4000 MIPS dispatches (enough to take the tick) and the rest is added to its timer; busy code runs 1:1. Measured cost: 1.8B-dispatch live run 23.6 s -> 25.1 s |
| `--exploratory-ge-pitch-wrap` (extended from blend copy to plain BitBlt) | slideshow wipe transition: strict stop "GE BitBlt exceeds programmed pitch (dst right 1920 pitch 3840 ...)" | hypothesis B5: a row past the pitch is addressed linearly (counted in `ge_bitblt_pitch_wraps`) |
| `--exploratory-ge-pitch-wrap` (also B6) | slideshow mosaic transition: strict stop "GE BitBlt coordinate outside corroborated field (dst 1800,1020..1919,1011 src 1800,1020 120x65523 ...)": a last tile with bottom < top and the library's height-5 source height | hypothesis B6: such an inverted rectangle draws nothing (counted in `ge_bitblt_inverted_skips`) |

The JPD model (`src/peripherals/jpd.hpp`) now also takes Y sampling 2x1 (4:2:2), 1x1 (4:4:4) and 1x2, and scale codes 2 and 3 (1/4, 1/8: the driver uses 1/4 for a 4032x3024 photo -> 1008x756).
Copro mailbox meaning, from the copro's own task loop (`0x4ac0` maps the command to an event bit): class 0x2B cmd 0x10 = init, 0x11 = start decode, 0x12 = stop; replies 0x80 header info, 0x81 started, 0x82 stopped.
STOPPED error 0x0001 = decode done (`[Still Image] Decode done.`), 0x0002 = stopped by the MIPS while working.

Checked (evidence/usb-photo/): 640x480 4:2:0 (thumbnail, info box, full screen), 800x600 4:2:2 and 4:4:4, 4032x3024 4:2:0 at 1/4, all full screen;
`before-unsupported-file.png` is the same 4:2:0 file without the new options.
Not working / not modelled: progressive JPEGs (the firmware's software path feeds the JPD something the model rejects: "JPD: invalid Huffman code", then the MIPS restarts the copro);
a JPEG with every component sampled 1x2 (ffmpeg `yuvj444p` output here) is refused by the original decoder itself (`[JPEG] init error, -226`), not by the model.
