#include "audio/mpeg_audio.hpp"
#include <algorithm>
#include <chrono>
#include <cstring>

#define MINIMP3_IMPLEMENTATION
#define MINIMP3_NO_SIMD   // identical results on x86-64, MinGW and WebAssembly
#include "../../third_party/minimp3/minimp3.h"

namespace manta {
namespace {
constexpr uint64_t kClock = 312000000;                    // virtual timebase (the MVD video model uses the same)
constexpr size_t kMaxQueued = 384;                        // ~70 KB of transport packets: about 3 s of 192 kbit/s MP2
constexpr size_t kRingFrames = MpegAudio::kOutRate / 2;   // host latency cap: 0.5 s
constexpr size_t kSyncBytes = 2 * 1728 + 8;               // two maximum-size Layer II frames: the decoder accepts a frame only when the next sync word is in the buffer
constexpr uint8_t kResync = 0x00;                         // stored in place of the 0x47 sync byte: this packet starts a new run of the stream
}
struct MpegAudio::Decoder { mp3dec_t d; };

MpegAudio::MpegAudio() : dec_(new Decoder) { mp3dec_init(&dec_->d); }
MpegAudio::~MpegAudio() { delete dec_; }

void MpegAudio::reset() {
  mp3dec_init(&dec_->d);
  queue_.clear(); es_.clear(); esPos_ = 0; lastFrameBytes_ = 0;
  inPes_ = false; pesHeaderLeft_ = 0; pesHeader_.clear();
  started_ = false; pendingResync_ = false; produced_ = 0; phase_ = 0.0; havePrev_ = false;
  std::lock_guard<std::mutex> l(mu_); ring_.clear();
}

void MpegAudio::feedPacket(std::span<const uint8_t> ts) {
  if (ts.size() != 188 || ts[0] != 0x47) return;
  // The aerial input runs faster than the stream's own bit rate (a short clip looping): when the queue is full, refuse input and resume
  // at the next packet that starts a PES packet once half of the queue has been played (the policy of the MVD video model).
  if (queue_.size() >= kMaxQueued) { ++dropped_; pendingResync_ = true; return; }
  if (pendingResync_ && (!(ts[1] & 0x40) || queue_.size() > kMaxQueued / 2)) { ++dropped_; return; }
  std::array<uint8_t, 188> p; std::copy(ts.begin(), ts.end(), p.begin());
  if (pendingResync_) { p[0] = kResync; pendingResync_ = false; }
  queue_.push_back(p);
}

void MpegAudio::takePacket(std::span<const uint8_t> ts) {
  if (ts[0] == kResync) { es_.clear(); esPos_ = 0; lastFrameBytes_ = 0; }      // drop the unfinished frame of the previous run
  const bool start = ts[1] & 0x40;
  const unsigned afc = (ts[3] >> 4) & 3;
  size_t at = 4;
  if (afc == 0 || afc == 2) return;                         // no payload
  if (afc == 3) { at += 1 + ts[4]; if (at >= 188) return; }
  const uint8_t* p = ts.data() + at;
  size_t n = 188 - at;
  if (start) { inPes_ = false; pesHeader_.clear(); pesHeaderLeft_ = 9; }
  if (pesHeaderLeft_) {
    while (n && pesHeaderLeft_) {
      pesHeader_.push_back(*p++); --n; --pesHeaderLeft_;
      if (pesHeader_.size() == 9) {
        // 00 00 01, stream_id 110x xxxx (ISO/IEC 13818-1 MPEG audio stream), length(2), flags(2), header_data_length
        if (pesHeader_[0] || pesHeader_[1] || pesHeader_[2] != 1 || (pesHeader_[3] & 0xe0) != 0xc0) { pesHeaderLeft_ = 0; ++errors_; return; }
        pesHeaderLeft_ = pesHeader_[8];
        if (!pesHeaderLeft_) inPes_ = true;
      } else if (pesHeader_.size() > 9 && !pesHeaderLeft_) inPes_ = true;
    }
  }
  if (inPes_ && n) es_.insert(es_.end(), p, p + n);
}

// Decodes one MPEG audio frame from the elementary stream (pulling queued packets as needed). False when there is not enough input.
bool MpegAudio::decodeOne() {
  for (int guard = 0; guard < 64; ++guard) {
    // minimp3 discards a buffer in which it cannot see the frame after the next one, so decode only with two frames buffered
    const size_t want = lastFrameBytes_ ? 2 * lastFrameBytes_ + 8 : kSyncBytes;
    while (es_.size() - esPos_ < want && !queue_.empty()) { const auto p = queue_.front(); queue_.pop_front(); takePacket(p); }
    const size_t avail = es_.size() - esPos_;
    if (avail < want) return false;                         // wait for more input
    if (esPos_ > (1u << 16)) { es_.erase(es_.begin(), es_.begin() + std::ptrdiff_t(esPos_)); esPos_ = 0; }
    mp3dec_frame_info_t info{};
    int16_t pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
    const int samples = mp3dec_decode_frame(&dec_->d, es_.data() + esPos_, int(avail), pcm, &info);
    if (!info.frame_bytes) return false;
    esPos_ += size_t(info.frame_bytes);
    if (samples <= 0) { ++errors_; lastFrameBytes_ = 0; continue; }   // skipped data or an undecodable frame
    lastFrameBytes_ = size_t(info.frame_bytes);
    if (unsigned(info.hz) != rate_) { phase_ = 0.0; havePrev_ = false; }
    rate_ = unsigned(info.hz); channels_ = unsigned(info.channels); layer_ = unsigned(info.layer); bitrate_ = unsigned(info.bitrate_kbps);
    ++frames_;
    emit(pcm, size_t(samples), channels_, rate_);
    return true;
  }
  return false;
}

// Resamples (linear) to kOutRate stereo and hands the block to the WAV tap and the host ring.
void MpegAudio::emit(const int16_t* pcm, size_t samples, unsigned ch, unsigned rate) {
  outBlock_.clear();
  if (rate && samples) {
    const double step = double(rate) / kOutRate;
    auto at = [&](size_t i, int c) -> float {               // x[0] = previous block's last sample, x[1..n] = this block
      if (i == 0) return c ? prevR_ : prevL_;
      const int16_t* s = pcm + (i - 1) * ch;
      return float(ch > 1 ? s[c] : s[0]);
    };
    if (!havePrev_) { prevL_ = pcm[0]; prevR_ = ch > 1 ? pcm[1] : pcm[0]; havePrev_ = true; }
    while (phase_ + 1.0 <= double(samples)) {
      const size_t i = size_t(phase_); const float f = float(phase_ - double(i));
      for (int c = 0; c < 2; ++c) {
        const float v = at(i, c) * (1.f - f) + at(i + 1, c) * f;
        outBlock_.push_back(int16_t(std::clamp(v, -32768.f, 32767.f)));
      }
      phase_ += step;
    }
    phase_ -= double(samples);
    prevL_ = at(samples, 0); prevR_ = at(samples, 1);
  } else {
    outBlock_.assign(samples * 2, 0);                       // silence (input ran dry)
  }
  const size_t frames = outBlock_.size() / 2;
  if (!frames) return;
  samplesOut_ += frames; produced_ += frames;
  if (outputGain) gainStage_.apply(outBlock_.data(), frames, outputGain(), kOutRate);
  if (tap) tap(outBlock_.data(), frames);
  if (!hostOutput) return;
  std::unique_lock<std::mutex> l(mu_);
  if (paceToHost) drained_.wait_for(l, std::chrono::milliseconds(250), [&] { return ring_.size() / 2 < kRingFrames * 3 / 5; });
  ring_.insert(ring_.end(), outBlock_.begin(), outBlock_.end());
  if (ring_.size() > kRingFrames * 2) { ring_.erase(ring_.begin(), ring_.begin() + std::ptrdiff_t(ring_.size() - kRingFrames * 2)); ++overruns_; }
}

void MpegAudio::advance(uint64_t cycles) {
  if (!started_) { if (queue_.empty()) return; started_ = true; startCycles_ = cycles; produced_ = 0; }
  const uint64_t elapsed = cycles - startCycles_;
  const uint64_t due = elapsed / kClock * kOutRate + (elapsed % kClock) * kOutRate / kClock;
  while (produced_ < due) {
    if (decodeOne()) continue;
    // Input ran dry while PCM is due. Short: fill up to now with silence (keeps the WAV timeline on the virtual clock) and wait for input.
    // Over a second: the firmware stopped routing audio (source switch, channel change); start a new timeline with the next input.
    if (due - produced_ > kOutRate) { ++gaps_; started_ = false; }
    else if (due - produced_ > kOutRate / 10) { ++gaps_; while (produced_ < due) emit(nullptr, size_t(due - produced_), 2, 0); }
    break;
  }
}

size_t MpegAudio::read(int16_t* stereo, size_t frames) {
  std::lock_guard<std::mutex> l(mu_);
  const size_t n = std::min(frames, ring_.size() / 2);
  std::copy(ring_.begin(), ring_.begin() + std::ptrdiff_t(n * 2), stereo);
  ring_.erase(ring_.begin(), ring_.begin() + std::ptrdiff_t(n * 2));
  if (n) drained_.notify_one();
  return n;
}

size_t MpegAudio::buffered() const { std::lock_guard<std::mutex> l(mu_); return ring_.size() / 2; }

std::string MpegAudio::describe() const {
  if (!rate_) return "no audio frames decoded";
  const bool lsf = rate_ < 32000;
  return std::string(lsf ? "MPEG-2" : "MPEG-1") + " Layer " + (layer_ == 1 ? "I" : layer_ == 2 ? "II" : "III") + ", " + std::to_string(rate_) + " Hz, " +
         (channels_ > 1 ? "stereo" : "mono") + ", " + std::to_string(bitrate_) + " kbit/s";
}
}  // namespace manta
