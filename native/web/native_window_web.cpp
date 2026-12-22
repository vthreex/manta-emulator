// Browser build: there is no native window. The page draws the published GOP preview frames itself (manta_frame_* in native/runtime/native_runner.cpp)
// and sends remote functions with manta_key(); main() hands the machine to webStart() before any window would be created.
#include "ui/native_window.hpp"

namespace manta {
std::wstring pickFirmware() { return L""; }
void nativeWindow(const std::string&, bool, std::shared_ptr<GopPreviewStore>, const PreviewWindowOptions&) {}
}  // namespace manta

// openh264's decoder thread helpers call sem_timedwait, which the single-threaded Emscripten libc lacks.
// The browser build runs the decoder with no worker threads, so a timed wait can only succeed if the
// semaphore is already posted; otherwise it times out at once (nothing else could post it meanwhile).
#include <semaphore.h>
#include <cerrno>
extern "C" int sem_timedwait(sem_t* s, const struct timespec*) {
    if (sem_trywait(s) == 0) return 0;
    errno = ETIMEDOUT;
    return -1;
}
