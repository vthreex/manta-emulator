#pragma once
// Manta LCD4214 side-panel (local keypad) buttons.
//
// Source: the ORIGINAL firmware's own keypad driver, read from the stock image (docs/front-panel-keys.md):
//  * msKeypad_Init (804F1978) registers SAR channels 0 and 1 as the two keypad channels (table 806E8224 = {0, 1}).
//  * msKeypad_CH_GetKey (804F1574) takes 10 samples of the channel (reader jump table 804F13D4 -> BF002834 / BF002835),
//    counts the samples below each threshold of the channel's row in 80625460 (first match wins) and reports the key
//    code of a level that collected at least 9 of 10 samples (row in 80625450); a key must be seen on several polls
//    in a row before it is reported (repeat state 806E8221).
//      channel 0: thresholds 30 70 B0 E0  -> codes 1F 1E 41 FF   (CH+, CH-, SOURCE, none)
//      channel 1: thresholds 30 70 B0 00  -> codes 1C 15 40 FF   (VOL-, VOL+, MENU, never)
//  * the codes are the same bytes the IR path uses (configs/input/ir-keymap.tsv: 1F CH+, 1E CH-, 41 SOURCE,
//    1C VOL-, 15 VOL+, 40 MENU), so the firmware handles a side button exactly like that remote key.
// There is no POWER level on either channel: the standby button is not on the SAR keypad (it is not modelled).
//
// What the emulator supplies is only the voltage on the pin while the button is held: a level inside the bin the
// firmware itself defines. The real resistor ladder's voltages are not known, so the press is labelled EXPLORATORY.
#include <array>
#include <string_view>

namespace manta {

struct FrontPanelKey {
  std::string_view function;   // host function name the front ends send ("PANEL_VOL+")
  unsigned channel;            // SAR channel (0/1)
  unsigned bin;                // threshold level in the firmware's row (0..2)
  unsigned code;               // key code the firmware reports for it (same as the IR raw byte)
  std::string_view label;
};

inline constexpr std::array<FrontPanelKey, 6> kMantaFrontPanel = {{
  {"PANEL_CH+",    0, 0, 0x1f, "CH+"},
  {"PANEL_CH-",    0, 1, 0x1e, "CH-"},
  {"PANEL_SOURCE", 0, 2, 0x41, "SOURCE"},
  {"PANEL_VOL-",   1, 0, 0x1c, "VOL-"},
  {"PANEL_VOL+",   1, 1, 0x15, "VOL+"},
  {"PANEL_MENU",   1, 2, 0x40, "MENU"},
}};

// Firmware thresholds per channel (80625460), for the tests and the bin -> voltage choice.
inline constexpr unsigned kMantaPanelThresholds[2][3] = {{0x30, 0x70, 0xb0}, {0x30, 0x70, 0xb0}};

inline const FrontPanelKey* mantaFrontPanelKey(std::string_view function) {
  for (const auto& k : kMantaFrontPanel) if (k.function == function) return &k;
  return nullptr;
}

// Held voltage for a bin: the middle of the firmware's own range, as an 8-bit code of a 3300 mV reference
// (bin 0: 0..2F -> 18, bin 1: 30..6F -> 50, bin 2: 70..AF -> 90). Released = 3300 mV (code FF, above E0: no key).
inline constexpr unsigned kPanelBinCode[3] = {0x18, 0x50, 0x90};
inline constexpr unsigned panelBinMillivolts(unsigned bin) { return (kPanelBinCode[bin] * 3300 + 254) / 255; }

}  // namespace manta
