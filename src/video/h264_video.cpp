#include "video/h264_video.hpp"
#include "../../third_party/openh264/codec/api/wels/codec_api.h"
#include <cstring>

namespace manta {
namespace {
constexpr uint64_t kNoTimestamp = ~uint64_t(0);

// RBSP bit reader (emulation prevention bytes removed by the caller). Reads past the end return 0 and set `bad`.
struct Bits {
  const std::vector<uint8_t>& d; size_t at = 0; bool bad = false;
  unsigned u(unsigned n) { unsigned v = 0; while (n--) { if (at >= d.size() * 8) { bad = true; return 0; } v = v << 1 | (d[at >> 3] >> (7 - (at & 7)) & 1u); ++at; } return v; }
  unsigned ue() { unsigned z = 0; while (!bad && !u(1)) if (++z > 31) { bad = true; return 0; } return bad ? 0 : (1u << z) - 1 + u(z); }
  int se() { const unsigned v = ue(); return v & 1 ? int((v + 1) / 2) : -int(v / 2); }
};
std::vector<uint8_t> rbsp(std::span<const uint8_t> nal) {
  std::vector<uint8_t> o; o.reserve(nal.size());
  unsigned zeros = 0;
  for (uint8_t b : nal) {
    if (zeros >= 2 && b == 3) { zeros = 0; continue; }
    zeros = b ? 0 : zeros + 1; o.push_back(b);
  }
  return o;
}
// Calls f(nal) for every NAL unit after a 00 00 01 start code; nal starts at the header byte.
template <class F> void forEachNal(std::span<const uint8_t> p, F f) {
  size_t start = size_t(-1);
  for (size_t i = 0; i + 2 < p.size();) {
    if (p[i] == 0 && p[i + 1] == 0 && p[i + 2] == 1) {
      if (start != size_t(-1)) f(p.subspan(start, i - start));
      start = i + 3; i += 3;
    } else ++i;
  }
  if (start != size_t(-1) && start < p.size()) f(p.subspan(start));
}
}  // namespace

bool parseH264Sps(std::span<const uint8_t> nal, H264StreamInfo& out) {
  if (nal.size() < 5 || (nal[0] & 31) != 7) return false;
  const auto data = rbsp(nal.subspan(1));
  Bits b{data};
  H264StreamInfo s;
  s.profile = b.u(8); b.u(8); s.level = b.u(8); b.ue();
  unsigned chroma = 1;
  for (unsigned p : {100u, 110u, 122u, 244u, 44u, 83u, 86u, 118u, 128u, 138u, 139u, 134u, 135u}) if (p == s.profile) {
    chroma = b.ue(); if (chroma == 3) b.u(1);
    b.ue(); b.ue(); b.u(1);
    if (b.u(1)) for (unsigned i = 0; i < (chroma != 3 ? 8u : 12u); ++i) if (b.u(1)) {
      int last = 8, next = 8;
      for (unsigned j = 0; j < (i < 6 ? 16u : 64u); ++j) { if (next) next = (last + b.se() + 256) % 256; last = next ? next : last; }
    }
    break;
  }
  b.ue();                                   // log2_max_frame_num
  const unsigned poc = b.ue();
  if (poc == 0) b.ue();
  else if (poc == 1) { b.u(1); b.se(); b.se(); for (unsigned n = b.ue(); n && !b.bad; --n) b.se(); }
  b.ue(); b.u(1);
  const unsigned mbW = b.ue() + 1, mapH = b.ue() + 1;
  s.frameMbsOnly = b.u(1);
  if (!s.frameMbsOnly) b.u(1);
  b.u(1);
  if (b.bad || mbW > 512 || mapH > 512) return false;
  s.codedWidth = mbW * 16; s.codedHeight = mapH * 16 * (s.frameMbsOnly ? 1 : 2);
  if (b.u(1)) {
    const unsigned ux = chroma == 1 || chroma == 2 ? 2 : 1, uy = (chroma == 1 ? 2 : 1) * (s.frameMbsOnly ? 1 : 2);
    s.cropLeft = b.ue() * ux; s.cropRight = b.ue() * ux; s.cropTop = b.ue() * uy; s.cropBottom = b.ue() * uy;
    if (b.bad || s.cropLeft + s.cropRight >= s.codedWidth || s.cropTop + s.cropBottom >= s.codedHeight) return false;
  }
  if (b.u(1)) {   // VUI: only what the display info needs; a truncated VUI keeps the defaults
    if (b.u(1)) {
      static constexpr uint8_t sar[17][2] = {{1, 1}, {1, 1}, {12, 11}, {10, 11}, {16, 11}, {40, 33}, {24, 11}, {20, 11}, {32, 11}, {80, 33}, {18, 11}, {15, 11}, {64, 33}, {160, 99}, {4, 3}, {3, 2}, {2, 1}};
      const unsigned idc = b.u(8);
      unsigned w = 1, h = 1;
      if (idc == 255) { w = b.u(16); h = b.u(16); } else if (idc < 17) { w = sar[idc][0]; h = sar[idc][1]; }
      if (!b.bad && w && h) { s.sarWidth = w; s.sarHeight = h; }
    }
    if (b.u(1)) b.u(1);
    if (b.u(1)) { b.u(4); if (b.u(1)) b.u(24); }
    if (b.u(1)) { b.ue(); b.ue(); }
    if (b.u(1)) {
      const uint64_t tick = uint64_t(b.u(16)) << 16 | b.u(16), scale = uint64_t(b.u(16)) << 16 | b.u(16);
      if (!b.bad && tick && scale) { const uint64_t f = scale * 500 / tick; if (f >= 1000 && f <= 240000) s.milliFps = unsigned(f); }
    }
  }
  out = s;
  return true;
}

struct H264Video::Decoder { ISVCDecoder* d = nullptr; };

H264Video::H264Video() : dec_(new Decoder) { reset(); }
H264Video::~H264Video() { if (dec_->d) { dec_->d->Uninitialize(); WelsDestroyDecoder(dec_->d); } delete dec_; }

void H264Video::reset() {
  if (dec_->d) { dec_->d->Uninitialize(); WelsDestroyDecoder(dec_->d); dec_->d = nullptr; }
  if (WelsCreateDecoder(&dec_->d) == 0 && dec_->d) {
    int quiet = WELS_LOG_QUIET; dec_->d->SetOption(DECODER_OPTION_TRACE_LEVEL, &quiet);
    SDecodingParam p{}; p.uiTargetDqLayer = 0xff; p.eEcActiveIdc = ERROR_CON_SLICE_COPY; p.sVideoProperty.eVideoBsType = VIDEO_BITSTREAM_AVC;
    dec_->d->Initialize(&p);
  }
  pending_.clear(); pendingVcl_ = false; pendingTs_ = kNoTimestamp; haveInfo_ = false; info_ = {};
}

void H264Video::feed(std::span<const uint8_t> packet, uint64_t ts, std::vector<MoviePicture>& out) {
  // An access unit boundary: after a coded slice, the first NAL of the next picture (first_mb_in_slice = 0) or one of the types that precede it.
  forEachNal(packet, [&](std::span<const uint8_t> nal) {
    if (nal.empty()) return;
    const unsigned type = nal[0] & 31;
    const bool vcl = type == 1 || type == 5;
    if (pendingVcl_ && ((vcl && nal.size() > 1 && (nal[1] & 0x80)) || (type >= 6 && type <= 9))) decodePending(out);
    if (type == 7) { H264StreamInfo s; if (parseH264Sps(nal, s)) { info_ = s; haveInfo_ = true; } }
    if (pending_.empty() || (vcl && !pendingVcl_)) pendingTs_ = ts;
    static constexpr uint8_t code[4] = {0, 0, 0, 1};
    pending_.insert(pending_.end(), code, code + 4); pending_.insert(pending_.end(), nal.begin(), nal.end());
    pendingVcl_ |= vcl;
  });
}

void H264Video::take(void* pi, std::vector<MoviePicture>& out) {
  const auto& i = *static_cast<SBufferInfo*>(pi);
  if (i.iBufferStatus != 1 || !i.pDst[0]) return;
  const auto& b = i.UsrData.sSystemBuffer;
  if (b.iWidth <= 0 || b.iHeight <= 0) return;
  MoviePicture p; p.width = unsigned(b.iWidth); p.height = unsigned(b.iHeight); p.timestamp = i.uiOutYuvTimeStamp;
  auto plane = [](std::vector<uint8_t>& d, const uint8_t* s, int stride, unsigned w, unsigned h) {
    d.resize(size_t(w) * h); for (unsigned r = 0; r < h; ++r) std::memcpy(&d[size_t(r) * w], s + ptrdiff_t(r) * stride, w);
  };
  plane(p.y, i.pDst[0], b.iStride[0], p.width, p.height);
  plane(p.u, i.pDst[1], b.iStride[1], (p.width + 1) / 2, (p.height + 1) / 2);
  plane(p.v, i.pDst[2], b.iStride[1], (p.width + 1) / 2, (p.height + 1) / 2);
  out.push_back(std::move(p));
}

void H264Video::decodePending(std::vector<MoviePicture>& out) {
  if (dec_->d && !pending_.empty()) {
    uint8_t* dst[3] = {}; SBufferInfo i{}; i.uiInBsTimeStamp = pendingTs_;
    const auto state = dec_->d->DecodeFrameNoDelay(pending_.data(), int(pending_.size()), dst, &i);
    if (state != dsErrorFree) ++errors_;
    for (int k = 0; k < 3; ++k) if (dst[k]) i.pDst[k] = dst[k];
    take(&i, out);
    if (pendingVcl_) ++units_;
  }
  pending_.clear(); pendingVcl_ = false; pendingTs_ = kNoTimestamp;
}

void H264Video::finish(std::vector<MoviePicture>& out) {
  decodePending(out);
  if (!dec_->d) return;
  int held = 0; dec_->d->GetOption(DECODER_OPTION_NUM_OF_FRAMES_REMAINING_IN_BUFFER, &held);
  for (; held > 0; --held) { uint8_t* dst[3] = {}; SBufferInfo i{}; dec_->d->FlushFrame(dst, &i); for (int k = 0; k < 3; ++k) if (dst[k]) i.pDst[k] = dst[k]; take(&i, out); }
}
}  // namespace manta
