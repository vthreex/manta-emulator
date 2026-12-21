#pragma once
// EXPLORATORY: one decoded picture of the USB movie player (coprocessor), whichever decoder model produced it (HVD = H.264, MVD = MPEG-2).
// The presenter shows it through the ORIGINAL firmware's scaler window, like the other generated inputs. Not verified panel output.
#include "video/input_picture.hpp"
#include <cstdint>
#include <vector>
namespace manta {
struct MoviePicture {
  unsigned width = 0, height = 0;      // displayed (cropped) size
  std::vector<uint8_t> y, u, v;        // 4:2:0 planes without padding: width x height, ((width+1)/2) x ((height+1)/2)
  uint64_t timestamp = 0;              // as given by the player
  bool empty() const { return y.empty(); }
};
inline InputPicture toBgra(const MoviePicture& p) {   // BT.601, limited range (same assumption as Mpeg2Video::picture)
  InputPicture o; o.width = p.width; o.height = p.height; o.bgra.resize(size_t(p.width) * p.height);
  const unsigned cw = (p.width + 1) / 2;
  auto cl = [](int v) { return uint32_t(v < 0 ? 0 : v > 255 ? 255 : v); };
  for (unsigned r = 0; r < p.height; ++r) {
    const uint8_t *Y = &p.y[size_t(r) * p.width], *U = &p.u[size_t(r / 2) * cw], *V = &p.v[size_t(r / 2) * cw];
    uint32_t* d = &o.bgra[size_t(r) * p.width];
    for (unsigned x = 0; x < p.width; ++x) {
      const int c = 298 * (Y[x] - 16) + 128, cb = U[x / 2] - 128, cr = V[x / 2] - 128;
      d[x] = 0xff000000u | cl((c + 409 * cr) >> 8) << 16 | cl((c - 100 * cb - 208 * cr) >> 8) << 8 | cl((c + 516 * cb) >> 8);
    }
  }
  return o;
}
}  // namespace manta
