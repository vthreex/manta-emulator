// EXPLORATORY model of the SUNPLUS GPU command FIFO (Sunplus SPHE8600). Derived from the DirectFB "spgraphic" driver in the kernel blob
// (0x8016c400..0x80171800) and recorded FIFO traces; every semantic below is a hypothesis to be checked against rendered surfaces.
//
// NOTE: for blits regs 0x50/0x51/0x56 describe the SOURCE surface and 0x60/0x61/0x66 the DESTINATION (fill: destination = 0x60..).
// Command word = (reg << 24) | data24. Words with reg 0xA0 execute: low nibble = command, bits 8.. = DirectFB blit/draw flags.
//   cmd 0 fill rectangle   cmd 3 blit   cmd 5 stretch blit   (cmd 1/2/4: line / triangle / tile, not modelled)
// Supports LUT8 (fmt 0x0c, 1 Bpp), 16bpp RGB565/ARGB1555/ARGB4444 (2 Bpp), and 32bpp ARGB8888 (4 Bpp), plus automatic OSD surface tracking.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

struct SunplusGpu {
  uint32_t reg[256] = {};
  uint8_t* ram = nullptr;
  size_t ramSize = 0;
  uint64_t executed[8] = {}, unsupported = 0, clipped = 0;

  // Auto-detected primary OSD destination surface (largest >= 640x400 target drawn by GPU)
  uint32_t osdBase = 0;
  int osdW = 0, osdH = 0, osdBpp = 1;
  uint32_t osdFmt = 0x0c;
  bool dirty = false;

  static int sx12(uint32_t v) { v &= 0xfff; return v & 0x800 ? int(v) - 0x1000 : int(v); }

  static int bppFromFmt(uint32_t fmt) {
    // SPHE8600 DirectFB spgraphic format codes:
    // 0x0c = LUT8 (1 Bpp), 0x08/0x09/0x0a/0x0b/0x04..0x07 = 16bpp (RGB565/ARGB1555/ARGB4444), 0x00..0x03/0x0d/0x0e = 32bpp (ARGB8888)
    uint32_t f = fmt & 0xff;
    if (f == 0x0c || f == 0x00) return 1;   // 0x00 before reg[0x70] is set defaults to LUT8
    if (f == 0x0e || f == 0x0f || f == 0x0d || f == 0x01 || f == 0x02) return 4;
    if (f >= 0x04 && f <= 0x0b) return 2;
    return 1;
  }

  struct Surf { uint32_t base; int w, h, bpp; uint32_t fmt; bool ok; };

  Surf surface(int baseLo, int dimsReg, uint32_t fmt) const {
    Surf s;
    const uint32_t b = ((reg[baseLo + 1] & 0xffff) << 16 | (reg[baseLo] & 0xffff)) & 0x0fffffff;
    s.base = b;
    s.w = int((reg[dimsReg] >> 12) & 0xfff) + 1;
    s.h = int(reg[dimsReg] & 0xfff) + 1;
    s.fmt = fmt & 0xff;
    s.bpp = bppFromFmt(s.fmt);
    s.ok = ram && s.w > 0 && s.h > 0 && uint64_t(b) + uint64_t(s.w) * s.h * s.bpp <= ramSize;
    return s;
  }

  void trackOsd(const Surf& d) {
    // Follow the most recently drawn large surface: the service/factory menu renders into its own 512x600 surface, not the 1216x660 main OSD.
    if (d.w >= 480 && d.h >= 400 && d.w <= 1920 && d.h <= 1080) {
      if (osdBase == 0 || d.base != osdBase) {
        osdBase = d.base;
        osdW = d.w;
        osdH = d.h;
        osdBpp = d.bpp;
        osdFmt = d.fmt;
      }
      if (d.base == osdBase) dirty = true;
    }
  }

  void push(uint32_t w) {
    const uint32_t r = w >> 24;
    if (r != 0xA0) { reg[r] = w & 0xffffff; return; }
    const uint32_t cmd = w & 0xf, flags = (w >> 8) & 0xff;
    if (cmd < 8) ++executed[cmd];
    static const bool logGpu = std::getenv("SUNPLUS_GPU_LOG") != nullptr;
    if (logGpu) std::fprintf(stderr, "[gpu] cmd=%u flags=%02x fmt70=%06x src50=%06x/%06x dims56=%06x dst60=%06x/%06x dims66=%06x r71=%06x r72=%06x r73=%06x r75=%06x r76=%06x r80=%06x r81=%06x r90=%06x r91=%06x r92=%06x\n",
      cmd, flags, reg[0x70], reg[0x50], reg[0x51], reg[0x56], reg[0x60], reg[0x61], reg[0x66], reg[0x71], reg[0x72], reg[0x73], reg[0x75], reg[0x76], reg[0x80], reg[0x81], reg[0x90], reg[0x91], reg[0x92]);
    if (cmd == 0) fill(flags);
    else if (cmd == 3) blit(flags, false);
    else if (cmd == 5) blit(flags, true);
    else ++unsupported;
  }

  void fill(uint32_t flags) {
    (void)flags;
    const uint32_t dstFmt = reg[0x70] & 0xff;
    Surf d = surface(0x60, 0x66, dstFmt);
    if (!d.ok) { ++unsupported; return; }
    trackOsd(d);
    const int x = sx12(reg[0x80] >> 12), y = sx12(reg[0x80]);
    const int w = sx12(reg[0x81] >> 12) + 1, h = sx12(reg[0x81]) + 1;
    const int x0 = std::max(0, x), y0 = std::max(0, y);
    const int x1 = std::min(d.w, x + w), y1 = std::min(d.h, y + h);
    if (x0 >= x1 || y0 >= y1) { clipped += uint64_t(std::max(0, w)) * std::max(0, h); return; }
    if (d.bpp == 1) {
      const uint8_t c = uint8_t(reg[0x73] & 0xff);
      for (int py = y0; py < y1; ++py)
        std::memset(ram + d.base + size_t(py) * d.w + x0, c, size_t(x1 - x0));
    } else if (d.bpp == 2) {
      const uint16_t c = uint16_t(reg[0x73] & 0xffff);
      for (int py = y0; py < y1; ++py) {
        auto* row = reinterpret_cast<uint16_t*>(ram + d.base + size_t(py) * d.w * 2);
        for (int px = x0; px < x1; ++px) row[px] = c;
      }
    } else {
      const uint32_t c = (reg[0x74] << 16) | (reg[0x73] & 0xffff);
      for (int py = y0; py < y1; ++py) {
        auto* row = reinterpret_cast<uint32_t*>(ram + d.base + size_t(py) * d.w * 4);
        for (int px = x0; px < x1; ++px) row[px] = c;
      }
    }
  }

  void blit(uint32_t flags, bool stretch) {
    const uint32_t fmt = reg[0x70] & 0xff;
    Surf s = surface(0x50, 0x56, fmt), d = surface(0x60, 0x66, fmt);
    if (!d.ok || !s.ok) { ++unsupported; return; }
    trackOsd(d);
    const int sxp = sx12(reg[0x90] >> 12), syp = sx12(reg[0x90]);
    const int sw = sx12(reg[0x91] >> 12) + 1, sh = sx12(reg[0x91]) + 1;
    const int cx0 = sx12(reg[0x75] >> 12), cy0 = sx12(reg[0x75]);
    const int cx1 = sx12(reg[0x76] >> 12), cy1 = sx12(reg[0x76]);
    int dx, dy, dw, dh;
    if (stretch) { dx = cx0; dy = cy0; dw = cx1 - cx0 + 1; dh = cy1 - cy0 + 1; }
    else { dx = sx12(reg[0x92] >> 12); dy = sx12(reg[0x92]); dw = sw; dh = sh; }
    const bool key = (flags & 0x08) != 0;
    const uint32_t ck = reg[0x71];
    if (dw <= 0 || dh <= 0 || sw <= 0 || sh <= 0) return;

    const int clipL = std::max(0, stretch ? 0 : cx0);
    const int clipT = std::max(0, stretch ? 0 : cy0);
    const int clipR = std::min(d.w - 1, stretch ? d.w - 1 : cx1);
    const int clipB = std::min(d.h - 1, stretch ? d.h - 1 : cy1);

    if (s.bpp == 1 && d.bpp == 1) {
      const uint8_t ck8 = uint8_t(ck & 0xff);
      if (!stretch && !key) {
        int i0 = std::max(0, std::max(clipL - dx, -sxp));
        int j0 = std::max(0, std::max(clipT - dy, -syp));
        int i1 = std::min(dw, std::min(clipR - dx + 1, s.w - sxp));
        int j1 = std::min(dh, std::min(clipB - dy + 1, s.h - syp));
        if (i0 < i1 && j0 < j1) {
          for (int j = j0; j < j1; ++j)
            std::memcpy(ram + d.base + size_t(dy + j) * d.w + (dx + i0),
                        ram + s.base + size_t(syp + j) * s.w + (sxp + i0),
                        size_t(i1 - i0));
        }
        return;
      }
      for (int j = 0; j < dh; ++j) {
        const int oy = dy + j;
        if (oy < clipT || oy > clipB) continue;
        const int iy = syp + (stretch ? j * sh / dh : j);
        if (iy < 0 || iy >= s.h) continue;
        const uint8_t* sr = ram + s.base + size_t(iy) * s.w;
        uint8_t* dr = ram + d.base + size_t(oy) * d.w;
        for (int i = 0; i < dw; ++i) {
          const int ox = dx + i;
          if (ox < clipL || ox > clipR) continue;
          const int ix = sxp + (stretch ? i * sw / dw : i);
          if (ix < 0 || ix >= s.w) continue;
          const uint8_t p = sr[ix];
          if (key && p == ck8) continue;
          dr[ox] = p;
        }
      }
    } else if (s.bpp == 2 && d.bpp == 2) {
      const uint16_t ck16 = uint16_t(ck & 0xffff);
      for (int j = 0; j < dh; ++j) {
        const int oy = dy + j;
        if (oy < clipT || oy > clipB) continue;
        const int iy = syp + (stretch ? j * sh / dh : j);
        if (iy < 0 || iy >= s.h) continue;
        const auto* sr = reinterpret_cast<const uint16_t*>(ram + s.base + size_t(iy) * s.w * 2);
        auto* dr = reinterpret_cast<uint16_t*>(ram + d.base + size_t(oy) * d.w * 2);
        for (int i = 0; i < dw; ++i) {
          const int ox = dx + i;
          if (ox < clipL || ox > clipR) continue;
          const int ix = sxp + (stretch ? i * sw / dw : i);
          if (ix < 0 || ix >= s.w) continue;
          const uint16_t p = sr[ix];
          if (key && p == ck16) continue;
          dr[ox] = p;
        }
      }
    } else if (s.bpp == 4 && d.bpp == 4) {
      for (int j = 0; j < dh; ++j) {
        const int oy = dy + j;
        if (oy < clipT || oy > clipB) continue;
        const int iy = syp + (stretch ? j * sh / dh : j);
        if (iy < 0 || iy >= s.h) continue;
        const auto* sr = reinterpret_cast<const uint32_t*>(ram + s.base + size_t(iy) * s.w * 4);
        auto* dr = reinterpret_cast<uint32_t*>(ram + d.base + size_t(oy) * d.w * 4);
        for (int i = 0; i < dw; ++i) {
          const int ox = dx + i;
          if (ox < clipL || ox > clipR) continue;
          const int ix = sxp + (stretch ? i * sw / dw : i);
          if (ix < 0 || ix >= s.w) continue;
          const uint32_t p = sr[ix];
          if (key && (p & 0xffffffu) == (ck & 0xffffffu)) continue;
          dr[ox] = p;
        }
      }
    }
  }
};
