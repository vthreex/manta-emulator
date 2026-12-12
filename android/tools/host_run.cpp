// Scripted host run of the Android embedding (same calls as the app): resume the live save state, deliver remote functions at given
// instruction counts (relative to the start), write frames. Used to try input models on the host before they go into the app.
//   host_run ASSETDIR/manta SCRIPT [extra args...]
// SCRIPT lines: "<M instructions> key <function>" | "<M> shot <name>" | "<M> flash <overlay path>" | "<M> end"   (# comments)
// Extra arg --cold: cold boot from the reset vector (no save state), as the app's Cold boot. Other extra args are appended to the profile.
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <unistd.h>

int manta_main(int argc, char** argv);
extern "C" {
int manta_step(double n);
double manta_dispatches();
void manta_finish();
void manta_key(const char* function);
double manta_frame_update();
uint8_t* manta_frame_rgba();
int manta_frame_width();
int manta_frame_height();
int manta_audio_read(int16_t* dst, int frames);
int manta_save_flash(const char* path);
}

static void ppm(const std::string& name) {
  const int w = manta_frame_width(), h = manta_frame_height();
  const uint8_t* p = manta_frame_rgba();
  if (!p || w <= 0) { std::printf("%s: no frame\n", name.c_str()); return; }
  std::ofstream f(name + ".ppm", std::ios::binary);
  f << "P6\n" << w << ' ' << h << "\n255\n";
  for (int i = 0; i < w * h; ++i) f.write(reinterpret_cast<const char*>(p + i * 4), 3);
  std::printf("[%.0fM] wrote %s.ppm\n", manta_dispatches() / 1e6, name.c_str());
}

int main(int argc, char** argv) {
  if (argc < 3) { std::fprintf(stderr, "usage: %s ASSETDIR/manta SCRIPT [extra args]\n", argv[0]); return 2; }
  const std::string dir = argv[1];
  std::vector<std::string> args{"manta"};
  std::ifstream in(dir + "/args.txt");
  for (std::string a; std::getline(in, a);) if (!a.empty()) args.push_back(a);
  bool cold = false;
  for (int i = 3; i < argc; ++i) { if (!std::strcmp(argv[i], "--cold")) cold = true; else args.push_back(argv[i]); }
  if (cold) {
    for (size_t i = 0; i < args.size(); ++i) if (args[i] == "--load-state") { args.erase(args.begin() + i, args.begin() + i + 2); break; }
    std::erase(args, std::string("--load-state-allow-extra-options"));
    args.push_back("--native-cold-boot");
  }
  struct Step { double at; std::string what, arg; };
  std::vector<Step> steps;
  std::ifstream sc(argv[2]);
  for (std::string l; std::getline(sc, l);) {
    if (l.empty() || l[0] == '#') continue;
    std::istringstream ls(l); Step s; ls >> s.at >> s.what; std::getline(ls, s.arg); if (!s.arg.empty() && s.arg[0] == ' ') s.arg.erase(0, 1);
    steps.push_back(s);
  }
  const std::string cwd = getcwd(nullptr, 0);
  if (chdir((dir + "/root").c_str()) != 0) { std::perror("chdir"); return 2; }
  std::vector<char*> av; for (auto& s : args) av.push_back(s.data()); av.push_back(nullptr);
  if (int rc = manta_main(int(args.size()), av.data())) { std::printf("start rc=%d\n", rc); return 1; }
  const double d0 = manta_dispatches();
  int16_t audio[9600 * 2]; size_t audioFrames = 0;
  auto t0 = std::chrono::steady_clock::now();
  int r = 0;
  for (auto& s : steps) {
    while (r == 0 && manta_dispatches() - d0 < s.at * 1e6) { r = manta_step(500000); audioFrames += manta_audio_read(audio, 9600); manta_frame_update(); }
    if (r) { std::printf("[%.0fM] machine stopped\n", (manta_dispatches() - d0) / 1e6); break; }
    if (s.what == "key") { if (chdir((dir + "/root").c_str()) == 0) manta_key(s.arg.c_str()); std::printf("[%.0fM] key %s\n", (manta_dispatches() - d0) / 1e6, s.arg.c_str()); }
    else if (s.what == "shot") { manta_frame_update(); if (chdir(cwd.c_str()) == 0) ppm(s.arg); }
    else if (s.what == "flash") { const std::string path = s.arg[0] == '/' ? s.arg : cwd + "/" + s.arg; std::printf("[%.0fM] flash overlay %s: %d sectors\n", (manta_dispatches() - d0) / 1e6, path.c_str(), manta_save_flash(path.c_str())); }
    else if (s.what == "end") { if (chdir((dir + "/root").c_str()) == 0) manta_finish(); break; }
  }
  double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  std::printf("ran %.0f M in %.1f s, audio frames %zu, rc %d\n", (manta_dispatches() - d0) / 1e6, sec, audioFrames, r);
  return r;
}
