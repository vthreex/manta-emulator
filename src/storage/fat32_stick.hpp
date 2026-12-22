#pragma once
// Host-side FAT32 helpers for the EXPLORATORY virtual USB stick (peripherals/usb_host.hpp):
//  * buildFolderStick: a host folder becomes an MBR + FAT32 disk (same layout as tools/make_pendrive_image.py and site/live/pendrive.js:
//    partition at LBA 2048, 32 reserved sectors, two FATs, root at cluster 2, VFAT long names with unique 8.3 aliases). Only the part of
//    the disk that holds metadata and file data is stored; the free tail is sparse (UsbMassStorage capacityBlocks), so a 2 GiB stick costs
//    what the files cost.
//  * exportNewFiles: walks the FAT32 file system the guest left on the stick (e.g. the firmware's own recordings in /_MSTPVR) and copies
//    every file that does not exist in the host folder yet. Existing host files are never overwritten or deleted.
// This is host tooling for a labelled exploratory device; nothing here is read from or claimed about the TV hardware.
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace manta::fat32 {

struct Stick {
  std::vector<uint8_t> image;   // MBR + partition up to the last used cluster
  uint64_t capacityBlocks = 0;  // whole disk in 512-byte blocks
  uint64_t files = 0, bytes = 0;
};

namespace detail {
inline void put16(uint8_t* p, uint32_t v) { p[0] = uint8_t(v); p[1] = uint8_t(v >> 8); }
inline void put32(uint8_t* p, uint32_t v) { put16(p, v & 0xffff); put16(p + 2, v >> 16); }
inline uint32_t get16(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8; }
inline uint32_t get32(const uint8_t* p) { return get16(p) | get16(p + 2) << 16; }

// UTF-8 -> UTF-16 code units (BMP + surrogate pairs); invalid bytes become '_'.
inline std::u16string utf16(const std::string& s) {
  std::u16string out;
  for (size_t i = 0; i < s.size();) {
    uint32_t c = uint8_t(s[i]), n = 0;
    if (c < 0x80) n = 0; else if ((c & 0xe0) == 0xc0) { c &= 0x1f; n = 1; } else if ((c & 0xf0) == 0xe0) { c &= 0x0f; n = 2; } else if ((c & 0xf8) == 0xf0) { c &= 0x07; n = 3; } else { out.push_back(u'_'); ++i; continue; }
    if (i + n >= s.size() + (n ? 0 : 1) && n) { out.push_back(u'_'); break; }
    for (uint32_t k = 1; k <= n; ++k) c = (c << 6) | (uint8_t(s[i + k]) & 0x3f);
    i += n + 1;
    if (c >= 0x10000) { c -= 0x10000; out.push_back(char16_t(0xd800 + (c >> 10))); out.push_back(char16_t(0xdc00 + (c & 0x3ff))); }
    else out.push_back(char16_t(c));
  }
  return out;
}
inline std::string utf8(const std::u16string& s) {
  std::string out;
  for (size_t i = 0; i < s.size(); ++i) {
    uint32_t c = s[i];
    if (c >= 0xd800 && c < 0xdc00 && i + 1 < s.size()) { c = 0x10000 + ((c - 0xd800) << 10) + (s[++i] - 0xdc00); }
    if (c < 0x80) out.push_back(char(c));
    else if (c < 0x800) { out.push_back(char(0xc0 | c >> 6)); out.push_back(char(0x80 | (c & 0x3f))); }
    else if (c < 0x10000) { out.push_back(char(0xe0 | c >> 12)); out.push_back(char(0x80 | ((c >> 6) & 0x3f))); out.push_back(char(0x80 | (c & 0x3f))); }
    else { out.push_back(char(0xf0 | c >> 18)); out.push_back(char(0x80 | ((c >> 12) & 0x3f))); out.push_back(char(0x80 | ((c >> 6) & 0x3f))); out.push_back(char(0x80 | (c & 0x3f))); }
  }
  return out;
}

inline std::string shortAlias(const std::string& name, std::set<std::string>& used) {
  const auto dot = name.rfind('.');
  std::string base = dot == std::string::npos || dot == 0 ? name : name.substr(0, dot), ext = dot == std::string::npos || dot == 0 ? "" : name.substr(dot + 1);
  auto clean = [](const std::string& s) { std::string r; for (unsigned char c : s) if (std::isalnum(c) || std::strchr("_-$~!#%&{}()@'`^", c)) r.push_back(char(std::toupper(c))); return r; };
  std::string b = clean(base).substr(0, 8), e = clean(ext).substr(0, 3);
  if (b.empty()) b = "FILE";
  for (int n = 0; n < 100000; ++n) {
    std::string cb = n == 0 ? b : b.substr(0, std::max<int>(1, 8 - int(std::to_string(n).size()) - 1)) + "~" + std::to_string(n);
    std::string cand = cb; cand.resize(8, ' '); std::string ee = e; ee.resize(3, ' '); cand += ee;
    if (used.insert(cand).second) return cand;
  }
  throw std::runtime_error("USB stick: cannot make an 8.3 alias for " + name);
}
inline uint8_t lfnChecksum(const std::string& alias) { uint8_t s = 0; for (unsigned char c : alias) s = uint8_t(((s & 1) << 7) + (s >> 1) + c); return s; }

inline void dosTime(std::filesystem::file_time_type ft, uint16_t& tm, uint16_t& dt) {
  std::time_t t = std::time(nullptr);
  try {
    t = std::chrono::system_clock::to_time_t(std::chrono::time_point_cast<std::chrono::system_clock::duration>(ft - std::filesystem::file_time_type::clock::now() + std::chrono::system_clock::now()));
  } catch (...) {}
  std::tm lt{};
#ifdef _WIN32
  localtime_s(&lt, &t);
#else
  localtime_r(&t, &lt);
#endif
  tm = uint16_t(lt.tm_hour << 11 | lt.tm_min << 5 | lt.tm_sec / 2);
  dt = uint16_t((std::max(lt.tm_year + 1900, 1980) - 1980) << 9 | (lt.tm_mon + 1) << 5 | lt.tm_mday);
}
}  // namespace detail

// dir: host folder (every regular file below it, sub-folders kept). capacityMiB: size of the whole disk (64..2048).
inline Stick buildFolderStick(const std::filesystem::path& dir, uint64_t capacityMiB = 2048, const std::string& label = "MANTA") {
  using namespace detail;
  namespace fs = std::filesystem;
  if (!fs::is_directory(dir)) throw std::runtime_error("USB stick folder not found: " + dir.string());
  if (capacityMiB < 64 || capacityMiB > 2048) throw std::runtime_error("USB stick size must be 64..2048 MiB");
  const uint64_t totalBlocks = capacityMiB << 11, partStart = 2048, partBlocks = totalBlocks - partStart, reserved = 32;
  // Largest cluster (up to 16 KiB) that still gives a valid FAT32 (>= 65525 clusters).
  uint32_t spc = 32, fatSectors = 0; uint64_t clusters = 0;
  for (;; spc /= 2) {
    clusters = (partBlocks - reserved) / spc;
    for (int i = 0; i < 10; ++i) { fatSectors = uint32_t(((clusters + 2) * 4 + 511) / 512); clusters = (partBlocks - reserved - 2ull * fatSectors) / spc; }
    if (clusters >= 65600 || spc == 1) break;
  }
  if (clusters < 65525) throw std::runtime_error("USB stick too small for FAT32");
  const uint64_t csz = uint64_t(spc) * 512, dataStart = reserved + 2ull * fatSectors;   // partition-relative sectors
  std::vector<uint32_t> fat(size_t(clusters + 2), 0);
  fat[0] = 0x0FFFFFF8; fat[1] = 0x0FFFFFFF; fat[2] = 0x0FFFFFFF;
  uint32_t nextFree = 3;
  std::vector<uint8_t> data;   // cluster 2 onwards, grown on demand
  Stick out; out.capacityBlocks = totalBlocks;
  auto alloc = [&](uint64_t nbytes) {
    const uint64_t n = std::max<uint64_t>(1, (nbytes + csz - 1) / csz);
    if (nextFree + n > clusters + 2) throw std::runtime_error("USB stick full: the folder does not fit in " + std::to_string(capacityMiB) + " MiB");
    const uint32_t first = nextFree;
    for (uint64_t i = 0; i < n; ++i) fat[first + i] = i + 1 < n ? uint32_t(first + i + 1) : 0x0FFFFFFF;
    nextFree += uint32_t(n);
    data.resize(size_t(nextFree - 2) * csz);
    return first;
  };
  auto writeChain = [&](uint32_t c, const uint8_t* p, uint64_t n) {
    for (uint64_t off = 0; off < n; off += csz, c = fat[c]) std::memcpy(&data[size_t(c - 2) * csz], p + off, size_t(std::min<uint64_t>(csz, n - off)));
  };
  auto entry = [](const std::string& alias, uint8_t attr, uint32_t cluster, uint32_t size, uint16_t tm, uint16_t dt) {
    std::vector<uint8_t> e(32, 0);
    std::memcpy(e.data(), alias.data(), 11); e[11] = attr;
    put16(&e[14], tm); put16(&e[16], dt); put16(&e[18], dt); put16(&e[20], cluster >> 16); put16(&e[22], tm); put16(&e[24], dt); put16(&e[26], cluster & 0xffff); put32(&e[28], size);
    return e;
  };
  auto lfn = [](const std::string& name, const std::string& alias) {
    std::u16string u = utf16(name); u.push_back(0);
    while (u.size() % 13) u.push_back(0xffff);
    const size_t parts = u.size() / 13; const uint8_t chk = lfnChecksum(alias);
    std::vector<uint8_t> out;
    for (size_t k = parts; k-- > 0;) {
      std::vector<uint8_t> e(32, 0); const char16_t* p = &u[k * 13];
      e[0] = uint8_t((k + 1) | (k + 1 == parts ? 0x40 : 0)); e[11] = 0x0f; e[13] = chk;
      for (int i = 0; i < 5; ++i) put16(&e[1 + 2 * i], p[i]);
      for (int i = 0; i < 6; ++i) put16(&e[14 + 2 * i], p[5 + i]);
      for (int i = 0; i < 2; ++i) put16(&e[28 + 2 * i], p[11 + i]);
      out.insert(out.end(), e.begin(), e.end());
    }
    return out;
  };
  std::function<void(const fs::path&, uint32_t, uint32_t)> buildDir = [&](const fs::path& path, uint32_t parent, uint32_t self) {
    std::vector<uint8_t> raw; std::set<std::string> used;
    uint16_t tm = 0, dt = 0; dosTime(fs::file_time_type::clock::now(), tm, dt);
    if (parent) {
      auto a = entry(".          ", 0x10, self, 0, tm, dt), b = entry("..         ", 0x10, parent == 2 ? 0 : parent, 0, tm, dt);
      raw.insert(raw.end(), a.begin(), a.end()); raw.insert(raw.end(), b.begin(), b.end());
    }
    std::vector<fs::directory_entry> items;
    for (auto& it : fs::directory_iterator(path, fs::directory_options::skip_permission_denied)) items.push_back(it);
    std::sort(items.begin(), items.end(), [](auto& x, auto& y) { auto a = x.path().filename().u8string(), b = y.path().filename().u8string();
      std::transform(a.begin(), a.end(), a.begin(), [](auto c) { return decltype(c)(std::tolower(int(c))); }); std::transform(b.begin(), b.end(), b.begin(), [](auto c) { return decltype(c)(std::tolower(int(c))); }); return a < b; });
    for (auto& it : items) {
      const auto u8 = it.path().filename().u8string(); const std::string name(u8.begin(), u8.end());
      std::error_code ec; uint16_t ftm = tm, fdt = dt;
      if (auto t = it.last_write_time(ec); !ec) dosTime(t, ftm, fdt);
      if (it.is_directory(ec)) {
        const std::string alias = shortAlias(name, used);
        const uint32_t first = alloc(csz);
        auto l = lfn(name, alias); auto e = entry(alias, 0x10, first, 0, ftm, fdt);
        raw.insert(raw.end(), l.begin(), l.end()); raw.insert(raw.end(), e.begin(), e.end());
        buildDir(it.path(), self, first);
      } else if (it.is_regular_file(ec)) {
        const uint64_t size = it.file_size(ec);
        if (ec || size > 0xFFFFFFFFull) continue;   // FAT32 file size limit
        const std::string alias = shortAlias(name, used);
        uint32_t first = 0;
        if (size) {
          first = alloc(size);
          std::ifstream f(it.path(), std::ios::binary);
          std::vector<uint8_t> buf(size_t(std::min<uint64_t>(size, 8u << 20)));
          uint32_t c = first; uint64_t off = 0;
          while (off < size) {   // stream in whole clusters
            const uint64_t whole = buf.size() / csz * csz;   // whole clusters that fit the buffer (at least one)
            const uint64_t chunk = std::min<uint64_t>(whole != 0 ? whole : csz, size - off);
            if (buf.size() < chunk) buf.resize(size_t(chunk));
            f.read(reinterpret_cast<char*>(buf.data()), std::streamsize(chunk));
            if (f.gcount() != std::streamsize(chunk)) throw std::runtime_error("USB stick: cannot read " + it.path().string());
            writeChain(c, buf.data(), chunk);
            for (uint64_t k = 0; k < (chunk + csz - 1) / csz && c < 0x0FFFFFF8; ++k) c = fat[c];
            off += chunk;
          }
        }
        auto l = lfn(name, alias); auto e = entry(alias, 0x20, first, uint32_t(size), ftm, fdt);
        raw.insert(raw.end(), l.begin(), l.end()); raw.insert(raw.end(), e.begin(), e.end());
        ++out.files; out.bytes += size;
      }
    }
    // the directory's own chain: one cluster already allocated, extend if the entries need more (plus room for the guest's new entries)
    const uint64_t need = std::max<uint64_t>(1, (raw.size() + 64 * 32 + csz - 1) / csz);
    uint32_t tail = self; uint64_t have = 1;
    while (fat[tail] < 0x0FFFFFF8) { tail = fat[tail]; ++have; }
    if (need > have) fat[tail] = alloc((need - have) * csz);
    writeChain(self, raw.data(), raw.size());
  };
  data.resize(size_t(csz));   // root directory = cluster 2
  buildDir(dir, 0, 2);
  // Assemble MBR + partition (dense part only)
  const uint64_t usedBlocks = partStart + dataStart + uint64_t(nextFree - 2) * spc;
  out.image.assign(size_t(usedBlocks) * 512, 0);
  uint8_t* mbr = out.image.data();
  put32(mbr + 440, 0x4D414E54);
  uint8_t* pe = mbr + 446; pe[0] = 0; pe[1] = 0; pe[2] = 0x21; pe[3] = 0; pe[4] = 0x0C; pe[5] = 0xFE; pe[6] = 0xFF; pe[7] = 0xFF;
  put32(pe + 8, uint32_t(partStart)); put32(pe + 12, uint32_t(partBlocks));
  mbr[510] = 0x55; mbr[511] = 0xAA;
  uint8_t* part = mbr + partStart * 512;
  std::vector<uint8_t> boot(512, 0), info(512, 0);
  boot[0] = 0xEB; boot[1] = 0x58; boot[2] = 0x90; std::memcpy(&boot[3], "MSDOS5.0", 8);
  put16(&boot[11], 512); boot[13] = uint8_t(spc); put16(&boot[14], uint32_t(reserved)); boot[16] = 2; boot[21] = 0xF8; put16(&boot[24], 63); put16(&boot[26], 255);
  put32(&boot[28], uint32_t(partStart)); put32(&boot[32], uint32_t(partBlocks)); put32(&boot[36], fatSectors); put32(&boot[44], 2); put16(&boot[48], 1); put16(&boot[50], 6);
  boot[64] = 0x80; boot[66] = 0x29; put32(&boot[67], 0x4D414E54);
  std::string lab = label; for (auto& c : lab) c = char(std::toupper(static_cast<unsigned char>(c))); lab.resize(11, ' '); std::memcpy(&boot[71], lab.data(), 11);
  std::memcpy(&boot[82], "FAT32   ", 8); boot[510] = 0x55; boot[511] = 0xAA;
  put32(&info[0], 0x41615252); put32(&info[484], 0x61417272); put32(&info[488], uint32_t(clusters - (nextFree - 2))); put32(&info[492], nextFree); info[510] = 0x55; info[511] = 0xAA;
  for (uint64_t base : {0ull, 6ull}) { std::memcpy(part + base * 512, boot.data(), 512); std::memcpy(part + (base + 1) * 512, info.data(), 512); }
  for (int i = 0; i < 2; ++i) {
    uint8_t* f = part + (reserved + uint64_t(i) * fatSectors) * 512;
    for (size_t c = 0; c < fat.size(); ++c) put32(f + c * 4, fat[c]);
  }
  std::memcpy(part + dataStart * 512, data.data(), data.size());
  return out;
}

// read(lba, count, dst) reads whole 512-byte blocks of the disk. Returns the host paths written.
inline std::vector<std::filesystem::path> exportNewFiles(const std::function<void(uint64_t, uint32_t, uint8_t*)>& read, const std::filesystem::path& dest) {
  using namespace detail;
  namespace fs = std::filesystem;
  std::vector<uint8_t> s(512);
  read(0, 1, s.data());
  if (s[510] != 0x55 || s[511] != 0xAA) throw std::runtime_error("USB stick: no MBR");
  const uint64_t part = get32(&s[446 + 8]);
  read(part, 1, s.data());
  const uint32_t bps = get16(&s[11]), spc = s[13], rsv = get16(&s[14]), nfat = s[16], fatsz = get32(&s[36]), root = get32(&s[44]);
  if (bps != 512 || !spc || !nfat || !fatsz) throw std::runtime_error("USB stick: not a FAT32 volume");
  const uint64_t fat0 = part + rsv, data = fat0 + uint64_t(nfat) * fatsz;
  std::vector<uint8_t> fatSector(512); uint64_t cached = UINT64_MAX;
  auto next = [&](uint32_t c) { const uint64_t sec = fat0 + uint64_t(c) * 4 / 512; if (sec != cached) { read(sec, 1, fatSector.data()); cached = sec; } return get32(&fatSector[(c * 4) % 512]) & 0x0FFFFFFF; };
  auto chain = [&](uint32_t c) { std::vector<uint32_t> out; while (c >= 2 && c < 0x0FFFFFF8 && out.size() < (1u << 22)) { out.push_back(c); c = next(c); } return out; };
  std::vector<fs::path> written;
  std::vector<uint8_t> cl(size_t(spc) * 512);
  std::function<void(uint32_t, const fs::path&, int)> walk = [&](uint32_t dirc, const fs::path& rel, int depth) {
    if (depth > 16) return;
    std::vector<uint8_t> raw;
    for (uint32_t c : chain(dirc)) { read(data + uint64_t(c - 2) * spc, spc, cl.data()); raw.insert(raw.end(), cl.begin(), cl.end()); }
    std::u16string longName;
    for (size_t i = 0; i + 32 <= raw.size(); i += 32) {
      const uint8_t* e = &raw[i];
      if (e[0] == 0) break;
      if (e[0] == 0xE5) { longName.clear(); continue; }
      if (e[11] == 0x0F) {
        std::u16string part;
        for (int k = 0; k < 5; ++k) part.push_back(char16_t(get16(e + 1 + 2 * k)));
        for (int k = 0; k < 6; ++k) part.push_back(char16_t(get16(e + 14 + 2 * k)));
        for (int k = 0; k < 2; ++k) part.push_back(char16_t(get16(e + 28 + 2 * k)));
        if (auto z = part.find(char16_t(0)); z != std::u16string::npos) part.resize(z);
        while (!part.empty() && part.back() == 0xFFFF) part.pop_back();
        longName = part + longName; continue;
      }
      std::string name;
      if (!longName.empty()) name = utf8(longName);
      else {
        std::string b(reinterpret_cast<const char*>(e), 8), x(reinterpret_cast<const char*>(e + 8), 3);
        while (!b.empty() && b.back() == ' ') b.pop_back();
        while (!x.empty() && x.back() == ' ') x.pop_back();
        name = x.empty() ? b : b + "." + x;
      }
      longName.clear();
      if (e[11] & 0x08 || name == "." || name == ".." || name.empty()) continue;
      for (auto& ch : name) if (ch == '/' || ch == '\\' || ch == ':' || ch == '*' || ch == '?' || ch == '"' || ch == '<' || ch == '>' || ch == '|') ch = '_';
      const uint32_t first = get16(e + 20) << 16 | get16(e + 26), size = get32(e + 28);
      const fs::path relPath = rel / fs::path(std::u8string(reinterpret_cast<const char8_t*>(name.data()), name.size()));
      if (e[11] & 0x10) { walk(first, relPath, depth + 1); continue; }
      const fs::path target = dest / relPath;
      std::error_code ec;
      if (fs::exists(target, ec)) continue;   // never overwrite the user's files
      fs::create_directories(target.parent_path(), ec);
      std::ofstream f(target, std::ios::binary);
      if (!f) throw std::runtime_error("USB stick export: cannot write " + target.string());
      uint64_t left = size;
      for (uint32_t c : chain(first)) {
        if (!left) break;
        read(data + uint64_t(c - 2) * spc, spc, cl.data());
        const uint64_t n = std::min<uint64_t>(left, cl.size());
        f.write(reinterpret_cast<const char*>(cl.data()), std::streamsize(n)); left -= n;
      }
      written.push_back(target);
    }
  };
  walk(root, fs::path(), 0);
  return written;
}

}  // namespace manta::fat32
