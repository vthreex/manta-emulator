// Unit tests for the EXPLORATORY decoder DSP file playback model (src/audio/file_audio.*). No firmware needed. Included by core_tests.cpp.
#include "audio/file_audio.hpp"
#include "audio/idma.hpp"
#include <map>
#include <vector>

#undef EXPECT
#define EXPECT(c) require((c), "file audio: " #c)

static void fileAudioTests() {
  using manta::FileAudio;
  constexpr uint64_t kClock = 312000000;
  // The guest side: a file of silent 128 kbit/s 44.1 kHz mono Layer III frames, copied block by block like the firmware's 8041CDDC.
  const size_t kFrames = 150;
  std::vector<uint8_t> file;
  for (size_t i = 0; i < kFrames; ++i) {
    const size_t at = file.size();
    file.resize(at + 417);
    file[at] = 0xff; file[at + 1] = 0xfb; file[at + 2] = 0x90; file[at + 3] = 0xc4;
  }
  std::map<unsigned, unsigned> reg;
  std::map<uint32_t, std::vector<uint8_t>> dram;
  unsigned interrupts = 0, wraps = 0; size_t pos = 0; uint8_t tag = 1; uint32_t lastAt = 0;
  FileAudio f; f.out.hostOutput = false;
  size_t tapped = 0; f.out.tap = [&](const int16_t*, size_t n) { tapped += n; };
  f.publish = [&](unsigned offset, uint16_t v) { reg[offset] = v; };
  f.interrupt = [&] { ++interrupts; };
  f.readDram = [&](uint32_t a, size_t n) { auto b = dram.at(a); b.resize(n); return b; };
  auto answer = [&](uint64_t now) {           // one request; false after the empty answer at the end of the file
    const uint32_t at = FileAudio::kDramBase + reg[FileAudio::kWriteAt] * 8; const size_t want = reg[FileAudio::kBlock] * 8;
    if (at < lastAt) ++wraps;
    lastAt = at;
    const size_t n = std::min(want, file.size() - pos);
    std::vector<uint8_t> b(want, 0x55); std::copy(file.begin() + std::ptrdiff_t(pos), file.begin() + std::ptrdiff_t(pos + n), b.begin());
    dram[at] = b; pos += n;
    if (n && n < want) f.unreadLines(uint16_t((want - n) >> 3));
    f.tag(++tag, now);
    return n != 0;
  };

  EXPECT(!f.memory(0x4ff6));                  // nothing is invented before the firmware has started the decoder
  f.command(1, 0); EXPECT(f.state() == FileAudio::State::Idle && !interrupts && f.stats.unmodelledCommands == 0);
  f.command(2, 0); EXPECT(f.stats.unmodelledCommands == 1);

  // browse: the first blocks give the header, no sound
  f.command(5, 0);
  EXPECT(interrupts == 1 && reg[FileAudio::kInfo] == 3 && reg[FileAudio::kBlock] == 0x200 && reg[FileAudio::kWriteAt] == 0xdc00);
  EXPECT(f.memory(0x4ff6) == 0u && !f.memory(0x4123));
  answer(0); EXPECT(interrupts == 2 && reg[FileAudio::kWriteAt] == 0xde00);   // one block at a time, next position
  answer(0); f.advance(1000);
  EXPECT(f.memory(0x4ff6) == 1u && f.memory(0x4fd8) == 0u);
  EXPECT(reg[FileAudio::kHeader] == (0u << 8 | 9u << 4 | 3u << 2 | 3u) && (reg[FileAudio::kStatus] & 0x41) == 0x41);
  f.command(0, 1000); EXPECT(f.state() == FileAudio::State::Idle && tapped == 0);

  // play: PCM leaves on the virtual clock, the ring wraps, the timer follows the sound
  pos = 0; f.command(4, kClock);
  unsigned seen = interrupts - 1;
  auto serve = [&](uint64_t now) { while (seen != interrupts) { seen = interrupts; answer(now); } };
  auto run = [&](uint64_t from, uint64_t to) { for (uint64_t t = from; t <= to; t += kClock / 100) { serve(t); f.advance(t); } };
  run(kClock, 2 * kClock);
  EXPECT(f.playedMs() >= 995 && f.playedMs() <= 1000 && tapped > 47700 && tapped <= 48000);
  EXPECT(reg[FileAudio::kSeconds] * 1000 + reg[FileAudio::kFraction] * 4 + 4 > f.playedMs() && f.stats.underruns == 0);
  EXPECT(f.pcmBuffered() <= FileAudio::kPcmFrames && reg[FileAudio::kPcmLevel] > 0);

  // pause: silent and frozen; play resumes the same song
  f.command(6, 2 * kClock); const auto paused = tapped; f.advance(5 * kClock);
  EXPECT(f.state() == FileAudio::State::Pause && tapped == paused);
  f.command(4, 5 * kClock); EXPECT(f.stats.starts == 1 && f.stats.resumes == 1);

  // end of the file: the last frames play, one more request gets the empty answer, then the decoder runs dry (that is what the firmware waits for)
  run(5 * kClock, 10 * kClock);
  EXPECT(wraps >= 1 && f.stats.shortBlocks == 1 && f.atEnd() && f.stats.underruns == 0);
  // The length is only known in 8-byte lines, so minimp3 may refuse the very last frame (26 ms) when old bytes follow it.
  EXPECT(reg[FileAudio::kPcmLevel] == 0 && f.frames() >= kFrames - 1 && f.frames() <= kFrames && f.playedMs() == f.frames() * 1152 * 1000 / 44100);
  const unsigned requests = interrupts; f.advance(12 * kClock); EXPECT(interrupts == requests);

  // a new start after a stop is a new song
  f.command(0, 12 * kClock); pos = 0; f.command(4, 12 * kClock);
  EXPECT(f.frames() == 0 && reg[FileAudio::kSeconds] == 0 && f.stats.starts == 2);

  // IDMA read port: a modelled word is returned but never becomes an uploaded word
  manta::AudioIdma port; port.address(true, 0x4ff6);
  EXPECT(port.command(8, 8, 0x123456u) && port.read(0x18) == 0x34 && port.read(0x19) == 0x12 && port.read(0x1c) == 0x56 && port.initializedWords() == 0);
  EXPECT(port.command(8, 8) && !port.read(0x18));
}
