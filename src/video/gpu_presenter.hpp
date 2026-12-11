#pragma once
// Hardware-accelerated OpenGL/GLX presenter for GopPreviewFrame.
// Loads libGL.so.1 dynamically at runtime so no extra build-time -dev packages
// or link dependencies are required; falls back cleanly to software X11 if unavailable.
#include "video/gop_preview.hpp"
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <vector>

namespace manta {

class GpuPresenter {
public:
  ~GpuPresenter() { shutdown(); }

  bool active() const { return active_; }

  bool init(Display* d, int screen, Window root, const std::string& title, unsigned cw, unsigned ch,
            Window& outWin, int& outDepth) {
    if (std::getenv("MANTA_NO_GPU")) return false;
    lib_ = dlopen("libGL.so.1", RTLD_LAZY | RTLD_LOCAL | RTLD_NODELETE);
    if (!lib_) return false;
    if (!loadSymbols()) { shutdown(); return false; }

    int attrs[] = {
      0x0004 /*GLX_RGBA*/,
      0x0005 /*GLX_DOUBLEBUFFER*/,
      0x0008 /*GLX_RED_SIZE*/, 8,
      0x0009 /*GLX_GREEN_SIZE*/, 8,
      0x000a /*GLX_BLUE_SIZE*/, 8,
      0 /*None*/
    };
    XVisualInfo* vi = glXChooseVisual_(d, screen, attrs);
    if (!vi) { shutdown(); return false; }

    cmap_ = XCreateColormap(d, root, vi->visual, AllocNone);
    XSetWindowAttributes swa{};
    swa.colormap = cmap_;
    swa.background_pixel = BlackPixel(d, screen);
    swa.event_mask = ExposureMask | KeyPressMask | KeyReleaseMask | StructureNotifyMask |
                     FocusChangeMask | EnterWindowMask | LeaveWindowMask | ButtonPressMask;
    Window w = XCreateWindow(d, root, 0, 0, cw, ch, 0, vi->depth, InputOutput, vi->visual,
                             CWColormap | CWBackPixel | CWEventMask, &swa);
    outDepth = vi->depth;
    XFree(vi);
    if (!w) { shutdown(); return false; }

    // Need visual again for glXCreateContext; re-query matching visual cleanly.
    vi = glXChooseVisual_(d, screen, attrs);
    if (!vi) { XDestroyWindow(d, w); shutdown(); return false; }
    ctx_ = glXCreateContext_(d, vi, nullptr, True);
    XFree(vi);
    if (!ctx_) { XDestroyWindow(d, w); shutdown(); return false; }

    d_ = d;
    w_ = w;
    outWin = w;
    if (!glXMakeCurrent_(d_, w_, ctx_)) { shutdown(); return false; }

    if (!initShaders()) { shutdown(); return false; }

    XStoreName(d_, w_, title.c_str());
    width_ = cw;
    height_ = ch;
    active_ = true;
    std::printf("[gpu] OpenGL hardware presenter active (GL_VENDOR=%s, GL_RENDERER=%s)\n",
                glGetString_ ? reinterpret_cast<const char*>(glGetString_(0x1F00 /*GL_VENDOR*/)) : "?",
                glGetString_ ? reinterpret_cast<const char*>(glGetString_(0x1F01 /*GL_RENDERER*/)) : "?");
    std::fflush(stdout);
    return true;
  }

  void resize(unsigned cw, unsigned ch) {
    width_ = std::max(64u, cw);
    height_ = std::max(48u, ch);
  }

  void present(const GopPreviewFrame& f, unsigned cw, unsigned ch) {
    if (!active_ || !f.width || !f.height) return;
    render(f, cw, ch);
    glXSwapBuffers_(d_, w_);
  }

  void readback(const GopPreviewFrame& f, std::vector<uint32_t>& out, unsigned w, unsigned h) {
    if (!active_) return;
    render(f, w, h);
    std::vector<uint32_t> tmp(size_t(w) * h);
    glPixelStorei_(0x0D05 /*GL_PACK_ALIGNMENT*/, 4);
    glReadPixels_(0, 0, int(w), int(h), 0x80E1 /*GL_BGRA*/, 0x1401 /*GL_UNSIGNED_BYTE*/, tmp.data());
    out.resize(size_t(w) * h);
    for (unsigned y = 0; y < h; ++y) {
      std::memcpy(&out[size_t(y) * w], &tmp[size_t(h - 1 - y) * w], size_t(w) * 4);
    }
  }

private:
  void render(const GopPreviewFrame& f, unsigned cw, unsigned ch) {
    if (!f.width || !f.height) return;
    width_ = cw;
    height_ = ch;
    glXMakeCurrent_(d_, w_, ctx_);

    if (f.sequence != uploadedSeq_ || f.width != texW_ || f.height != texH_) {
      uploadFrame(f);
    }

    glViewport_(0, 0, int(width_), int(height_));
    glClearColor_(20.0f / 255.0f, 20.0f / 255.0f, 20.0f / 255.0f, 1.0f);
    glClear_(0x00004000 /*GL_COLOR_BUFFER_BIT*/);

    const double s = std::min(double(width_) / f.width, double(height_) / f.height);
    const int dw = int(std::max(1u, std::min(width_, unsigned(f.width * s))));
    const int dh = int(std::max(1u, std::min(height_, unsigned(f.height * s))));
    const int ox = (int(width_) - dw) / 2;
    const int oy = (int(height_) - dh) / 2;

    glViewport_(ox, oy, dw, dh);
    glUseProgram_(prog_);

    glActiveTexture_(0x84C0 /*GL_TEXTURE0*/);
    glBindTexture_(0x0DE1 /*GL_TEXTURE_2D*/, gopTex_);
    glUniform1i_(uGop_, 0);

    glActiveTexture_(0x84C1 /*GL_TEXTURE1*/);
    glBindTexture_(0x0DE1 /*GL_TEXTURE_2D*/, covTex_);
    glUniform1i_(uCov_, 1);

    glActiveTexture_(0x84C2 /*GL_TEXTURE2*/);
    glBindTexture_(0x0DE1 /*GL_TEXTURE_2D*/, planeTex_);
    glUniform1i_(uPlane_, 2);

    glActiveTexture_(0x84C3 /*GL_TEXTURE3*/);
    glBindTexture_(0x0DE1 /*GL_TEXTURE_2D*/, yuvTex_);
    glUniform1i_(uYuv_, 3);

    glUniform1i_(uHasPlane_, hasPlaneTex_ ? 1 : 0);
    glUniform1i_(uHasYuv_, hasYuvTex_ ? 1 : 0);
    glUniform1f_(uYuvWidth_, float(yuvW_));
    glUniform1i_(uPlaneActive_, f.planeActive ? 1 : 0);
    glUniform3f_(uPlaneRgb_,
                 ((f.planeRgb >> 16) & 0xff) / 255.0f,
                 ((f.planeRgb >> 8) & 0xff) / 255.0f,
                 (f.planeRgb & 0xff) / 255.0f);
    glUniform2f_(uGuestSize_, float(f.width), float(f.height));

    // Fullscreen triangle strip with UV flipped vertically (guest row 0 is top).
    glBegin_(0x0005 /*GL_TRIANGLE_STRIP*/);
    glTexCoord2f_(0.0f, 1.0f); glVertex2f_(-1.0f, -1.0f);
    glTexCoord2f_(1.0f, 1.0f); glVertex2f_( 1.0f, -1.0f);
    glTexCoord2f_(0.0f, 0.0f); glVertex2f_(-1.0f,  1.0f);
    glTexCoord2f_(1.0f, 0.0f); glVertex2f_( 1.0f,  1.0f);
    glEnd_();

    glUseProgram_(0);
  }

public:
  void shutdown() {
    if (d_ && ctx_) {
      glXMakeCurrent_(d_, None, nullptr);
      if (prog_ && glDeleteProgram_) glDeleteProgram_(prog_);
      if (gopTex_ && glDeleteTextures_) {
        uint32_t ts[4] = {gopTex_, covTex_, planeTex_, yuvTex_};
        glDeleteTextures_(4, ts);
      }
      if (glXDestroyContext_) glXDestroyContext_(d_, ctx_);
    }
    if (d_ && cmap_) XFreeColormap(d_, cmap_);
    d_ = nullptr; w_ = 0; ctx_ = nullptr; cmap_ = 0; lib_ = nullptr;
    prog_ = 0; gopTex_ = covTex_ = planeTex_ = yuvTex_ = 0;
    active_ = false;
  }

private:
  using GLXContext = void*;
  using GLenum = unsigned int;
  using GLuint = unsigned int;
  using GLint = int;
  using GLsizei = int;
  using GLfloat = float;
  using GLchar = char;

  void* lib_ = nullptr;
  Display* d_ = nullptr;
  Window w_ = 0;
  GLXContext ctx_ = nullptr;
  Colormap cmap_ = 0;
  unsigned width_ = 0, height_ = 0;
  unsigned texW_ = 0, texH_ = 0, yuvW_ = 0;
  uint64_t uploadedSeq_ = 0;
  bool hasPlaneTex_ = false;
  bool hasYuvTex_ = false;
  bool active_ = false;

  GLuint prog_ = 0, gopTex_ = 0, covTex_ = 0, planeTex_ = 0, yuvTex_ = 0;
  GLint uGop_ = -1, uCov_ = -1, uPlane_ = -1, uYuv_ = -1;
  GLint uHasPlane_ = -1, uHasYuv_ = -1, uYuvWidth_ = -1, uPlaneActive_ = -1, uPlaneRgb_ = -1, uGuestSize_ = -1;

  // Function pointers
  XVisualInfo* (*glXChooseVisual_)(Display*, int, int*) = nullptr;
  GLXContext (*glXCreateContext_)(Display*, XVisualInfo*, GLXContext, Bool) = nullptr;
  void (*glXDestroyContext_)(Display*, GLXContext) = nullptr;
  Bool (*glXMakeCurrent_)(Display*, unsigned long, GLXContext) = nullptr;
  void (*glXSwapBuffers_)(Display*, unsigned long) = nullptr;
  void* (*glXGetProcAddressARB_)(const unsigned char*) = nullptr;

  const unsigned char* (*glGetString_)(GLenum) = nullptr;
  void (*glViewport_)(GLint, GLint, GLsizei, GLsizei) = nullptr;
  void (*glClearColor_)(GLfloat, GLfloat, GLfloat, GLfloat) = nullptr;
  void (*glClear_)(GLenum) = nullptr;
  void (*glGenTextures_)(GLsizei, GLuint*) = nullptr;
  void (*glDeleteTextures_)(GLsizei, const GLuint*) = nullptr;
  void (*glBindTexture_)(GLenum, GLuint) = nullptr;
  void (*glTexParameteri_)(GLenum, GLenum, GLint) = nullptr;
  void (*glTexImage2D_)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void*) = nullptr;
  void (*glPixelStorei_)(GLenum, GLint) = nullptr;
  void (*glReadPixels_)(GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void*) = nullptr;
  void (*glBegin_)(GLenum) = nullptr;
  void (*glEnd_)() = nullptr;
  void (*glTexCoord2f_)(GLfloat, GLfloat) = nullptr;
  void (*glVertex2f_)(GLfloat, GLfloat) = nullptr;

  void (*glActiveTexture_)(GLenum) = nullptr;
  GLuint (*glCreateShader_)(GLenum) = nullptr;
  void (*glShaderSource_)(GLuint, GLsizei, const GLchar**, const GLint*) = nullptr;
  void (*glCompileShader_)(GLuint) = nullptr;
  void (*glGetShaderiv_)(GLuint, GLenum, GLint*) = nullptr;
  GLuint (*glCreateProgram_)() = nullptr;
  void (*glAttachShader_)(GLuint, GLuint) = nullptr;
  void (*glLinkProgram_)(GLuint) = nullptr;
  void (*glGetProgramiv_)(GLuint, GLenum, GLint*) = nullptr;
  void (*glDeleteShader_)(GLuint) = nullptr;
  void (*glDeleteProgram_)(GLuint) = nullptr;
  void (*glUseProgram_)(GLuint) = nullptr;
  GLint (*glGetUniformLocation_)(GLuint, const GLchar*) = nullptr;
  void (*glUniform1i_)(GLint, GLint) = nullptr;
  void (*glUniform1f_)(GLint, GLfloat) = nullptr;
  void (*glUniform2f_)(GLint, GLfloat, GLfloat) = nullptr;
  void (*glUniform3f_)(GLint, GLfloat, GLfloat, GLfloat) = nullptr;

  template <typename T>
  bool sym(T& out, const char* name) {
    void* p = dlsym(lib_, name);
    if (!p && glXGetProcAddressARB_) p = glXGetProcAddressARB_(reinterpret_cast<const unsigned char*>(name));
    out = reinterpret_cast<T>(p);
    return out != nullptr;
  }

  bool loadSymbols() {
    if (!sym(glXChooseVisual_, "glXChooseVisual") ||
        !sym(glXCreateContext_, "glXCreateContext") ||
        !sym(glXDestroyContext_, "glXDestroyContext") ||
        !sym(glXMakeCurrent_, "glXMakeCurrent") ||
        !sym(glXSwapBuffers_, "glXSwapBuffers") ||
        !sym(glXGetProcAddressARB_, "glXGetProcAddressARB")) return false;
    return sym(glGetString_, "glGetString") &&
           sym(glViewport_, "glViewport") &&
           sym(glClearColor_, "glClearColor") &&
           sym(glClear_, "glClear") &&
           sym(glGenTextures_, "glGenTextures") &&
           sym(glDeleteTextures_, "glDeleteTextures") &&
           sym(glBindTexture_, "glBindTexture") &&
           sym(glTexParameteri_, "glTexParameteri") &&
           sym(glTexImage2D_, "glTexImage2D") &&
           sym(glPixelStorei_, "glPixelStorei") &&
           sym(glReadPixels_, "glReadPixels") &&
           sym(glBegin_, "glBegin") &&
           sym(glEnd_, "glEnd") &&
           sym(glTexCoord2f_, "glTexCoord2f") &&
           sym(glVertex2f_, "glVertex2f") &&
           sym(glActiveTexture_, "glActiveTexture") &&
           sym(glCreateShader_, "glCreateShader") &&
           sym(glShaderSource_, "glShaderSource") &&
           sym(glCompileShader_, "glCompileShader") &&
           sym(glGetShaderiv_, "glGetShaderiv") &&
           sym(glCreateProgram_, "glCreateProgram") &&
           sym(glAttachShader_, "glAttachShader") &&
           sym(glLinkProgram_, "glLinkProgram") &&
           sym(glGetProgramiv_, "glGetProgramiv") &&
           sym(glDeleteShader_, "glDeleteShader") &&
           sym(glDeleteProgram_, "glDeleteProgram") &&
           sym(glUseProgram_, "glUseProgram") &&
           sym(glGetUniformLocation_, "glGetUniformLocation") &&
           sym(glUniform1i_, "glUniform1i") &&
           sym(glUniform1f_, "glUniform1f") &&
           sym(glUniform2f_, "glUniform2f") &&
           sym(glUniform3f_, "glUniform3f");
  }

  GLuint compileShader(GLenum type, const char* src) {
    GLuint s = glCreateShader_(type);
    glShaderSource_(s, 1, &src, nullptr);
    glCompileShader_(s);
    GLint ok = 0;
    glGetShaderiv_(s, 0x8B81 /*GL_COMPILE_STATUS*/, &ok);
    if (!ok) { glDeleteShader_(s); return 0; }
    return s;
  }

  bool initShaders() {
    static const char* vsSrc =
      "#version 120\n"
      "varying vec2 v_uv;\n"
      "void main() {\n"
      "  v_uv = gl_MultiTexCoord0.xy;\n"
      "  gl_Position = gl_Vertex;\n"
      "}\n";
    static const char* fsSrc =
      "#version 120\n"
      "uniform sampler2D u_gop;\n"
      "uniform sampler2D u_cov;\n"
      "uniform sampler2D u_plane;\n"
      "uniform sampler2D u_yuv;\n"
      "uniform int u_hasPlane;\n"
      "uniform int u_hasYuv;\n"
      "uniform float u_yuvWidth;\n"
      "uniform int u_planeActive;\n"
      "uniform vec3 u_planeRgb;\n"
      "uniform vec2 u_guestSize;\n"
      "varying vec2 v_uv;\n"
      "void main() {\n"
      "  float cov = texture2D(u_cov, v_uv).r;\n"
      "  if (cov > 0.001) {\n"
      "    gl_FragColor = vec4(texture2D(u_gop, v_uv).rgb, 1.0);\n"
      "    return;\n"
      "  }\n"
      "  if (u_hasPlane != 0) {\n"
      "    gl_FragColor = vec4(texture2D(u_plane, v_uv).rgb, 1.0);\n"
      "    return;\n"
      "  }\n"
      "  if (u_hasYuv != 0) {\n"
      "    vec4 yuv = texture2D(u_yuv, v_uv);\n"
      "    float px = floor(v_uv.x * u_yuvWidth);\n"
      "    float Y = (mod(px, 2.0) < 0.5) ? yuv.r : yuv.b;\n"
      "    float U = yuv.g - 0.5;\n"
      "    float V = yuv.a - 0.5;\n"
      "    vec3 rgb = vec3(Y + 1.402 * V, Y - 0.344136 * U - 0.714136 * V, Y + 1.772 * U);\n"
      "    gl_FragColor = vec4(clamp(rgb, 0.0, 1.0), 1.0);\n"
      "    return;\n"
      "  }\n"
      "  if (u_planeActive != 0) {\n"
      "    gl_FragColor = vec4(u_planeRgb, 1.0);\n"
      "    return;\n"
      "  }\n"
      "  vec2 px = floor(v_uv * u_guestSize);\n"
      "  float chk = mod(floor(px.x / 16.0) + floor(px.y / 16.0), 2.0);\n"
      "  float c = chk > 0.5 ? (80.0 / 255.0) : (56.0 / 255.0);\n"
      "  gl_FragColor = vec4(c, c, c, 1.0);\n"
      "}\n";

    GLuint vs = compileShader(0x8B31 /*GL_VERTEX_SHADER*/, vsSrc);
    GLuint fs = compileShader(0x8B30 /*GL_FRAGMENT_SHADER*/, fsSrc);
    if (!vs || !fs) {
      if (vs) glDeleteShader_(vs);
      if (fs) glDeleteShader_(fs);
      return false;
    }
    prog_ = glCreateProgram_();
    glAttachShader_(prog_, vs);
    glAttachShader_(prog_, fs);
    glLinkProgram_(prog_);
    glDeleteShader_(vs);
    glDeleteShader_(fs);
    GLint ok = 0;
    glGetProgramiv_(prog_, 0x8B82 /*GL_LINK_STATUS*/, &ok);
    if (!ok) { glDeleteProgram_(prog_); prog_ = 0; return false; }

    uGop_ = glGetUniformLocation_(prog_, "u_gop");
    uCov_ = glGetUniformLocation_(prog_, "u_cov");
    uPlane_ = glGetUniformLocation_(prog_, "u_plane");
    uYuv_ = glGetUniformLocation_(prog_, "u_yuv");
    uHasPlane_ = glGetUniformLocation_(prog_, "u_hasPlane");
    uHasYuv_ = glGetUniformLocation_(prog_, "u_hasYuv");
    uYuvWidth_ = glGetUniformLocation_(prog_, "u_yuvWidth");
    uPlaneActive_ = glGetUniformLocation_(prog_, "u_planeActive");
    uPlaneRgb_ = glGetUniformLocation_(prog_, "u_planeRgb");
    uGuestSize_ = glGetUniformLocation_(prog_, "u_guestSize");

    GLuint ts[4] = {0, 0, 0, 0};
    glGenTextures_(4, ts);
    gopTex_ = ts[0]; covTex_ = ts[1]; planeTex_ = ts[2]; yuvTex_ = ts[3];
    for (GLuint t : ts) {
      glBindTexture_(0x0DE1, t);
      glTexParameteri_(0x0DE1, 0x2801 /*GL_TEXTURE_MIN_FILTER*/, 0x2600 /*GL_NEAREST*/);
      glTexParameteri_(0x0DE1, 0x2800 /*GL_TEXTURE_MAG_FILTER*/, 0x2600 /*GL_NEAREST*/);
      glTexParameteri_(0x0DE1, 0x2802 /*GL_TEXTURE_WRAP_S*/, 0x812F /*GL_CLAMP_TO_EDGE*/);
      glTexParameteri_(0x0DE1, 0x2803 /*GL_TEXTURE_WRAP_T*/, 0x812F /*GL_CLAMP_TO_EDGE*/);
    }
    return true;
  }

  void uploadFrame(const GopPreviewFrame& f) {
    texW_ = f.width;
    texH_ = f.height;
    uploadedSeq_ = f.sequence;
    glPixelStorei_(0x0CF5 /*GL_UNPACK_ALIGNMENT*/, 1);
    glBindTexture_(0x0DE1, gopTex_);
    glTexImage2D_(0x0DE1, 0, 0x1908 /*GL_RGBA*/, int(f.width), int(f.height), 0,
                  0x80E1 /*GL_BGRA*/, 0x1401 /*GL_UNSIGNED_BYTE*/, f.bgra.data());

    glBindTexture_(0x0DE1, covTex_);
    glTexImage2D_(0x0DE1, 0, 0x1909 /*GL_LUMINANCE*/, int(f.width), int(f.height), 0,
                  0x1909 /*GL_LUMINANCE*/, 0x1401 /*GL_UNSIGNED_BYTE*/, f.covered.data());

    hasPlaneTex_ = !f.planeBgra.empty() && f.planeBgra.size() == size_t(f.width) * f.height;
    if (hasPlaneTex_) {
      glBindTexture_(0x0DE1, planeTex_);
      glTexImage2D_(0x0DE1, 0, 0x1908 /*GL_RGBA*/, int(f.width), int(f.height), 0,
                    0x80E1 /*GL_BGRA*/, 0x1401 /*GL_UNSIGNED_BYTE*/, f.planeBgra.data());
    }

    hasYuvTex_ = !hasPlaneTex_ && !f.planeYuv422.empty() && f.planeYuvW >= 2 && f.planeYuvH >= 1 &&
                 f.planeYuv422.size() == size_t(f.planeYuvW) * f.planeYuvH * 2;
    if (hasYuvTex_) {
      yuvW_ = f.planeYuvW;
      glBindTexture_(0x0DE1, yuvTex_);
      glTexImage2D_(0x0DE1, 0, 0x1908 /*GL_RGBA*/, int(f.planeYuvW / 2), int(f.planeYuvH), 0,
                    0x1908 /*GL_RGBA*/, 0x1401 /*GL_UNSIGNED_BYTE*/, f.planeYuv422.data());
    }
  }
};

} // namespace manta
