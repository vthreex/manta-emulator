#include "audio/source_sound.hpp"
#include <algorithm>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <stdexcept>

#include "../../third_party/minimp3/minimp3.h"   // declarations only: the implementation is compiled once in mpeg_audio.cpp

namespace manta {
namespace {
constexpr uint64_t kClock = 312000000;                       // virtual timebase (MpegAudio and the MVD model use the same)
constexpr size_t kRingFrames = SourceSound::kOutRate / 2;    // host latency cap: 0.5 s
constexpr size_t kMaxFileBytes = 256u << 20;                 // input file cap
constexpr size_t kMaxClipFrames = size_t(SourceSound::kOutRate) * 600;   // 10 minutes of 48 kHz stereo after resampling (~115 MB)

std::vector<uint8_t> readFile(const std::string& path) {
  std::ifstream f(path, std::ios::binary | std::ios::ate);
  if (!f) throw std::runtime_error("cannot open sound file " + path);
  const auto size = f.tellg();
  if (size <= 0 || uint64_t(size) > kMaxFileBytes) throw std::runtime_error("sound file must hold 1 byte to 256 MiB: " + path);
  std::vector<uint8_t> b(static_cast<size_t>(size));
  f.seekg(0);
  if (!f.read(reinterpret_cast<char*>(b.data()), std::streamsize(b.size()))) throw std::runtime_error("cannot read sound file " + path);
  return b;
}
uint32_t le32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
uint16_t le16(const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); }

// Linear resample of interleaved float frames (any channel count; the first two are used, mono is duplicated) to kOutRate stereo int16.
std::vector<int16_t> toOut(const std::vector<float>& in, unsigned ch, unsigned rate) {
  if (!ch || !rate) throw std::runtime_error("sound file has no channels or no sample rate");
  const size_t n = in.size() / ch;
  if (!n) throw std::runtime_error("sound file holds no samples");
  const double step = double(rate) / SourceSound::kOutRate;
  const size_t outN = std::min(kMaxClipFrames, size_t(double(n) / step));
  std::vector<int16_t> out; out.reserve(outN * 2);
  auto at = [&](size_t i, unsigned c) { return in[std::min(i, n - 1) * ch + (ch > 1 ? c : 0)]; };
  double ph = 0;
  for (size_t k = 0; k < outN; ++k, ph += step) {
    const size_t i = size_t(ph); const float f = float(ph - double(i));
    for (unsigned c = 0; c < 2; ++c) out.push_back(int16_t(std::clamp(std::lround((at(i, c) * (1.f - f) + at(i + 1, c) * f) * 32767.f), -32768l, 32767l)));
  }
  if (out.empty()) throw std::runtime_error("sound file is shorter than one output sample");
  return out;
}

std::vector<int16_t> loadWav(const std::vector<uint8_t>& b) {
  if (b.size() < 12 || std::memcmp(b.data(), "RIFF", 4) || std::memcmp(b.data() + 8, "WAVE", 4)) throw std::runtime_error("not a RIFF/WAVE file");
  unsigned fmt = 0, ch = 0, rate = 0, bits = 0; const uint8_t* data = nullptr; size_t dataBytes = 0;
  for (size_t at = 12; at + 8 <= b.size();) {
    const uint32_t len = le32(b.data() + at + 4); const uint8_t* body = b.data() + at + 8;
    const size_t avail = std::min<size_t>(len, b.size() - at - 8);
    if (!std::memcmp(b.data() + at, "fmt ", 4) && avail >= 16) {
      fmt = le16(body); ch = le16(body + 2); rate = le32(body + 4); bits = le16(body + 14);
      if (fmt == 0xfffe && avail >= 26) fmt = le16(body + 24);   // WAVE_FORMAT_EXTENSIBLE: sub-format GUID starts with the format tag
    } else if (!std::memcmp(b.data() + at, "data", 4)) { data = body; dataBytes = avail; }
    at += 8 + size_t(len) + (len & 1);
  }
  if (!data || !ch) throw std::runtime_error("WAV file has no fmt or data chunk");
  if (!((fmt == 1 && (bits == 8 || bits == 16 || bits == 24 || bits == 32)) || (fmt == 3 && bits == 32)))
    throw std::runtime_error("WAV format must be PCM 8/16/24/32-bit or 32-bit float");
  const size_t bps = bits / 8, frames = dataBytes / (bps * ch);
  std::vector<float> s; s.reserve(frames * ch);
  for (size_t i = 0; i < frames * ch; ++i) {
    const uint8_t* p = data + i * bps;
    float v;
    if (fmt == 3) { uint32_t u = le32(p); std::memcpy(&v, &u, 4); }
    else if (bits == 8) v = (float(p[0]) - 128.f) / 128.f;
    else if (bits == 16) v = float(int16_t(le16(p))) / 32768.f;
    else if (bits == 24) v = float(int32_t(uint32_t(p[0]) << 8 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 24) >> 8) / 8388608.f;
    else v = float(int32_t(le32(p))) / 2147483648.f;
    s.push_back(std::isfinite(v) ? std::clamp(v, -1.f, 1.f) : 0.f);
  }
  return toOut(s, ch, rate);
}

std::vector<int16_t> loadMp3(const std::vector<uint8_t>& b) {
  mp3dec_t d; mp3dec_init(&d);
  std::vector<float> s; unsigned ch = 0, rate = 0;
  int16_t pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
  for (size_t at = 0; at < b.size();) {
    mp3dec_frame_info_t info{};
    const int n = mp3dec_decode_frame(&d, b.data() + at, int(std::min<size_t>(b.size() - at, 1 << 20)), pcm, &info);
    if (!info.frame_bytes) break;
    at += size_t(info.frame_bytes);
    if (n <= 0) continue;
    if (!ch) { ch = unsigned(info.channels); rate = unsigned(info.hz); }
    if (unsigned(info.channels) != ch || unsigned(info.hz) != rate) continue;   // keep the first format (a stream change is rare)
    for (int i = 0; i < n * int(ch); ++i) s.push_back(float(pcm[i]) / 32768.f);
    if (s.size() / ch > size_t(double(kMaxClipFrames) * rate / SourceSound::kOutRate) + 1) break;
  }
  if (!ch) throw std::runtime_error("no MPEG audio frames in the MP3 file");
  return toOut(s, ch, rate);
}

bool endsWith(const std::string& s, const char* e) {
  const size_t n = std::strlen(e);
  if (s.size() < n) return false;
  for (size_t i = 0; i < n; ++i) if (std::tolower(static_cast<unsigned char>(s[s.size() - n + i])) != e[i]) return false;
  return true;
}
}  // namespace

std::shared_ptr<const SourceSound::Clip> SourceSound::load(const std::string& spec) {
  auto c = std::make_shared<Clip>();
  if (spec.empty() || spec == "tone") {   // built-in test tone: 1 kHz sine at -12 dBFS, one second (an exact number of cycles: seamless loop)
    c->name = "tone";
    c->pcm.resize(size_t(kOutRate) * 2);
    for (size_t i = 0; i < kOutRate; ++i) c->pcm[2 * i] = c->pcm[2 * i + 1] = int16_t(std::lround(8231.0 * std::sin(2.0 * 3.14159265358979323846 * 1000.0 * double(i) / kOutRate)));
    return c;
  }
  const auto bytes = readFile(spec);
  c->name = spec;
  const bool wav = bytes.size() >= 4 && !std::memcmp(bytes.data(), "RIFF", 4);
  if (wav) c->pcm = loadWav(bytes);
  else if (endsWith(spec, ".mp3") || endsWith(spec, ".mp2") || (bytes.size() >= 3 && !std::memcmp(bytes.data(), "ID3", 3))) c->pcm = loadMp3(bytes);
  else throw std::runtime_error("sound file must be WAV or MP3: " + spec);
  return c;
}

void SourceSound::set(const std::string& source, std::shared_ptr<const Clip> clip) {
  if (clip) { clips_[source] = std::move(clip); pos_[source] = 0; }
  else { clips_.erase(source); pos_.erase(source); }
}

void SourceSound::advance(uint64_t cycles, const std::string& source) {
  auto it = source.empty() ? clips_.end() : clips_.find(source);
  if (it == clips_.end() || it->second->pcm.empty()) { started_ = false; playing_.clear(); return; }
  if (!started_ || playing_ != source) { started_ = true; startCycles_ = cycles; produced_ = 0; playing_ = source; ++starts_; return; }
  const uint64_t elapsed = cycles - startCycles_;
  const uint64_t due = elapsed / kClock * kOutRate + (elapsed % kClock) * kOutRate / kClock;
  if (due <= produced_) return;
  uint64_t want = due - produced_;
  if (want > kOutRate) { produced_ = due - kOutRate; want = kOutRate; }   // a long stall (host paused): at most one second is caught up
  const auto& pcm = it->second->pcm;
  const size_t total = pcm.size() / 2;
  size_t& p = pos_[source];
  while (want) {
    const size_t n = std::min<uint64_t>(want, total - p % total);
    emit(pcm.data() + (p % total) * 2, n);
    p = (p + n) % total; want -= n; produced_ += n;
  }
}

void SourceSound::emit(const int16_t* stereo, size_t frames) {
  samplesOut_ += frames;
  if (outputGain) {
    gained_.assign(stereo, stereo + frames * 2);
    gainStage_.apply(gained_.data(), frames, outputGain(), kOutRate);
    stereo = gained_.data();
  }
  if (tap) tap(stereo, frames);
  if (!hostOutput) return;
  std::unique_lock<std::mutex> l(mu_);
  if (paceToHost) drained_.wait_for(l, std::chrono::milliseconds(250), [&] { return ring_.size() / 2 < kRingFrames * 3 / 5; });
  ring_.insert(ring_.end(), stereo, stereo + frames * 2);
  if (ring_.size() > kRingFrames * 2) { ring_.erase(ring_.begin(), ring_.begin() + std::ptrdiff_t(ring_.size() - kRingFrames * 2)); ++overruns_; }
}

size_t SourceSound::read(int16_t* stereo, size_t frames) {
  std::lock_guard<std::mutex> l(mu_);
  const size_t n = std::min(frames, ring_.size() / 2);
  std::copy(ring_.begin(), ring_.begin() + std::ptrdiff_t(n * 2), stereo);
  ring_.erase(ring_.begin(), ring_.begin() + std::ptrdiff_t(n * 2));
  if (n) drained_.notify_one();
  return n;
}
size_t SourceSound::buffered() const { std::lock_guard<std::mutex> l(mu_); return ring_.size() / 2; }

std::string SourceSound::describe() const {
  std::string s;
  for (const auto& [src, c] : clips_) {
    if (!s.empty()) s += ", ";
    char len[32]; std::snprintf(len, sizeof len, " (%.1f s)", double(c->pcm.size() / 2) / kOutRate);
    s += src + "=" + c->name + len;
  }
  return s.empty() ? "nothing plugged" : s;
}
}  // namespace manta
