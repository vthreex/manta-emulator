// Unit tests for the EXPLORATORY source sound player (src/audio/source_sound.*). No firmware needed.
#include "audio/source_sound.hpp"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

using manta::SourceSound;
static int failures = 0;
#define EXPECT(c) do { if (!(c)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

static void put16(std::ofstream& f, uint16_t v) { f.put(char(v)); f.put(char(v >> 8)); }
static void put32(std::ofstream& f, uint32_t v) { put16(f, uint16_t(v)); put16(f, uint16_t(v >> 16)); }
static std::string writeWav(const std::string& path, unsigned rate, unsigned ch, const std::vector<int16_t>& s) {
  std::ofstream f(path, std::ios::binary);
  f.write("RIFF", 4); put32(f, 36 + uint32_t(s.size() * 2)); f.write("WAVEfmt ", 8); put32(f, 16); put16(f, 1); put16(f, uint16_t(ch));
  put32(f, rate); put32(f, rate * ch * 2); put16(f, uint16_t(ch * 2)); put16(f, 16); f.write("data", 4); put32(f, uint32_t(s.size() * 2));
  for (auto v : s) put16(f, uint16_t(v));
  return path;
}

int main() {
  constexpr uint64_t kClock = 312000000;   // virtual timebase
  // built-in tone: 1 s, stereo, 1 kHz, about -12 dBFS
  auto tone = SourceSound::load("tone");
  EXPECT(tone->pcm.size() == 48000u * 2);
  int peak = 0; for (auto v : tone->pcm) peak = std::max(peak, std::abs(int(v)));
  EXPECT(peak > 8000 && peak < 8300);
  EXPECT(tone->pcm[0] == 0 && tone->pcm[2 * 12] > 8000);   // a quarter period (12 samples at 48 kHz) is the crest

  // WAV: 24 kHz mono is resampled to 48 kHz stereo (duration kept, both channels equal)
  std::vector<int16_t> mono(24000, 1000);
  auto clip = SourceSound::load(writeWav("source_sound_test_mono.wav", 24000, 1, mono));
  EXPECT(clip->pcm.size() / 2 > 47990 && clip->pcm.size() / 2 <= 48000);
  EXPECT(clip->pcm[100] == clip->pcm[101] && std::abs(clip->pcm[100] - 1000) <= 1);
  bool threw = false;
  try { SourceSound::load("does-not-exist.wav"); } catch (const std::exception&) { threw = true; }
  EXPECT(threw);
  { std::ofstream f("source_sound_test_bad.wav", std::ios::binary); f << "RIFFxxxxWAVEnothing"; }
  threw = false;
  try { SourceSound::load("source_sound_test_bad.wav"); } catch (const std::exception&) { threw = true; }
  EXPECT(threw);

  // gating on the virtual clock: nothing while the selected source has no sound, one second of PCM per 312 M cycles while it has
  SourceSound s; s.hostOutput = true;
  s.set("atv", tone);
  s.advance(0, "av1"); s.advance(kClock, "av1");
  EXPECT(s.samplesOut() == 0 && s.playing().empty());
  s.advance(kClock, "atv");                 // becomes audible: the timeline starts here
  EXPECT(s.playing() == "atv" && s.starts() == 1);
  s.advance(kClock + kClock / 4, "atv");    // 0.25 s later
  EXPECT(s.samplesOut() == 12000);
  std::vector<int16_t> out(48000 * 2);
  EXPECT(s.read(out.data(), 48000) == 12000);
  EXPECT(out[0] == tone->pcm[0] && out[2 * 12] == tone->pcm[2 * 12]);
  s.advance(2 * kClock, "");                // firmware mutes / switches away: silent, nothing produced
  EXPECT(s.playing().empty() && s.samplesOut() == 12000);
  s.advance(3 * kClock, "atv"); s.advance(3 * kClock + kClock / 2, "atv");   // resumes where its loop stopped
  EXPECT(s.starts() == 2 && s.samplesOut() == 36000);
  EXPECT(s.read(out.data(), 48000) == 24000 && out[0] == tone->pcm[12000 * 2]);
  s.set("atv", nullptr);
  s.advance(4 * kClock, "atv");
  EXPECT(s.playing().empty() && !s.has("atv"));
  std::remove("source_sound_test_mono.wav"); std::remove("source_sound_test_bad.wav");
  if (!failures) std::puts("source_sound_tests: all passed");
  return failures ? 1 : 0;
}
