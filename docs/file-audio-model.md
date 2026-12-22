# MP3 playback in the MUSIC tab (`--exploratory-file-audio`)

EXPLORATORY, opt-in, reported in the run summary as `file_audio`. On in the desktop, browser and Android profiles since 1.5.0; checked on the native engine
only, and the Android app cannot plug in a stick. Needs `--candidate-audio-idma` and `--candidate-miu`. Code: `src/audio/file_audio.*`.

Without it, PLAY on an mp3 ends in the strict stop "audio IDMA readback before an initialized addressed memory transfer": the firmware reads the frame counter from the memory of a decoder that is not there.

## What is real

The original firmware opens the file, chooses the codec, starts, pauses and stops the decoder, seeks for FF/FB, and copies every block of the file into the decoder's input ring in guest DRAM. The model decodes only the bytes found there. The player screen, timer, end of song, Next and Repeat All are the firmware's own.

## What is not

The decoder (DEC) DSP program does not run. minimp3 decodes on the host, and PCM leaves on the virtual 312 MHz clock. Nothing here was measured on a set.

## Protocol

Read from the MIPS driver and from the firmware's own MP3 DSP program (load code 7 of the table at 806ACFD8, disassembled from the decompressed copy in DRAM). Logical register 2Exx is `1F225C00 + 2*xx` for even xx.

| Register | Address | Meaning | Evidence |
|---|---|---|---|
| 2EEC bits 4:0 | 1F225DD8 | command: 0 stop, 1 DVB, 2 TSP file, 4 play file, 5 browse, 6 pause | 804F7148 |
| 2EE0 bit 6 | 1F225DC0 | reset pulse | 804FC40C |
| 2E4A / 2E4C | 1F225C94 / 98 | write address / block size, in 8-byte lines from 0xB10800 | 80405BA8; DSP 0325..0333 |
| 2E50 = 3 | 1F225CA0 | "send a block", with interrupt hw 61 | ISR 804F9654; DSP 02B5..02D1 |
| 2E2C low byte | 1F225C58 | tag; a changed value means the block is in the ring | 80405C98; DSP 0312..0321 |
| 2E2A | 1F225C54 | lines of the block that the file could not fill | callers of 80405C1C, e.g. 8041CEFC |
| 2E40 / 2E42 | 1F225C80 / 84 | input level / PCM level, in lines | DSP 0289..029F; 804F72FC waits for PCM level 0 |
| 2E46 / 2E48 | 1F225C8C / 90 | play time: seconds, and units of 4 ms | 804FC114; DSP 040E..0423 |
| 2E54 | 1F225CA8 | decoded frames | DSP 040B |
| 2E56 / 2E57 | 1F225CAC / AD | bit rate index, layer, channel mode / sampling rate index | 804FD52C, 804FBFE4; DSP 6F81..6F8A |
| 2E58 | 1F225CB0 | bit 6 alive, bit 0 decoding | DSP 71D6..71DD |

Memory reads through the IDMA port (address bit 14 = data memory) are answered for DM FF6 (frame counter), FD8 (MPEG version), FDA, FDC, FDD, FE0 and PM FF7, FF8 (header fields). Any other address keeps the strict stop.

The DSP asks for one block of 0x200 lines (4 KiB) at a time and only while the ring has room for it plus 0x80 lines.

End of song: the last block carries its unread length in 2E2A. The next request gets an empty answer, the firmware then waits for the PCM level to reach 0, and about 4 s later it moves on.

## Assumptions

- **Ring position.** The ring is 0x20 KiB at 0x6E000 from the DEC base, the PCM buffer 0x70 KiB. The firmware's region setup (804FC284) writes start/size pairs 0x1B8/0x1F and 0x1D8/0x6F without a unit. 1 KiB is the only power of two that keeps the ring clear of the program's own buffers and still fits the 16-bit line address.
- **Load acknowledge.** The loader still times out waiting for the DSP's 0x33 ("DSP Re-active1: 1001"), so the DSP program is never uploaded. The model does not depend on it.
- **State load.** The decoder state is not saved. After loading a state taken in the middle of a song, playback is silent until the next PLAY.

## Limits

- MPEG audio and AAC in ADTS frames (FAAD2, used by movie sound tracks: [usb-movie.md](usb-movie.md)). WAV and WMA files open the player screen but stay silent, because their data is no audio frame the model knows and is dropped (checked with one file each, no stop). A plain .aac file in the MUSIC tab was silent before the AAC decoder was added and was not retried.
- The last frame (26 ms) can be lost, because the file length is only known in 8-byte lines.
- Command 3 (resync) and the A/V sync messages used by movies are not modelled. An unmodelled command stops the model and is counted.
- Volume and mute need `--exploratory-output-gain`.

## Checked

See `evidence/file-audio/`.
