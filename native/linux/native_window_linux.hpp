// Linux presenters. `nativeWindow` (declared in src/ui/native_window.hpp) is the X11 one when a display is
// available; this entry point is the console framebuffer fallback it calls when there is none.
#pragma once
#include "ui/native_window.hpp"
#include <memory>
#include <string>
namespace manta {
void nativeWindowFramebuffer(const std::string& status, std::shared_ptr<GopPreviewStore> store,
                             const PreviewWindowOptions& options);
}
