#include "audio/audio_out.hpp"
#include <algorithm>
#include <atomic>
#include <thread>
#include <type_traits>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <mmsystem.h>
#else
#include <dlfcn.h>
#endif

namespace manta {
namespace {
constexpr size_t kBlockFrames = 1024;   // ~21 ms at 48 kHz
}

#ifdef _WIN32
struct AudioOut::Impl {
  HWAVEOUT dev = nullptr;
  HANDLE event = nullptr;
  std::thread thread;
  std::atomic<bool> quit{false};
  Pull pull;
  static constexpr int kBuffers = 4;
  WAVEHDR hdr[kBuffers]{};
  std::vector<int16_t> data[kBuffers];
  void fill(int i) {
    auto& d = data[i];
    const size_t got = pull ? pull(d.data(), kBlockFrames) : 0;
    std::fill(d.begin() + std::ptrdiff_t(got * 2), d.end(), int16_t(0));
    hdr[i].dwFlags &= ~WHDR_DONE;
    waveOutWrite(dev, &hdr[i], sizeof(WAVEHDR));
  }
  void loop() {
    while (!quit) {
      WaitForSingleObject(event, 100);
      for (int i = 0; i < kBuffers && !quit; ++i) if (hdr[i].dwFlags & WHDR_DONE) fill(i);
    }
  }
};

bool AudioOut::start(Pull pull, unsigned rate, std::string& why) {
  stop();
  auto im = std::make_unique<Impl>();
  im->pull = std::move(pull);
  im->event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  WAVEFORMATEX fmt{};
  fmt.wFormatTag = WAVE_FORMAT_PCM; fmt.nChannels = 2; fmt.nSamplesPerSec = rate; fmt.wBitsPerSample = 16;
  fmt.nBlockAlign = 4; fmt.nAvgBytesPerSec = rate * 4;
  if (waveOutOpen(&im->dev, WAVE_MAPPER, &fmt, DWORD_PTR(im->event), 0, CALLBACK_EVENT) != MMSYSERR_NOERROR) {
    CloseHandle(im->event); why = "waveOutOpen failed (no sound device?)"; return false;
  }
  for (int i = 0; i < Impl::kBuffers; ++i) {
    im->data[i].assign(kBlockFrames * 2, 0);
    im->hdr[i].lpData = reinterpret_cast<LPSTR>(im->data[i].data());
    im->hdr[i].dwBufferLength = DWORD(kBlockFrames * 4);
    waveOutPrepareHeader(im->dev, &im->hdr[i], sizeof(WAVEHDR));
    waveOutWrite(im->dev, &im->hdr[i], sizeof(WAVEHDR));   // start with silence
  }
  Impl* p = im.get();
  im->thread = std::thread([p] { p->loop(); });
  impl_ = std::move(im);
  return true;
}

void AudioOut::stop() {
  if (!impl_) return;
  impl_->quit = true;
  SetEvent(impl_->event);
  if (impl_->thread.joinable()) impl_->thread.join();
  waveOutReset(impl_->dev);
  for (int i = 0; i < Impl::kBuffers; ++i) waveOutUnprepareHeader(impl_->dev, &impl_->hdr[i], sizeof(WAVEHDR));
  waveOutClose(impl_->dev);
  CloseHandle(impl_->event);
  impl_.reset();
}
#else
// ALSA through dlopen: only the handful of entry points needed, with the stable libasound.so.2 ABI.
struct AudioOut::Impl {
  void* lib = nullptr;
  void* pcm = nullptr;
  std::thread thread;
  std::atomic<bool> quit{false};
  Pull pull;
  int (*open)(void**, const char*, int, int) = nullptr;
  int (*setParams)(void*, int, int, unsigned, unsigned, int, unsigned) = nullptr;
  long (*writei)(void*, const void*, unsigned long) = nullptr;
  int (*recover)(void*, int, int) = nullptr;
  int (*drop)(void*) = nullptr;
  int (*close)(void*) = nullptr;
  void loop() {
    std::vector<int16_t> block(kBlockFrames * 2);
    while (!quit) {
      const size_t got = pull ? pull(block.data(), kBlockFrames) : 0;
      std::fill(block.begin() + std::ptrdiff_t(got * 2), block.end(), int16_t(0));
      long r = writei(pcm, block.data(), kBlockFrames);   // blocks: the device paces the loop
      if (r < 0) recover(pcm, int(r), 1);
    }
  }
};

bool AudioOut::start(Pull pull, unsigned rate, std::string& why) {
  stop();
  auto im = std::make_unique<Impl>();
  im->pull = std::move(pull);
  im->lib = dlopen("libasound.so.2", RTLD_NOW | RTLD_LOCAL);
  if (!im->lib) { why = "libasound.so.2 (ALSA) not found"; return false; }
  auto sym = [&](auto& fn, const char* name) { fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(dlsym(im->lib, name)); return fn != nullptr; };
  if (!sym(im->open, "snd_pcm_open") || !sym(im->setParams, "snd_pcm_set_params") || !sym(im->writei, "snd_pcm_writei") ||
      !sym(im->recover, "snd_pcm_recover") || !sym(im->drop, "snd_pcm_drop") || !sym(im->close, "snd_pcm_close")) {
    dlclose(im->lib); why = "libasound.so.2 lacks the PCM functions"; return false;
  }
  constexpr int kPlayback = 0, kFormatS16LE = 2, kAccessRwInterleaved = 3;
  if (im->open(&im->pcm, "default", kPlayback, 0) < 0) { dlclose(im->lib); why = "no ALSA playback device \"default\""; return false; }
  if (im->setParams(im->pcm, kFormatS16LE, kAccessRwInterleaved, 2, rate, 1, 100000) < 0) {
    im->close(im->pcm); dlclose(im->lib); why = "the ALSA device refused 16-bit stereo"; return false;
  }
  Impl* p = im.get();
  im->thread = std::thread([p] { p->loop(); });
  impl_ = std::move(im);
  return true;
}

void AudioOut::stop() {
  if (!impl_) return;
  impl_->quit = true;
  if (impl_->thread.joinable()) impl_->thread.join();
  impl_->drop(impl_->pcm);
  impl_->close(impl_->pcm);
  dlclose(impl_->lib);
  impl_.reset();
}
#endif

AudioOut::AudioOut() = default;
AudioOut::~AudioOut() { stop(); }
}  // namespace manta
