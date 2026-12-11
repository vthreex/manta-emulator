// Linux presenter, X11 back end: the same contract as src/ui/native_window.cpp (Windows), so a desktop Linux build
// gets a real resizable window instead of writing into the console framebuffer. Under Wayland this goes through
// XWayland, which is what DISPLAY points at on a normal desktop session.
//
// It draws exactly what the emulator thread published: guest GOP pixels where they exist, the neutral checker where
// the guest provided none. No UI is invented here. When no X display can be opened the framebuffer presenter takes
// over (native/linux/native_window_linux.cpp), which is what a bare console needs.
#include "native_window_linux.hpp"
#include "ui/native_window.hpp"
#include "video/gpu_presenter.hpp"
#include <X11/XKBlib.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <iostream>
#include <string>
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <thread>
#include <vector>

namespace manta {
namespace {

int onXError(Display* d, XErrorEvent* e) {   // never abort the emulator for a presenter-level X error
  char text[256] = {0};
  XGetErrorText(d, e->error_code, text, sizeof text);
  std::fprintf(stderr, "[window] X error: %s (request %d.%d)\n", text, e->request_code, e->minor_code);
  return 0;
}

constexpr uint32_t kBorder = 0x141414u;   // letterbox / empty-window colour (host chrome, never guest content)
constexpr unsigned kMaxW = 1280, kMaxH = 960;

struct X11 {
  Display* d = nullptr;
  Window w = 0;
  GC gc = nullptr;
  XImage* img = nullptr;
  Atom wmDelete = 0;
  unsigned width = 0, height = 0;
  std::vector<uint32_t> pixels;   // 0xAARRGGBB, one per window pixel
  bool repeat = false;
  bool focused = false;
  bool grabbed = false;   // keyboard grabbed while the pointer is over us and the WM will not focus us
  GpuPresenter gpu;

  ~X11() {
    gpu.shutdown();
    if (img) { img->data = nullptr; XDestroyImage(img); }
    if (gc) XFreeGC(d, gc);
    if (w) XDestroyWindow(d, w);
    if (d) XCloseDisplay(d);
  }

  bool open_(const std::string& title, unsigned cw, unsigned ch) {
    static bool handlerSet = false;
    if (!handlerSet) { XSetErrorHandler(onXError); handlerSet = true; }
    d = XOpenDisplay(nullptr);
    if (!d) return false;
    int screen = DefaultScreen(d);
    Window root = RootWindow(d, screen);
    width = cw; height = ch;
    int glDepth = 0;
    if (!gpu.init(d, screen, root, title, width, height, w, glDepth)) {
      XSetWindowAttributes a{};
      a.background_pixel = BlackPixel(d, screen);
      a.event_mask = ExposureMask | KeyPressMask | KeyReleaseMask | StructureNotifyMask | FocusChangeMask |
                     EnterWindowMask | LeaveWindowMask | ButtonPressMask;
      w = XCreateWindow(d, root, 0, 0, width, height, 0, CopyFromParent, InputOutput, CopyFromParent,
                        CWBackPixel | CWEventMask, &a);
      if (!w) return false;
      XStoreName(d, w, title.c_str());
    }
    wmDelete = XInternAtom(d, "WM_DELETE_WINDOW", False);
    XSetWMProtocols(d, w, &wmDelete, 1);
    // Advertise a normal, focusable toplevel: without WM_HINTS InputHint some compositors (KWin among them) hand
    // keyboard focus elsewhere and the window never sees a key. WM_CLASS also lets the shell group it properly.
    XClassHint cls{};
    cls.res_name = const_cast<char*>("manta");
    cls.res_class = const_cast<char*>("MantaEmulator");
    XSetClassHint(d, w, &cls);
    XWMHints hints{};
    hints.flags = InputHint | StateHint;
    hints.input = True;
    hints.initial_state = NormalState;
    XSetWMHints(d, w, &hints);
    if (!gpu.active()) gc = XCreateGC(d, w, 0, nullptr);
    XMapWindow(d, w);
    // Take keyboard focus explicitly: a mapped window is not focused by itself, and the whole point of this window is
    // to be the TV's remote.
    XRaiseWindow(d, w);
    XFlush(d);
    // Focus is requested through EWMH once MapNotify has arrived: XSetInputFocus on a window that is not viewable
    // yet fails with BadMatch (and would abort through the default X error handler).
    Bool supported = False;
    XkbSetDetectableAutoRepeat(d, True, &supported);   // no synthetic KeyRelease pairs: matches the Windows presenter
    repeat = supported;
    return gpu.active() ? true : makeImage();
  }

  // One XImage matching the window size; recreated only when the geometry changed.
  bool makeImage() {
    if (img) { img->data = nullptr; XDestroyImage(img); img = nullptr; }
    pixels.assign(size_t(width) * height, kBorder);
    std::vector<char> data(size_t(width) * height * 4);
    img = XCreateImage(d, CopyFromParent, uint32_t(DefaultDepth(d, DefaultScreen(d))), ZPixmap, 0, data.data(),
                       width, height, 32, 0);
    if (!img) return false;
    img->data = static_cast<char*>(std::malloc(size_t(img->bytes_per_line) * height));
    if (!img->data) return false;
    return true;
  }

  // Nearest-neighbour fit of the published frame into the window, letterboxed. Uncovered pixels get the checker,
  // exactly as the Windows and framebuffer presenters do.
  void present(const GopPreviewFrame& f) {
    if (!f.width || !f.height) return;
    if (gpu.active()) { gpu.present(f, width, height); return; }
    if (!img) return;
    std::fill(pixels.begin(), pixels.end(), kBorder);
    const double s = std::min(double(width) / f.width, double(height) / f.height);
    const unsigned dw = std::max(1u, std::min(width, unsigned(f.width * s)));
    const unsigned dh = std::max(1u, std::min(height, unsigned(f.height * s)));
    const unsigned ox = (width - dw) / 2, oy = (height - dh) / 2;
    for (unsigned y = 0; y < dh; ++y) {
      const unsigned sy = std::min(f.height - 1, unsigned(uint64_t(y) * f.height / dh));
      uint32_t* row = &pixels[size_t(oy + y) * width + ox];
      for (unsigned x = 0; x < dw; ++x) {
        const unsigned sx = std::min(f.width - 1, unsigned(uint64_t(x) * f.width / dw));
        const size_t i = size_t(sy) * f.width + sx;
        uint32_t px = 0;
        if (f.covered[i]) px = f.bgra[i] & 0xffffffu;
        else if (!f.planeBgra.empty()) px = f.planeBgra[i] & 0xffffffu;
        else if (!f.planeYuv422.empty() && f.planeYuvW >= 2 && f.planeYuvH >= 1) {
          const uint32_t ysx = std::min(f.planeYuvW - 1, unsigned(uint64_t(sx) * f.planeYuvW / f.width));
          const uint32_t ysy = std::min(f.planeYuvH - 1, unsigned(uint64_t(sy) * f.planeYuvH / f.height));
          const uint8_t* qp = f.planeYuv422.data() + (size_t(ysy) * f.planeYuvW + (ysx & ~1u)) * 2;
          const int Y = (ysx & 1) ? qp[2] : qp[0], U = int(qp[1]) - 128, V = int(qp[3]) - 128;
          auto cl = [](int v) { return uint32_t(v < 0 ? 0 : v > 255 ? 255 : v); };
          px = (cl(Y + ((359 * V) >> 8)) << 16) | (cl(Y - ((88 * U + 183 * V) >> 8)) << 8) | cl(Y + ((454 * U) >> 8));
        } else if (f.planeActive) px = f.planeRgb;
        else px = ((((sx >> 4) ^ (sy >> 4)) & 1) ? 0x505050u : 0x383838u);
        row[x] = px;
      }
    }
    // Little-endian 0x00RRGGBB is B,G,R,0 in memory, which is what a 24/32-bit TrueColor X server expects.
    for (unsigned y = 0; y < height; ++y)
      std::memcpy(img->data + size_t(y) * img->bytes_per_line, &pixels[size_t(y) * width], size_t(width) * 4);
    XPutImage(d, w, gc, img, 0, 0, 0, 0, width, height);
    XFlush(d);
  }

  // Ask the window manager to give this window the keyboard (EWMH). Called only on user gestures.
  void activate() {
    Atom active = XInternAtom(d, "_NET_ACTIVE_WINDOW", False);
    XEvent ev{};
    ev.xclient.type = ClientMessage;
    ev.xclient.window = w;
    ev.xclient.message_type = active;
    ev.xclient.format = 32;
    ev.xclient.data.l[0] = 1;   // source indication: application
    ev.xclient.data.l[1] = CurrentTime;
    XSendEvent(d, DefaultRootWindow(d), False, SubstructureRedirectMask | SubstructureNotifyMask, &ev);
    XRaiseWindow(d, w);
    XWindowAttributes a{};
    if (XGetWindowAttributes(d, w, &a) && a.map_state == IsViewable) XSetInputFocus(d, w, RevertToParent, CurrentTime);
    XFlush(d);
  }

  void resize(unsigned cw, unsigned ch) {
    width = std::max(64u, cw); height = std::max(48u, ch);
    if (gpu.active()) { gpu.resize(width, height); return; }
    makeImage();
  }
};

// Where a key goes while the guest's on-screen keyboard is open.
std::string oskFunction(KeySym k, bool shift) {
  switch (k) {
    case XK_Up: return "UP";
    case XK_Down: return "DOWN";
    case XK_Left: return "LEFT";
    case XK_Right: return "RIGHT";
    case XK_BackSpace: return "OSK_BACKSPACE";
    case XK_Page_Up: return "PAGEUP";
    case XK_Page_Down: return "PAGEDOWN";
    case XK_Return: return "OK";
    case XK_KP_Enter:
    case XK_F10: return "OSK_ENTER";   // accept the entered text
    case XK_Escape: return "EXIT";
    case XK_Tab: return "MENU";        // toggles shift on the keyboard
    default: break;
  }
  // Printable characters: X11 already applies the layout and shift state, so no table is needed.
  if (k >= 0x20 && k < 0x7f) { char c = char(k); if (shift && c >= 'a' && c <= 'z') c = char(c - 'a' + 'A'); return std::string("OSK_CHAR:") + c; }
  return {};
}

const char* remoteFunction(KeySym k) {
  switch (k) {
    case XK_m: case XK_M: return "MENU";
    case XK_s: case XK_S: return "SOURCE";
    case XK_Escape: return "EXIT";
    case XK_Return: case XK_KP_Enter: return "OK";
    case XK_Up: return "UP";
    case XK_Down: return "DOWN";
    case XK_Left: return "LEFT";
    case XK_Right: return "RIGHT";
    case XK_p: case XK_P: return "POWER";
    case XK_i: case XK_I: return "INFO";
    case XK_F1: return "SOURCE_AV1";
    case XK_F2: return "SOURCE_SVIDEO";
    case XK_F3: return "SOURCE_YPBPR";
    case XK_F4: return "SOURCE_VGA";
    case XK_F5: return "SOURCE_HDMI1";
    default: return nullptr;
  }
}

int digitFor(KeySym k) {
  if (k >= XK_0 && k <= XK_9) return int(k - XK_0);
  if (k >= XK_KP_0 && k <= XK_KP_9) return int(k - XK_KP_0);
  return -1;
}

// Focus-free remote control. One remote function name per line on a named pipe injects that key into the guest without
// any keyboard focus, window grab or window-manager involvement -- so you can drive the TV while another application
// (a browser, a video) keeps the keyboard. Examples:
//   echo MENU > /tmp/manta-remote-<uid>.fifo
//   echo DOWN >> ...   (one per line, or: printf 'DOWN\nOK\n' > ...)
static std::string remoteFifoPath() {
  if (const char* p = std::getenv("MANTA_REMOTE_FIFO")) return p;
  return "/tmp/manta-remote-" + std::to_string(::getuid()) + ".fifo";
}

static void startRemoteFifo(std::shared_ptr<GopPreviewStore> store) {
  const std::string path = remoteFifoPath();
  ::unlink(path.c_str());
  if (::mkfifo(path.c_str(), 0600) != 0) {
    std::fprintf(stderr, "[window] cannot create the remote pipe %s: %s\n", path.c_str(), std::strerror(errno));
    return;
  }
  std::printf("[window] remote control pipe: %s   (echo MENU > %s)\n", path.c_str(), path.c_str());
  std::fflush(stdout);
  std::thread([store, path] {
    const int fd = ::open(path.c_str(), O_RDWR | O_NONBLOCK);   // read+write: open never blocks, stays open with no writer
    if (fd < 0) return;
    std::string buf;
    std::array<char, 512> tmp{};
    for (;;) {
      const ssize_t n = ::read(fd, tmp.data(), tmp.size());
      if (n > 0) {
        buf.append(tmp.data(), size_t(n));
        for (size_t nl; (nl = buf.find('\n')) != std::string::npos;) {
          std::string line = buf.substr(0, nl);
          buf.erase(0, nl + 1);
          while (!line.empty() && (line.back() == ' ' || line.back() == '\r' || line.back() == '\t')) line.pop_back();
          size_t k = 0;
          while (k < line.size() && (line[k] == ' ' || line[k] == '\t')) ++k;
          line.erase(0, k);
          if (line.empty()) continue;
          store->remote->push(line);
          std::printf("[fifo %s]\n", line.c_str());
          std::fflush(stdout);
        }
      } else {
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
      }
    }
  }).detach();
}

void writeBmp32(const std::string& path, const std::vector<uint32_t>& px, unsigned w, unsigned h) {
  const uint32_t imageBytes = w * h * 4, header = 54;
  std::vector<uint8_t> out(size_t(header) + imageBytes, 0);
  auto put16 = [&](size_t at, uint32_t v) { out[at] = uint8_t(v); out[at + 1] = uint8_t(v >> 8); };
  auto put32 = [&](size_t at, uint32_t v) { put16(at, v & 0xffff); put16(at + 2, v >> 16); };
  out[0] = 'B'; out[1] = 'M'; put32(2, header + imageBytes); put32(10, header); put32(14, 40);
  put32(18, w); put32(22, uint32_t(-int32_t(h))); put16(26, 1); put16(28, 32); put32(34, imageBytes);
  for (size_t i = 0; i < px.size(); ++i) {
    const uint32_t v = 0xff000000u | (px[i] & 0xffffffu);
    out[header + i * 4] = uint8_t(v); out[header + i * 4 + 1] = uint8_t(v >> 8);
    out[header + i * 4 + 2] = uint8_t(v >> 16); out[header + i * 4 + 3] = 0xff;
  }
  std::FILE* f = std::fopen(path.c_str(), "wb");
  if (!f) { std::cerr << "cannot write " << path << "\n"; return; }
  std::fwrite(out.data(), 1, out.size(), f);
  std::fclose(f);
  std::cout << "[capture " << path << " " << w << "x" << h << "]\n" << std::flush;
}

// Sends a KeyPress to this window through the X server, so the injected-key path exercises the real event code
// (used by --window-preview-selftest / tests/window_preview_regression.py).
void injectKey(Display* d, Window w, KeySym sym) {
  KeyCode code = XKeysymToKeycode(d, sym);
  if (!code) return;
  XKeyEvent e{};
  e.type = KeyPress; e.display = d; e.window = w; e.root = DefaultRootWindow(d);
  e.subwindow = None; e.time = CurrentTime; e.x = e.y = 1; e.x_root = e.y_root = 1;
  e.same_screen = True; e.keycode = code; e.state = 0;
  XSendEvent(d, w, True, KeyPressMask, reinterpret_cast<XEvent*>(&e));
  XFlush(d);
}

}  // namespace

void nativeWindow(const std::string& status, bool smoke, std::shared_ptr<GopPreviewStore> store,
                  const PreviewWindowOptions& options) {
  if (smoke) {
    X11 x;
    if (!x.open_("Manta TV - emulator", 640, 480)) {
      std::cerr << "no usable X display and no usable /dev/fb0\n";
      return;
    }
  std::cout << "NATIVE_WINDOW_CREATED; X11 " << x.width << "x" << x.height << "\n" << std::flush;
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    return;
  }

  unsigned cw = 960, ch = 720;
  if (store) if (auto first = store->latest(); first && !first->empty()) {   // open at the guest's aspect ratio
    const double s = std::min({double(kMaxW) / first->width, double(kMaxH) / first->height, 2.0});
    if (s >= 0.25) { cw = unsigned(first->width * s); ch = unsigned(first->height * s); }
  }
  X11 x;
  if (!x.open_(status.empty() ? "Manta TV - emulator" : status.c_str(), cw, ch)) {
    std::cerr << "[window] no X display; using the console framebuffer presenter\n";
    nativeWindowFramebuffer(status, store, options);
    return;
  }
  if (store) startRemoteFifo(store);   // focus-free remote, started with the window
  std::cout << "NATIVE_WINDOW_CREATED; X11 " << x.width << "x" << x.height << " DISPLAY=" << (std::getenv("DISPLAY") ? std::getenv("DISPLAY") : "")
            << "\n" << std::flush;

  std::vector<KeySym> inject;
  for (unsigned vk : options.injectSelftestKeys) {   // virtual-key codes -> the symbols the Windows presenter maps
    switch (vk) {
      case 77: inject.push_back(XK_m); break;      case 83: inject.push_back(XK_s); break;
      case 27: inject.push_back(XK_Escape); break; case 13: inject.push_back(XK_Return); break;
      case 38: inject.push_back(XK_Up); break;     case 40: inject.push_back(XK_Down); break;
      case 37: inject.push_back(XK_Left); break;   case 39: inject.push_back(XK_Right); break;
      case 80: inject.push_back(XK_p); break;      case 73: inject.push_back(XK_i); break;
      case 79: inject.push_back(XK_o); break;      default: break;   // 88 (X) is deliberately unmapped
    }
  }

  uint64_t shown = 0;
  bool shift = false, quit = false, askedOnce = false, mapped = false, pointerInside = false;
  static const bool grabbedByEnv = std::getenv("MANTA_WINDOW_KEYGRAB") != nullptr;
  bool captured = false;
  const auto started = std::chrono::steady_clock::now();
  auto closedAt = std::chrono::steady_clock::time_point{};

  while (!quit) {
    while (XPending(x.d)) {
      XEvent e;
      XNextEvent(x.d, &e);
      if (e.type == ClientMessage) { if (Atom(e.xclient.data.l[0]) == x.wmDelete) quit = true; }
      else if (e.type == ConfigureNotify && (unsigned(e.xconfigure.width) != x.width || unsigned(e.xconfigure.height) != x.height))
        x.resize(unsigned(e.xconfigure.width), unsigned(e.xconfigure.height));
      else if (e.type == Expose) { if (store) if (auto f = store->latest(); f && !f->empty()) x.present(*f); }
      else if (e.type == ButtonPress) { if (!x.focused) { x.activate(); std::cout << "[window] focus requested (clicked)\n" << std::flush; } }
      else if (e.type == MapNotify || e.type == ReparentNotify) mapped = true;
      else if (e.type == FocusIn) { x.focused = true; pointerInside = true; }
      else if (e.type == FocusOut) x.focused = false;
      else if (e.type == EnterNotify) pointerInside = true;
      else if (e.type == LeaveNotify) {
        pointerInside = false;
        if (x.grabbed) { XUngrabKeyboard(x.d, CurrentTime); XFlush(x.d); x.grabbed = false; std::cout << "[window] keyboard released (pointer left)\n" << std::flush; }
      }
      else if (e.type == KeyPress || e.type == KeyRelease) {
        const KeySym sym = XLookupKeysym(&e.xkey, 0);
        const bool press = e.type == KeyPress;
        static const bool keyLog = std::getenv("MANTA_X11_KEYLOG") != nullptr;
        if (keyLog) std::fprintf(stderr, "[rawkey] %s keycode=%u sym=%s\n", press ? "press" : "release", e.xkey.keycode,
                                 XKeysymToString(sym) ? XKeysymToString(sym) : "(none)");
        if (sym == XK_Shift_L || sym == XK_Shift_R) { shift = press; continue; }
        if (!press) continue;                       // act on KeyPress only; auto-repeat arrives as further presses
        if (sym == XK_o || sym == XK_O) continue;   // offscreen inspector toggle is Windows-only for now
        if (!store) continue;
        const bool osk = store->remote->oskActive.load();
        if (!osk && (sym == XK_u || sym == XK_U)) {
          std::cout << "[usb] opening folder picker...\n" << std::flush;
          auto remote = store->remote;
          std::thread([remote]() {
            FILE* p = popen("python3 tools/usb_pick_linux.py", "r");
            if (!p) return;
            char buf[1024]{};
            std::string path;
            if (std::fgets(buf, sizeof buf, p)) {
              path = buf;
              while (!path.empty() && (path.back() == '\n' || path.back() == '\r')) path.pop_back();
            }
            int rc = pclose(p);
            if (rc == 0 && !path.empty()) {
              remote->push("usb-insert=" + path);
              std::cout << "[usb] plugged in: " << path << "\n" << std::flush;
            } else {
              std::cout << "[usb] picker cancelled\n" << std::flush;
            }
          }).detach();
          continue;
        }
        if (!osk && (sym == XK_n || sym == XK_b)) {
          const char* fn = sym == XK_n ? "NET" : "BROWSER";
          store->remote->push(fn); std::cout << "[key " << fn << "]\n" << std::flush;
          continue;
        }
        if (osk) {
          const std::string fn = oskFunction(sym, shift);
          if (!fn.empty()) { store->remote->push(fn); std::cout << "[osk " << fn << "]\n" << std::flush; }
          continue;
        }
        if (const char* fn = remoteFunction(sym)) { store->remote->push(fn); std::cout << "[key " << fn << "]\n" << std::flush; }
        else if (int dg = digitFor(sym); dg >= 0) { char name[] = "DIGIT_0"; name[6] = char('0' + dg); store->remote->push(name); std::cout << "[key " << name << "]\n" << std::flush; }
      }
    }

    // Focus policy: this window NEVER takes the keyboard away from another application. It asks for focus once when
    // it first appears, and again only when you click it. Anything else would fight the window manager and steal
    // keystrokes from whatever you are actually doing -- so the remote also has a focus-free channel (the named pipe
    // below), which is the recommended way to drive the TV while keeping the keyboard.
    if (mapped && !askedOnce) {
      askedOnce = true;
      Window cur = 0; int rev = 0;
      XGetInputFocus(x.d, &cur, &rev);
      if (cur == x.w) std::cout << "[window] keyboard focus confirmed\n" << std::flush;
      else { x.activate(); std::cout << "[window] asked for keyboard focus once (click the window to give it focus; "
                                      "the remote also works through the pipe below)\n" << std::flush; }
    }
    if (grabbedByEnv && x.focused && pointerInside && !x.grabbed) {   // opt-in only: MANTA_WINDOW_KEYGRAB=1
      if (XGrabKeyboard(x.d, x.w, True, GrabModeAsync, GrabModeAsync, CurrentTime) == GrabSuccess) x.grabbed = true;
    }

    for (size_t i = 0; i < inject.size(); ++i) {   // selftest: one key per iteration, so a frame can be published between them
      injectKey(x.d, x.w, inject[i]);
      inject.erase(inject.begin() + long(i));
      break;
    }

    if (store) {
      auto latest = store->latest();
      if (latest && !latest->empty() && latest->sequence != shown) {
        shown = latest->sequence;
        std::cout << "[frame " << shown << " " << latest->width << "x" << latest->height << "]\n" << std::flush;
        x.present(*latest);
      }
      if (store->finished() && !captured) {
        captured = true;
        closedAt = std::chrono::steady_clock::now();
        if (!options.capturePath.empty()) {
          if (x.gpu.active() && latest) x.gpu.readback(*latest, x.pixels, x.width, x.height);
          writeBmp32(options.capturePath, x.pixels, x.width, x.height);
        }
        if (!options.closeAfterFinishMs) quit = true;   // a finished run with no close delay ends the window
      }
      if (closedAt != std::chrono::steady_clock::time_point{} &&
          std::chrono::steady_clock::now() - closedAt >= std::chrono::milliseconds(options.closeAfterFinishMs))
        quit = true;
    } else if (std::chrono::steady_clock::now() - started > std::chrono::seconds(30)) {
      quit = true;   // placeholder window with no store: nothing will ever be published
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  std::cout << "[window closed]\n" << std::flush;
}

}  // namespace manta
