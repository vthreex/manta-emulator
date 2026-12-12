// Host check of the Android embedding: the same calls the app makes through JNI (app/src/main/cpp/manta_jni.cpp), without a phone.
//   python3 android/tools/prepare_assets.py /tmp/a
//   cmake -S android/app/src/main/cpp -B /tmp/host -G Ninja -DCMAKE_BUILD_TYPE=Release && ninja -C /tmp/host
//   /tmp/host/manta /tmp/a/manta [cold]
// Runs the profile (args.txt) from the asset tree, presses MENU, writes frames as PPM into the current directory, prints speed.
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>
#include <unistd.h>

int manta_main(int argc, char** argv);   // src/main.cpp's main(), renamed for this executable only (CMakeLists.txt)
extern "C" {
int manta_step(double n);
double manta_dispatches();
void manta_key(const char* function);
double manta_frame_update();
uint8_t* manta_frame_rgba();
int manta_frame_width();
int manta_frame_height();
int manta_audio_read(int16_t* dst, int frames);
}

static void ppm(const char* name) {
  const int w = manta_frame_width(), h = manta_frame_height();
  const uint8_t* p = manta_frame_rgba();
  if (!p || w <= 0) { std::printf("%s: no frame\n", name); return; }
  std::ofstream f(name, std::ios::binary);
  f << "P6\n" << w << ' ' << h << "\n255\n";
  for (int i = 0; i < w * h; ++i) f.write(reinterpret_cast<const char*>(p + i * 4), 3);
  std::printf("wrote %s (%dx%d)\n", name, w, h);
}

int main(int argc, char** argv) {
  if (argc < 2) { std::fprintf(stderr, "usage: %s ASSETDIR/manta [cold]\n", argv[0]); return 2; }
  const std::string dir = argv[1];
  const bool cold = argc > 2 && !std::strcmp(argv[2], "cold");
  std::vector<std::string> args{"manta"};
  std::ifstream in(dir + "/args.txt");
  for (std::string a; std::getline(in, a);) if (!a.empty()) args.push_back(a);
  if (cold) {   // as the app's cold boot: no save state, start at the reset vector
    for (size_t i = 0; i < args.size(); ++i) if (args[i] == "--load-state") { args.erase(args.begin() + i, args.begin() + i + 2); break; }
    std::erase(args, std::string("--load-state-allow-extra-options"));
    args.push_back("--native-cold-boot");
  }
  const std::string cwd = std::string(getcwd(nullptr, 0));
  if (chdir((dir + "/root").c_str()) != 0) { std::perror("chdir"); return 2; }
  std::vector<char*> av;
  for (auto& s : args) av.push_back(s.data());
  av.push_back(nullptr);
  int rc = manta_main(int(args.size()), av.data());
  std::printf("start rc=%d\n", rc);
  if (rc) return 1;
  chdir(cwd.c_str());
  auto t0 = std::chrono::steady_clock::now();
  const double d0 = manta_dispatches(), target = d0 + (cold ? 1.2e9 : 3e8);
  int r = 0;
  int16_t audio[9600 * 2];
  size_t audioFrames = 0;
  while (r == 0 && manta_dispatches() < target) { r = manta_step(500000); audioFrames += manta_audio_read(audio, 9600); manta_frame_update(); }
  double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  std::printf("ran %.0f M dispatches in %.1f s (%.1f M/s), step rc=%d, audio frames %zu\n", (manta_dispatches() - d0) / 1e6, s, (manta_dispatches() - d0) / 1e6 / s, r, audioFrames);
  manta_frame_update(); ppm("smoke-idle.ppm");
  manta_key("MENU");
  const double until = manta_dispatches() + 6e7;
  while (r == 0 && manta_dispatches() < until) { r = manta_step(500000); manta_frame_update(); }
  ppm("smoke-menu.ppm");
  return r == 0 ? 0 : 1;
}
