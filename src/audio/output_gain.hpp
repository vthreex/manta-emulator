#pragma once
// EXPLORATORY audio output gain stage (docs/audio-dsp-core.md "Speaker volume").
//
// Established from the ORIGINAL firmware:
//  * Its absolute-volume routine (804FEDDC, path 5) writes the speaker volume to 1F225B18 bits 6:0 ("vol1", mask 0x7F) and the
//    fraction to 1F225B50 bits 6:4 ("vol2", value << 4, mask 0x70); MUTE sets 1F225B18 bit 7. VOL+/VOL-/MUTE change exactly these.
//  * No program the firmware can load into either audio DSP reads these registers (all DSP code in both flash streams scanned),
//    so the gain is applied after the DSPs, by the output hardware.
//  * The firmware's own volume curves (0x80673C24 ...) run from 0x7F00 (volume 0) down to ~0x0700, low byte 0..7, and it writes 0x0C
//    as the default of the fixed paths.
// HYPOTHESIS (not measured on a set): vol1 is attenuation in 1 dB steps with 0x0C = 0 dB, vol2 adds 1/8 dB steps, vol1 = 0x7F is
// silence (the curves' volume-0 entry). Gain changes ramp over 5 ms to avoid clicks (the real ramp is unknown).
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace manta {

struct OutputGain {
  // Returns the linear gain for the given register bytes; known=false -> unity (nothing written yet, no claim).
  static float linear(uint8_t vol1Reg, uint8_t vol2Reg, bool known) {
    if (!known) return 1.f;
    if (vol1Reg & 0x80) return 0.f;   // mute bit
    const unsigned vol1 = vol1Reg & 0x7f;
    if (vol1 == 0x7f) return 0.f;
    const double db = -(double(int(vol1) - 0x0c) + double((vol2Reg >> 4) & 7) / 8.0);
    return float(std::pow(10.0, db / 20.0));
  }
  float current = 1.f, from = 1.f, to = 1.f;
  bool primed = false;
  // In-place gain on interleaved stereo int16; a change of `target` ramps linearly from the gain reached so far over 5 ms.
  void apply(int16_t* stereo, size_t frames, float target, unsigned rate) {
    if (!primed) { current = from = to = target; primed = true; }
    if (target != to) { from = current; to = target; }
    const float step = (to - from) / (0.005f * float(rate ? rate : 48000));
    for (size_t i = 0; i < frames; ++i) {
      if (current != to) { current += step; if ((step > 0.f && current > to) || (step < 0.f && current < to)) current = to; }
      for (int c = 0; c < 2; ++c) {
        const float v = float(stereo[i * 2 + c]) * current;
        stereo[i * 2 + c] = int16_t(v > 32767.f ? 32767.f : v < -32768.f ? -32768.f : v);
      }
    }
  }
};

}  // namespace manta
