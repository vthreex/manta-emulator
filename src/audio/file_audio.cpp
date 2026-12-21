#include "audio/file_audio.hpp"
#include <algorithm>

#define MINIMP3_NO_SIMD   // same build of the decoder as mpeg_audio.cpp, which holds the implementation
#include "../../third_party/minimp3/minimp3.h"
#include "../../third_party/faad2/neaacdec.h"

namespace manta {
namespace {
constexpr uint64_t kClock = 312000000;
constexpr size_t kMaxFrameBytes = 2881;   // largest MPEG audio frame including padding (MPEG-2.5 Layer II, 160 kbit/s at 8 kHz)
}
struct FileAudio::Decoder {
  mp3dec_t d;
  NeAACDecHandle aac = nullptr;            // opened at the first AAC frame
  Decoder() { mp3dec_init(&d); }
  ~Decoder() { if (aac) NeAACDecClose(aac); }
  Decoder(const Decoder&) = delete;
  Decoder& operator=(const Decoder&) = delete;
};
void FileAudio::Free::operator()(Decoder* d) const { delete d; }

void FileAudio::reset() {
  if (state_ != State::Idle) ++stats.stops;
  state_ = State::Idle; waiting_ = false;
  es_.clear(); esPos_ = 0; pcm_.clear();
}

void FileAudio::start(State s, uint64_t cycles) {
  state_ = s;
  dec_.reset(new Decoder);
  es_.clear(); esPos_ = 0; lastFrame_ = 0; pcm_.clear();
  frames_ = playedMs_ = playedRest_ = 0; clock_ = cycles; credit_ = 0; unread_ = 0;
  codec_ = Codec::Unknown; channels_ = 0;
  rate_ = layer_ = bitrate_ = bitrateIndex_ = rateIndex_ = mode_ = version_ = 0;
  short_ = closed_ = ended_ = dry_ = decoded_ = false;
  out.reset();
  writeLine_ = kRingStart;
  publishStatus();
  request();
}

void FileAudio::command(uint8_t value, uint64_t cycles) {
  switch (value & 0x1f) {
    case 0: reset(); return;
    case 4:
      if (state_ == State::Play) return;
      if (state_ == State::Pause) { state_ = State::Play; clock_ = cycles; ++stats.resumes; return; }
      ++stats.starts; start(State::Play, cycles); return;
    case 5: if (state_ != State::Browse) { ++stats.browses; start(State::Browse, cycles); } return;
    case 6: if (state_ == State::Play) { advance(cycles); state_ = State::Pause; ++stats.pauses; } return;
    case 1: reset(); return;               // DVB sound: the DTV audio model
    default:                               // TSP file play, resync, ...: not this model's job
      reset(); ++stats.unmodelledCommands; stats.lastUnmodelled = value & 0x1f; return;
  }
}

// The DSP asks for one block at a time and waits for the tag to change before the next request.
void FileAudio::request() {
  waiting_ = true; ++stats.requests;
  publish(kWriteAt, uint16_t(writeLine_)); publish(kBlock, uint16_t(kBlockLines)); publish(kInfo, 3);
  interrupt();
}

void FileAudio::tag(uint8_t value, uint64_t cycles) {
  const bool changed = value != tag_;
  tag_ = value;
  if (!changed) return;
  if (state_ == State::Idle || !waiting_) { ++stats.strayTags; return; }
  waiting_ = false; ++stats.blocks;
  if (short_) closed_ = true;              // the firmware's empty answer after the end of the file: only old data in the ring
  else {
    size_t size = size_t(kBlockLines) * 8;
    if (unread_) { size -= std::min<size_t>(size, size_t(unread_) * 8); short_ = true; ++stats.shortBlocks; }
    auto bytes = readDram(kDramBase + writeLine_ * 8, size);
    if (bytes.size() != size) ++stats.unreadableBlocks;
    stats.bytes += bytes.size();
    es_.insert(es_.end(), bytes.begin(), bytes.end());
  }
  unread_ = 0;
  writeLine_ += kBlockLines;
  if (writeLine_ >= kRingStart + kRingLines) writeLine_ = kRingStart;
  if (state_ != State::Pause) advance(cycles);
}

// Length of the ADTS frame at p, 0 if there is none. The movie player writes this header in front of every AAC frame (image 0x11370); .aac files have it.
static size_t adtsFrame(const uint8_t* p, size_t n) {
  if (n < 7 || p[0] != 0xff || (p[1] & 0xf6) != 0xf0 || (p[2] >> 2 & 15) > 12) return 0;
  const size_t len = size_t(p[3] & 3) << 11 | size_t(p[4]) << 3 | p[5] >> 5;
  return len > 7 ? len : 0;
}

bool FileAudio::decodeAac() {
  while (esPos_ + 7 <= es_.size()) {
    const uint8_t* p = es_.data() + esPos_;
    const size_t len = adtsFrame(p, es_.size() - esPos_);
    if (!len) { ++esPos_; continue; }
    if (esPos_ + len > es_.size()) { if (short_) esPos_ = es_.size(); return false; }
    esPos_ += len;
    unsigned long rate = 0; unsigned char channels = 0;
    if (!dec_->aac) {
      dec_->aac = NeAACDecOpen();
      if (!dec_->aac) { ++stats.errors; return false; }
      auto* c = NeAACDecGetCurrentConfiguration(dec_->aac);
      c->outputFormat = FAAD_FMT_16BIT; c->downMatrix = 1; NeAACDecSetConfiguration(dec_->aac, c);
      if (NeAACDecInit(dec_->aac, const_cast<uint8_t*>(p), len, &rate, &channels) < 0) { NeAACDecClose(dec_->aac); dec_->aac = nullptr; ++stats.errors; continue; }
    }
    NeAACDecFrameInfo info{};
    const auto* pcm = static_cast<const int16_t*>(NeAACDecDecode(dec_->aac, &info, const_cast<uint8_t*>(p), len));
    if (info.error) { ++stats.errors; NeAACDecClose(dec_->aac); dec_->aac = nullptr; continue; }
    if (info.samplerate) {
      if (rate_ != info.samplerate) credit_ = 0;
      rate_ = unsigned(info.samplerate);
    }
    if (info.channels) channels_ = info.channels;
    const size_t n = info.channels ? info.samples / info.channels : 0;
    if (state_ == State::Play) {
      if (!n) pcm_.insert(pcm_.end(), 2048, 0);   // FAAD2 gives nothing for the first frame; its 1024 samples of time still pass
      for (size_t i = 0; i < n; ++i) { pcm_.push_back(pcm[i * info.channels]); pcm_.push_back(pcm[i * info.channels + (info.channels > 1)]); }
    }
    bitrate_ = unsigned(len * 8 * rate_ / (n ? n : 1024) / 1000);
    ++frames_; ++stats.frames; decoded_ = true;
    return true;
  }
  if (short_) esPos_ = es_.size();
  return false;
}

bool FileAudio::decodeOne() {
  if (codec_ == Codec::Unknown) {
    if (es_.size() - esPos_ < 7) return false;
    codec_ = adtsFrame(es_.data() + esPos_, es_.size() - esPos_) ? Codec::Aac : Codec::Mpeg;
  }
  if (codec_ == Codec::Aac) return decodeAac();
  while (esPos_ < es_.size()) {
    // minimp3 accepts a frame only when it can see the next sync word, except at the end of the file
    const size_t avail = es_.size() - esPos_, want = lastFrame_ ? 2 * lastFrame_ + 8 : 2 * kMaxFrameBytes;
    if (avail < want && !short_) return false;
    mp3dec_frame_info_t info{};
    int16_t pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
    const int samples = mp3dec_decode_frame(&dec_->d, es_.data() + esPos_, int(avail), pcm, &info);
    if (!info.frame_bytes) { if (short_) esPos_ = es_.size(); return false; }
    const size_t frameEnd = esPos_ + size_t(info.frame_bytes);
    if (samples <= 0) { ++stats.errors; lastFrame_ = 0; esPos_ = frameEnd; continue; }
    const uint8_t* h = es_.data() + esPos_ + info.frame_offset;
    lastFrame_ = size_t(info.frame_bytes - info.frame_offset);
    esPos_ = frameEnd;
    if (unsigned(info.hz) != rate_) credit_ = 0;
    rate_ = unsigned(info.hz); layer_ = unsigned(info.layer); bitrate_ = unsigned(info.bitrate_kbps);
    bitrateIndex_ = h[2] >> 4; mode_ = h[3] >> 6;
    version_ = (h[1] & 8) ? 0 : 1;         // 0 = MPEG-1, 1 = MPEG-2 and 2.5 (the bitrate table index at 804FD52C)
    static constexpr unsigned kRates[] = {44100, 48000, 32000, 22050, 24000, 16000, 11025, 12000, 8000};   // 804FBFE4
    rateIndex_ = unsigned(std::find(std::begin(kRates), std::end(kRates), rate_) - std::begin(kRates));
    if (state_ == State::Play)
      for (int i = 0; i < samples; ++i) { pcm_.push_back(pcm[i * info.channels]); pcm_.push_back(pcm[i * info.channels + info.channels - 1]); }
    ++frames_; ++stats.frames; decoded_ = true;
    return true;
  }
  return false;
}

void FileAudio::publishStatus() {
  publish(kSeconds, uint16_t(playedMs_ / 1000)); publish(kFraction, uint16_t(playedMs_ % 1000 / 4));   // the driver computes s * 1000 + f * 4 (804FC114)
  publish(kFrames, uint16_t(frames_));
  publish(kHeader, uint16_t(rateIndex_ << 8 | bitrateIndex_ << 4 | layer_ << 2 | mode_));
  publish(kStatus, decoded_ && !dry_ ? 0x41 : 0x40);
  publish(kEsLevel, uint16_t((es_.size() - esPos_) / 8));
  publish(kPcmLevel, uint16_t(pcm_.size() / 2 * 6 / 8));
}

void FileAudio::advance(uint64_t cycles) {
  if (state_ != State::Play && state_ != State::Browse) return;
  if (cycles < clock_) clock_ = cycles;    // the timebase never runs backwards; do not turn a caller's mistake into hours of sound
  bool changed = false;
  // Browsing only needs the first header; playing keeps the PCM buffer full.
  auto fill = [&] {
    while (state_ == State::Browse ? frames_ == 0 : pcm_.size() / 2 + 1152 <= kPcmFrames) { if (!decodeOne()) break; changed = true; }
  };
  fill();
  if (state_ == State::Play && rate_) {
    credit_ += (cycles - clock_) * rate_;
    size_t due = size_t(credit_ / kClock);
    while (due && !pcm_.empty()) {
      const size_t n = std::min({due, pcm_.size() / 2, size_t(1152)});
      block_.assign(pcm_.begin(), pcm_.begin() + std::ptrdiff_t(n * 2));
      pcm_.erase(pcm_.begin(), pcm_.begin() + std::ptrdiff_t(n * 2));
      out.play(block_.data(), n, 2, rate_);
      playedRest_ += n * 1000; playedMs_ += playedRest_ / rate_; playedRest_ %= rate_;
      due -= n; credit_ -= uint64_t(n) * kClock; changed = true;
      fill();
    }
    if (due) credit_ %= kClock;            // nothing left to play: the clock does not run ahead of the input
    const bool dry = pcm_.empty();
    if (dry != dry_) { changed = true; if (dry) { if (short_) ended_ = true; else ++stats.underruns; } }
    dry_ = dry;
  }
  clock_ = cycles;
  if (esPos_ > (1u << 16)) { es_.erase(es_.begin(), es_.begin() + std::ptrdiff_t(esPos_)); esPos_ = 0; }
  if (changed) publishStatus();
  // One request follows the short block: its empty answer is how the firmware learns that the file is over.
  if (!waiting_ && !closed_ && (es_.size() - esPos_) / 8 + kBlockLines + 0x80 <= kRingLines) request();
}

std::optional<uint32_t> FileAudio::memory(uint16_t address) const {
  if (state_ == State::Idle && !stats.starts && !stats.browses) return {};
  switch (address) {
    case 0x4ff6: return uint32_t(frames_ & 0xffffff);   // DM FF6: decoded frames
    case 0x4fd8: return version_;
    case 0x4fda: return layer_;
    case 0x4fdc: return bitrateIndex_;
    case 0x4fdd: case 0x0ff7: return rateIndex_;
    case 0x4fe0: case 0x0ff8: return mode_;
    default: return {};
  }
}

std::string FileAudio::describe() const {
  if (!rate_) return "no audio frames decoded";
  if (codec_ == Codec::Aac) return "AAC, " + std::to_string(rate_) + " Hz, " + (channels_ > 1 ? "stereo" : "mono") + ", about " + std::to_string(bitrate_) + " kbit/s";
  return std::string(rate_ < 16000 ? "MPEG-2.5" : version_ ? "MPEG-2" : "MPEG-1") + " Layer " + (layer_ == 1 ? "I" : layer_ == 2 ? "II" : "III") + ", " +
         std::to_string(rate_) + " Hz, " + (mode_ == 3 ? "mono" : "stereo") + ", " + std::to_string(bitrate_) + " kbit/s";
}
}  // namespace manta
