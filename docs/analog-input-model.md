# Generated YPbPr / VGA input signal (EXPLORATORY)

Run-time remote functions, off by default (strict runs are unchanged), like plugging a cable:

* `ypbpr-signal=MODE` / `ypbpr-signal=off`: component (YPbPr) input.
* `vga-signal=MODE` / `vga-signal=off`: VGA (PC) input.

`MODE` is any name from the HDMI mode list (`src/video/hdmi_modes.hpp`: `1920x1080@60`, `1920x1080i@50`, `1280x720@50`, `1024x768@60`,
`720x576@50`, `640x480@60`, ...). The picture is the shared `input-picture=FILE.bmp` (empty = built-in). Both cables can be plugged at the same
time as HDMI; each one answers only while the firmware selects its own connector. The run summary reports `exploratory_ypbpr_signal` /
`exploratory_vga_signal` while a cable is plugged. Direct source keys: YPbPr raw `0xEF`, VGA raw `0xF5`.

The timings are generated from standard CEA-861 / VESA values (same generator as HDMI, docs/hdmi-input-model.md). Nothing here is a measurement
of the real board, and no analog waveform (sync-on-green, ADC sampling, phase) is modelled.

## What the firmware programs (write log, live state, key at +120 M, log from 1400 M)
| register | YPbPr | VGA | HDMI1 | reading |
|---|---|---|---|---|
| SC bank 1 reg `0x02` | `0x4F0` / `0x470` | `0x80` / `0x0` | `0x487` / `0x407` | bits 2:0 = 0: analog ADC path (7 = HDMI, 4 = CVBS/VD) |
| `1F204A04` | `0x6000` | `0x4000` | `0x0` | ADC input mux, separates YPbPr from VGA (meaning inferred) |
| `1F204C00` | `0x895` (1080p60), `0xA4D` (1080i50), `0x66F` (720p60), `0x6BD` (576p50) | `0x538` (1024x768@60, after auto adjust) | not written | ADC PLL divider = samples per line - 3 (inferred from the values: 2200, 2640, 1650, 864 x 2) |

## Model
* The IP1 mode detector (SC bank 1 regs `0x1E`/`0x1F`/`0x20` and window regs `0x12`..`0x15`) answers the generated timing only while bank 1
  reg `0x02` bits 2:0 = 0 **and** `1F204A04 & 0xF000` = `0x6000` (YPbPr cable) or `0x4000` (VGA cable). Selecting the other analog connector
  keeps that one at no signal (tested: YPbPr plugged, VGA selected -> blue screen, no picture).
* Presenter: same path as HDMI (main-window mute, display window, colour matrix). The analog capture window (bank 1 regs `0x04`..`0x07`) is
  counted in ADC samples, so its H values are divided by `(1F204C00 + 3) / mode H total` (2 for 576p component, 1 for the HD modes).
  ASSUMPTION: the H origin of the analog capture is the same as the HDMI data-enable window; that is unknown for the analog path.

## Results (host run of the live state, cable plugged at +10 M, source key at +120 M, INFO at +400 M)
| input | the firmware's own INFO banner | picture |
|---|---|---|
| YPbPr 1080p60 | **YPBPR 1080p@60Hz** | full screen ([png](../evidence/analog-inputs/ypbpr-1080p60.png)) |
| YPbPr 1080i50 | YPBPR 1080i@50Hz | full screen after the firmware settles |
| YPbPr 576p50 | YPBPR 576p@50Hz | full screen, ~62 px black left border (the firmware's capture H start is 70 px vs the generated 132 px back porch; see ASSUMPTION) |
| VGA 1024x768@60 | **VGA 1024x768@60Hz** | small black left border (same reason) |
| VGA 1280x720@60, 1920x1080@60, 1360x768@60, 800x600@60, 640x480@60 | "Auto Adjusting..." dialog, then the picture (since 1.2.1, see "Auto Adjust") | full screen ([before](../evidence/analog-inputs/vga-1080p60-before-stuck-auto-adjusting.png), [after](../evidence/analog-inputs/vga-1080p60-after-auto-adjust.png)) |
| none / unplugged | NO SIGNAL | blue screen, as on HDMI |

MENU still opens over the picture; on VGA the Picture menu's "PC Setting" page applies.

## Auto Adjust (EXPLORATORY ADC auto-phase handshake, 1.2.1)
Every tested VGA mode except 1024x768@60 makes the firmware run its auto adjust. Before 1.2.1 it did not finish at 1920x1080@60: the
dialog stayed up over a cropped picture (host run: 3 billion dispatches after the key, still "Auto Adjusting..."). What it waits on (firmware code, runtime image):

* Phase search `805E86E8`: coarse then fine steps over the ADC phases; each step sets the phase (`805EA19C`), waits, and reads a sample.
* Sample reader `805F2244`: polls SC bank 1 reg `0x19` bit 1 (`805FCFA0`, bank 3 for the sub window) while it reads 1 (at most 500 polls),
  then while it reads 0 (at most ~1000), then reads the 32-bit value in regs `0x1B:0x1A` (`805FCF18`) and keeps it only if bit 1 still reads 1.
  Up to 100 tries, otherwise the sample is 0.
* Neither register was answered, so every sample timed out after ~100 000 MMIO polls (146 M reads of `1F205E64` in one run), and the
  search ran far past the dialog's life.

Model (`Riu::autoPhaseActive`, `riu.hpp`): only while a generated VGA/YPbPr signal is selected on the analog path (bank 1 selected, bank 1
reg `0x02` bits 2:0 = 0, ADC mux selects that cable). Bit 1 of reg `0x19` reads 4 polls low, 4 polls high, which meets the reader's bounds;
the other bits of reg `0x19` read back as written. Regs `0x1A`/`0x1B` read a constant (`0x00100000`), the same at every phase, because a
generated signal has no sampling phase; the search therefore keeps its first phase. The ready bit's real timing and the value's scale are
**unknown**: nothing here describes the real ADC. The run summary reports `exploratory_adc_auto_phase_reads`. YPbPr does not run the phase
search (0 reads in a YPbPr 1080p60 run), so it is unchanged. Strict runs never plug a cable, so they are unchanged too.

Results (host run of the live state, Linux `manta_native_linux`, cable at 1310 M dispatches, VGA key at 1420 M): 1920x1080@60, 1280x720@60,
1360x768@60, 800x600@60 and 640x480@60 all finish the auto adjust (527 to 639 handshake reads) and show the picture full screen; the same
1080p60 run now takes 6 s instead of 85 s.

## Not modelled
* Sound (no audio DSP model; separate work), SCART RGB, sync-on-green and analog sync separation, ADC phase / clock auto-adjust accuracy (the
  firmware reads the generated window and the constant auto-phase value above, so auto adjust ends on values that are not checked against a
  real ADC).
* Browser page and wasm: not rebuilt here (no Emscripten in this session). The worker only needs `key('ypbpr-signal=...')` / `key('vga-signal=...')`.
