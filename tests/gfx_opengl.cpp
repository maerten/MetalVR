// OpenGL for the smoke test (xr_smoke_gl): clears and stamps the moving checkerboard into
// XR_KHR_opengl_enable swapchains on WineMetalGL.
#include "gfx.h"

#include <cstdio>
#include <cstring>
#include <map>

namespace {

#ifndef GL_RGBA8
#define GL_RGBA8 0x8058
#endif
#ifndef GL_SRGB8_ALPHA8
#define GL_SRGB8_ALPHA8 0x8C43
#endif
#ifndef GL_TEXTURE_2D_ARRAY
#define GL_TEXTURE_2D_ARRAY 0x8C1A
#endif
#ifndef GL_TEXTURE_2D_MULTISAMPLE
#define GL_TEXTURE_2D_MULTISAMPLE 0x9100
#endif
#ifndef GL_TEXTURE_2D_MULTISAMPLE_ARRAY
#define GL_TEXTURE_2D_MULTISAMPLE_ARRAY 0x9102
#endif
#ifndef GL_DRAW_FRAMEBUFFER
#define GL_DRAW_FRAMEBUFFER 0x8CA9
#endif
#ifndef GL_COLOR_ATTACHMENT0
#define GL_COLOR_ATTACHMENT0 0x8CE0
#endif
#ifndef GL_COLOR
#define GL_COLOR 0x1800
#endif
#ifndef GL_FRAMEBUFFER_SRGB
#define GL_FRAMEBUFFER_SRGB 0x8DB9
#endif
#ifndef WGL_CONTEXT_MAJOR_VERSION_ARB
#define WGL_CONTEXT_MAJOR_VERSION_ARB 0x2091
#define WGL_CONTEXT_MINOR_VERSION_ARB 0x2092
#define WGL_CONTEXT_PROFILE_MASK_ARB 0x9126
#define WGL_CONTEXT_CORE_PROFILE_BIT_ARB 0x00000001
#endif

using PFN_wglCreateContextAttribsARB = HGLRC(WINAPI *)(HDC hDC, HGLRC hShareContext, const int *attribList);
using PFN_glGenFramebuffers = void(APIENTRY *)(GLsizei n, GLuint *framebuffers);
using PFN_glDeleteFramebuffers = void(APIENTRY *)(GLsizei n, const GLuint *framebuffers);
using PFN_glBindFramebuffer = void(APIENTRY *)(GLenum target, GLuint framebuffer);
using PFN_glFramebufferTexture2D = void(APIENTRY *)(GLenum target, GLenum attachment, GLenum textarget, GLuint texture,
                                                    GLint level);
using PFN_glFramebufferTextureLayer = void(APIENTRY *)(GLenum target, GLenum attachment, GLuint texture, GLint level,
                                                       GLint layer);
using PFN_glClearBufferfv = void(APIENTRY *)(GLenum buffer, GLint drawbuffer, const GLfloat *value);
using PFN_glCopyImageSubData = void(APIENTRY *)(GLuint srcName, GLenum srcTarget, GLint srcLevel, GLint srcX, GLint srcY,
                                                GLint srcZ, GLuint dstName, GLenum dstTarget, GLint dstLevel,
                                                GLint dstX, GLint dstY, GLint dstZ, GLsizei srcWidth,
                                                GLsizei srcHeight, GLsizei srcDepth);

struct Chain {
  uint32_t width = 0, height = 0, array_size = 1, samples = 1;
  GLenum target = GL_TEXTURE_2D;
  GLenum format = GL_RGBA8;
  std::vector<GLuint> images;
};

class OpenGLGraphics final : public TestGraphics {
public:
  ~OpenGLGraphics() override {
    if (hglrc_) {
      wglMakeCurrent(hdc_, hglrc_);
      if (fbo_ && glDeleteFramebuffers_)
        glDeleteFramebuffers_(1, &fbo_);
      if (pattern_)
        glDeleteTextures(1, &pattern_);
      wglMakeCurrent(nullptr, nullptr);
      wglDeleteContext(hglrc_);
    }
    if (hwnd_ && hdc_)
      ReleaseDC(hwnd_, hdc_);
    if (hwnd_)
      DestroyWindow(hwnd_);
  }

  const char *extensionName() const override { return XR_KHR_OPENGL_ENABLE_EXTENSION_NAME; }

  bool init(XrInstance instance, XrSystemId system, PFN_xrGetInstanceProcAddr get_proc) override {
    PFN_xrGetOpenGLGraphicsRequirementsKHR get_requirements = nullptr;
    if (XR_FAILED(get_proc(instance, "xrGetOpenGLGraphicsRequirementsKHR",
                           reinterpret_cast<PFN_xrVoidFunction *>(&get_requirements))))
      return false;
    XrGraphicsRequirementsOpenGLKHR requirements{XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_KHR};
    if (XR_FAILED(get_requirements(instance, system, &requirements)))
      return false;

    hwnd_ = CreateWindowExA(0, "STATIC", "xr_smoke_gl", WS_OVERLAPPED, 0, 0, 64, 64, nullptr, nullptr, nullptr, nullptr);
    if (!hwnd_)
      return false;
    hdc_ = GetDC(hwnd_);
    if (!hdc_)
      return false;

    PIXELFORMATDESCRIPTOR pfd{};
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cDepthBits = 24;
    pfd.iLayerType = PFD_MAIN_PLANE;
    const int pf = ChoosePixelFormat(hdc_, &pfd);
    if (pf <= 0 || !SetPixelFormat(hdc_, pf, &pfd))
      return false;

    HGLRC temp = wglCreateContext(hdc_);
    if (!temp || !wglMakeCurrent(hdc_, temp))
      return false;
    auto create_attribs = reinterpret_cast<PFN_wglCreateContextAttribsARB>(
        reinterpret_cast<void *>(wglGetProcAddress("wglCreateContextAttribsARB")));
    if (create_attribs) {
      const int attribs[] = {
          WGL_CONTEXT_MAJOR_VERSION_ARB, 4,
          WGL_CONTEXT_MINOR_VERSION_ARB, 3,
          WGL_CONTEXT_PROFILE_MASK_ARB, WGL_CONTEXT_CORE_PROFILE_BIT_ARB,
          0,
      };
      hglrc_ = create_attribs(hdc_, nullptr, attribs);
    }
    if (hglrc_) {
      wglMakeCurrent(hdc_, hglrc_);
      wglDeleteContext(temp);
    } else {
      hglrc_ = temp;
    }

    glGenFramebuffers_ =
        reinterpret_cast<PFN_glGenFramebuffers>(reinterpret_cast<void *>(wglGetProcAddress("glGenFramebuffers")));
    glDeleteFramebuffers_ = reinterpret_cast<PFN_glDeleteFramebuffers>(
        reinterpret_cast<void *>(wglGetProcAddress("glDeleteFramebuffers")));
    glBindFramebuffer_ =
        reinterpret_cast<PFN_glBindFramebuffer>(reinterpret_cast<void *>(wglGetProcAddress("glBindFramebuffer")));
    glFramebufferTexture2D_ = reinterpret_cast<PFN_glFramebufferTexture2D>(
        reinterpret_cast<void *>(wglGetProcAddress("glFramebufferTexture2D")));
    glFramebufferTextureLayer_ = reinterpret_cast<PFN_glFramebufferTextureLayer>(
        reinterpret_cast<void *>(wglGetProcAddress("glFramebufferTextureLayer")));
    glClearBufferfv_ =
        reinterpret_cast<PFN_glClearBufferfv>(reinterpret_cast<void *>(wglGetProcAddress("glClearBufferfv")));
    glCopyImageSubData_ =
        reinterpret_cast<PFN_glCopyImageSubData>(reinterpret_cast<void *>(wglGetProcAddress("glCopyImageSubData")));

    if (!glGenFramebuffers_ || !glDeleteFramebuffers_ || !glBindFramebuffer_ || !glFramebufferTexture2D_ ||
        !glFramebufferTextureLayer_ || !glClearBufferfv_ || !glCopyImageSubData_) {
      std::printf("missing required GL 4.3 entry points\n");
      return false;
    }
    glGenFramebuffers_(1, &fbo_);
    binding_.hDC = hdc_;
    binding_.hGLRC = hglrc_;
    return true;
  }

  const void *binding() const override { return &binding_; }

  int64_t chooseFormat(const std::vector<int64_t> &formats, bool srgb) const override {
    const int64_t wanted = srgb ? GL_SRGB8_ALPHA8 : GL_RGBA8;
    for (int64_t format : formats)
      if (format == wanted)
        return format;
    return 0;
  }

  bool adopt(int id, XrSwapchain swapchain, PFN_xrEnumerateSwapchainImages enumerate, uint32_t width,
             uint32_t height, int64_t format, uint32_t array_size, uint32_t samples) override {
    uint32_t count = 0;
    if (XR_FAILED(enumerate(swapchain, 0, &count, nullptr)) || !count)
      return false;
    std::vector<XrSwapchainImageOpenGLKHR> images(count, {XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_KHR});
    if (XR_FAILED(enumerate(swapchain, count, &count, reinterpret_cast<XrSwapchainImageBaseHeader *>(images.data()))))
      return false;

    Chain chain;
    chain.width = width;
    chain.height = height;
    chain.array_size = array_size;
    chain.samples = samples;
    chain.format = static_cast<GLenum>(format);
    if (array_size > 1)
      chain.target = samples > 1 ? GL_TEXTURE_2D_MULTISAMPLE_ARRAY : GL_TEXTURE_2D_ARRAY;
    else
      chain.target = samples > 1 ? GL_TEXTURE_2D_MULTISAMPLE : GL_TEXTURE_2D;
    for (const auto &img : images)
      chain.images.push_back(img.image);
    chains_[id] = chain;
    return ensurePattern(chain.format);
  }

  void draw(int id, uint32_t image, uint32_t slice, const float color[4], uint32_t frame) override {
    Chain &chain = chains_[id];
    const bool srgb = chain.format == GL_SRGB8_ALPHA8;
    if (srgb)
      glEnable(GL_FRAMEBUFFER_SRGB);
    else
      glDisable(GL_FRAMEBUFFER_SRGB);

    glBindFramebuffer_(GL_DRAW_FRAMEBUFFER, fbo_);
    if (chain.target == GL_TEXTURE_2D_ARRAY || chain.target == GL_TEXTURE_2D_MULTISAMPLE_ARRAY)
      glFramebufferTextureLayer_(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, chain.images[image], 0,
                                 static_cast<GLint>(slice));
    else
      glFramebufferTexture2D_(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, chain.target, chain.images[image], 0);
    glClearBufferfv_(GL_COLOR, 0, color);
    glBindFramebuffer_(GL_DRAW_FRAMEBUFFER, 0);

    if (!pattern_ || chain.samples > 1 || chain.width < kPattern * 2 || chain.height < kPattern * 2)
      return;
    // OpenGL's y=0 is the bottom of the texture, so upper-half sits at 3/4 of height.
    const uint32_t span = chain.width - kPattern;
    const uint32_t x = (frame * 8) % span;
    const uint32_t y = chain.height * 3 / 4 - kPattern / 2;
    glCopyImageSubData_(pattern_, GL_TEXTURE_2D, 0, 0, 0, 0, chain.images[image], chain.target, 0,
                        static_cast<GLint>(x), static_cast<GLint>(y), static_cast<GLint>(slice), kPattern, kPattern, 1);
  }

  void submit() override { glFlush(); }

private:
  static constexpr uint32_t kPattern = 256;

  bool ensurePattern(GLenum format) {
    if (pattern_)
      return true;
    if (format != GL_RGBA8 && format != GL_SRGB8_ALPHA8)
      return true;
    std::vector<uint32_t> pixels(kPattern * kPattern);
    for (uint32_t y = 0; y < kPattern; ++y)
      for (uint32_t x = 0; x < kPattern; ++x)
        pixels[y * kPattern + x] = ((x / 32 + y / 32) & 1) ? 0xffffffffu : 0xff000000u;
    glGenTextures(1, &pattern_);
    glBindTexture(GL_TEXTURE_2D, pattern_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(format), kPattern, kPattern, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                 pixels.data());
    glBindTexture(GL_TEXTURE_2D, 0);
    return glGetError() == GL_NO_ERROR;
  }

  HWND hwnd_ = nullptr;
  HDC hdc_ = nullptr;
  HGLRC hglrc_ = nullptr;
  GLuint fbo_ = 0;
  GLuint pattern_ = 0;
  XrGraphicsBindingOpenGLWin32KHR binding_{XR_TYPE_GRAPHICS_BINDING_OPENGL_WIN32_KHR};
  std::map<int, Chain> chains_;

  PFN_glGenFramebuffers glGenFramebuffers_ = nullptr;
  PFN_glDeleteFramebuffers glDeleteFramebuffers_ = nullptr;
  PFN_glBindFramebuffer glBindFramebuffer_ = nullptr;
  PFN_glFramebufferTexture2D glFramebufferTexture2D_ = nullptr;
  PFN_glFramebufferTextureLayer glFramebufferTextureLayer_ = nullptr;
  PFN_glClearBufferfv glClearBufferfv_ = nullptr;
  PFN_glCopyImageSubData glCopyImageSubData_ = nullptr;
};

} // namespace

TestGraphics *createTestGraphics() { return new OpenGLGraphics(); }
