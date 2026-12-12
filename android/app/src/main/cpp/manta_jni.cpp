// JNI bridge for the Android app: the same step-wise session the browser build exports (native/runtime/native_runner.cpp, MANTA_WEB), called from
// Kotlin (dev.vthreex.manta.engine.MantaNative) instead of a Web Worker. Frames go straight into the SurfaceView's ANativeWindow (the compositor
// scales the 1360x768 panel to the view), sound is pulled as 48 kHz stereo int16 for an AudioTrack.
#include <android/bitmap.h>
#include <android/log.h>
#include <android/native_window_jni.h>
#include <jni.h>
#include <pthread.h>
#include <sched.h>
#include <unistd.h>

#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

int main(int argc, char** argv);   // src/main.cpp: parses the same command line as the desktop/web builds; with MANTA_WEB it hands the machine to webStart()
extern "C" {
int manta_step(double n);
double manta_dispatches();
void manta_key(const char* function);
double manta_frame_update();
uint8_t* manta_frame_rgba();
int manta_frame_width();
int manta_frame_height();
int manta_audio_read(int16_t* dst, int frames);
int manta_audio_rate();
int manta_save_flash(const char* path);
}

namespace {
const char* kTag = "MantaNative";
std::mutex winMu;
ANativeWindow* window = nullptr;
double drawnSeq = -1;
JavaVM* vm = nullptr;
jobject logSink = nullptr;   // global ref to the Kotlin MantaNative object: receives emulator stderr lines (log screen + crash reasons)
jmethodID onLog = nullptr;

// stdout/stderr of the emulator (summary, EXPLORATORY notes, stop reasons) -> logcat + the app's log view
void* pumpLogs(void* arg) {
  int fd = int(intptr_t(arg));
  JNIEnv* env = nullptr;
  vm->AttachCurrentThread(&env, nullptr);
  std::string line;
  char buf[1024];
  for (;;) {
    ssize_t n = read(fd, buf, sizeof buf);
    if (n <= 0) break;
    for (ssize_t i = 0; i < n; ++i) {
      if (buf[i] != '\n') { line += buf[i]; if (line.size() < 4000) continue; }
      __android_log_write(ANDROID_LOG_INFO, kTag, line.c_str());
      if (logSink && onLog) {
        jstring s = env->NewStringUTF(line.c_str());
        if (s) { env->CallVoidMethod(logSink, onLog, s); env->DeleteLocalRef(s); }
        if (env->ExceptionCheck()) env->ExceptionClear();
      }
      line.clear();
    }
  }
  vm->DetachCurrentThread();
  return nullptr;
}

void redirectOutput() {
  static bool done = false;
  if (done) return;
  done = true;
  int p[2];
  if (pipe(p) != 0) return;
  setvbuf(stdout, nullptr, _IOLBF, 0);
  setvbuf(stderr, nullptr, _IONBF, 0);
  dup2(p[1], 1);
  dup2(p[1], 2);
  pthread_t t;
  pthread_create(&t, nullptr, pumpLogs, reinterpret_cast<void*>(intptr_t(p[0])));
  pthread_detach(t);
}

// Copies the composed RGBA frame into the window (caller holds winMu).
void blit() {
  if (!window) return;
  const int w = manta_frame_width(), h = manta_frame_height();
  const uint8_t* src = manta_frame_rgba();
  if (w <= 0 || h <= 0 || !src) return;
  if (ANativeWindow_getWidth(window) != w || ANativeWindow_getHeight(window) != h || ANativeWindow_getFormat(window) != AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM)
    ANativeWindow_setBuffersGeometry(window, w, h, AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM);
  ANativeWindow_Buffer b;
  if (ANativeWindow_lock(window, &b, nullptr) != 0) return;
  if (b.width == w && b.height == h) {
    auto* dst = static_cast<uint8_t*>(b.bits);
    for (int y = 0; y < h; ++y) std::memcpy(dst + size_t(y) * b.stride * 4, src + size_t(y) * w * 4, size_t(w) * 4);
  }
  ANativeWindow_unlockAndPost(window);
}
}  // namespace

extern "C" {
JNIEXPORT jint JNI_OnLoad(JavaVM* v, void*) { vm = v; return JNI_VERSION_1_6; }

#define FN(name) Java_dev_vthreex_manta_engine_MantaNative_##name

JNIEXPORT void JNICALL FN(nativeAttachLog)(JNIEnv* env, jobject self) {
  if (!logSink) {
    logSink = env->NewGlobalRef(self);
    onLog = env->GetMethodID(env->GetObjectClass(self), "onNativeLog", "(Ljava/lang/String;)V");
  }
  redirectOutput();
}

// Starts the machine: cwd = root (the unpacked file tree with the same relative paths as the web build's file system), args = the profile.
// Returns main()'s exit code (0 = the step-wise session is ready).
JNIEXPORT jint JNICALL FN(nativeStart)(JNIEnv* env, jobject, jstring root, jobjectArray args) {
  const char* r = env->GetStringUTFChars(root, nullptr);
  int cd = chdir(r);
  env->ReleaseStringUTFChars(root, r);
  if (cd != 0) return -100;
  const jsize n = env->GetArrayLength(args);
  std::vector<std::string> store;
  store.emplace_back("manta");
  for (jsize i = 0; i < n; ++i) {
    auto s = static_cast<jstring>(env->GetObjectArrayElement(args, i));
    const char* c = env->GetStringUTFChars(s, nullptr);
    store.emplace_back(c);
    env->ReleaseStringUTFChars(s, c);
    env->DeleteLocalRef(s);
  }
  std::vector<char*> argv;
  for (auto& s : store) argv.push_back(s.data());
  argv.push_back(nullptr);
  try {
    return main(int(store.size()), argv.data());
  } catch (const std::exception& e) {
    __android_log_print(ANDROID_LOG_ERROR, kTag, "start failed: %s", e.what());
    return -101;
  } catch (...) {
    return -102;
  }
}

// About n more guest instructions. 0 running, 1 stopped, -1 no session, -2 a C++ exception escaped (reported in the log).
JNIEXPORT jint JNICALL FN(nativeStep)(JNIEnv*, jobject, jdouble n) {
  try {
    return manta_step(n);
  } catch (const std::exception& e) {
    __android_log_print(ANDROID_LOG_ERROR, kTag, "step: %s", e.what());
    std::fprintf(stderr, "NATIVE STOP: %s\n", e.what());
    return -2;
  } catch (...) {
    return -2;
  }
}

JNIEXPORT jdouble JNICALL FN(nativeDispatches)(JNIEnv*, jobject) { return manta_dispatches(); }

JNIEXPORT void JNICALL FN(nativeKey)(JNIEnv* env, jobject, jstring fn) {
  const char* c = env->GetStringUTFChars(fn, nullptr);
  manta_key(c);
  env->ReleaseStringUTFChars(fn, c);
}

// Composes the newest published frame and, if it changed, posts it to the surface. Returns the frame sequence (0 = none yet).
JNIEXPORT jdouble JNICALL FN(nativePresent)(JNIEnv*, jobject) {
  const double seq = manta_frame_update();
  if (seq > 0 && seq != drawnSeq) {
    std::lock_guard<std::mutex> g(winMu);
    if (window) { blit(); drawnSeq = seq; }
  }
  return seq;
}

JNIEXPORT void JNICALL FN(nativeSetSurface)(JNIEnv* env, jobject, jobject surface) {
  std::lock_guard<std::mutex> g(winMu);
  if (window) { ANativeWindow_release(window); window = nullptr; }
  drawnSeq = -1;
  if (surface) {
    window = ANativeWindow_fromSurface(env, surface);
    if (manta_frame_width() > 0) blit();   // show the last frame right away (e.g. after rotation)
  }
}

JNIEXPORT jint JNICALL FN(nativeFrameWidth)(JNIEnv*, jobject) { return manta_frame_width(); }
JNIEXPORT jint JNICALL FN(nativeFrameHeight)(JNIEnv*, jobject) { return manta_frame_height(); }

// Copies the current frame into an ARGB_8888 Bitmap of the same size (screenshots). Returns false if sizes differ or there is no frame.
JNIEXPORT jboolean JNICALL FN(nativeCopyFrame)(JNIEnv* env, jobject, jobject bitmap) {
  AndroidBitmapInfo info;
  if (AndroidBitmap_getInfo(env, bitmap, &info) != 0) return JNI_FALSE;
  const int w = manta_frame_width(), h = manta_frame_height();
  const uint8_t* src = manta_frame_rgba();
  if (!src || int(info.width) != w || int(info.height) != h || info.format != ANDROID_BITMAP_FORMAT_RGBA_8888) return JNI_FALSE;
  void* px = nullptr;
  if (AndroidBitmap_lockPixels(env, bitmap, &px) != 0) return JNI_FALSE;
  for (int y = 0; y < h; ++y) std::memcpy(static_cast<uint8_t*>(px) + size_t(y) * info.stride, src + size_t(y) * w * 4, size_t(w) * 4);
  AndroidBitmap_unlockPixels(env, bitmap);
  return JNI_TRUE;
}

// EXPLORATORY DTV audio: up to buf.length/2 stereo frames; returns frames taken.
JNIEXPORT jint JNICALL FN(nativeAudioRead)(JNIEnv* env, jobject, jshortArray buf) {
  const jsize len = env->GetArrayLength(buf);
  auto* p = static_cast<int16_t*>(env->GetPrimitiveArrayCritical(buf, nullptr));
  if (!p) return 0;
  int n = manta_audio_read(p, len / 2);
  env->ReleasePrimitiveArrayCritical(buf, p, 0);
  return n;
}

JNIEXPORT jint JNICALL FN(nativeAudioRate)(JNIEnv*, jobject) { return manta_audio_rate(); }

JNIEXPORT jint JNICALL FN(nativeSaveFlash)(JNIEnv* env, jobject, jstring path) {
  const char* c = env->GetStringUTFChars(path, nullptr);
  int n = manta_save_flash(c);
  env->ReleaseStringUTFChars(path, c);
  return n;
}

// Pins the calling thread to the given CPUs (bit mask; the fastest cores). Works without root for the app's own threads.
JNIEXPORT jboolean JNICALL FN(nativePinThread)(JNIEnv*, jobject, jlong mask) {
  if (mask == 0) return JNI_FALSE;
  cpu_set_t set;
  CPU_ZERO(&set);
  for (int i = 0; i < 64 && i < CPU_SETSIZE; ++i) if (mask & (jlong(1) << i)) CPU_SET(i, &set);
  return sched_setaffinity(0, sizeof set, &set) == 0 ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jint JNICALL FN(nativeTid)(JNIEnv*, jobject) { return gettid(); }
}
