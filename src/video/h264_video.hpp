#pragma once
// H.264 decoder behind the EXPLORATORY HVD model (src/peripherals/hvd.hpp): a thin wrapper around the OpenH264 decoder (third_party/openh264)
// that takes Annex B data in the pieces the original player queues and returns pictures in display order.
#include "video/movie_picture.hpp"
#include <cstdint>
#include <span>
#include <string>
#include <vector>
namespace manta {
struct H264StreamInfo {   // from the sequence parameter set
  unsigned codedWidth = 0, codedHeight = 0, cropLeft = 0, cropRight = 0, cropTop = 0, cropBottom = 0;
  unsigned sarWidth = 1, sarHeight = 1, milliFps = 0;   // milliFps 0 = the stream does not say
  unsigned profile = 0, level = 0;
  bool frameMbsOnly = true;                             // false = interlaced coding, which the decoder does not support
  bool operator==(const H264StreamInfo&) const = default;
};
bool parseH264Sps(std::span<const uint8_t> nal, H264StreamInfo& out);   // nal without start code

class H264Video {
public:
  H264Video();
  ~H264Video();
  H264Video(const H264Video&) = delete;
  H264Video& operator=(const H264Video&) = delete;
  void reset();
  // Queue one packet (whole NAL units). An access unit is decoded when the packet that starts the next one arrives, or on finish().
  void feed(std::span<const uint8_t> packet, uint64_t timestamp, std::vector<MoviePicture>& out);
  void finish(std::vector<MoviePicture>& out);   // end of stream: decode what is pending and return every held picture
  bool haveInfo() const { return haveInfo_; }
  const H264StreamInfo& info() const { return info_; }
  uint64_t errors() const { return errors_; }
  uint64_t accessUnits() const { return units_; }
private:
  void decodePending(std::vector<MoviePicture>& out);
  void take(void* info, std::vector<MoviePicture>& out);
  struct Decoder;
  Decoder* dec_ = nullptr;
  std::vector<uint8_t> pending_;
  uint64_t pendingTs_ = 0, errors_ = 0, units_ = 0;
  bool pendingVcl_ = false, haveInfo_ = false;
  H264StreamInfo info_;
};
}  // namespace manta
