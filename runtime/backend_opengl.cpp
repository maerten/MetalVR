// The OpenGL backend, for Windows applications under Wine with WineMetalGL (WGL_WMGL_metalvr_interop).
//
// Direct swapchains (single-slice, single-sample, 1-mip RGBA8 / SRGB8_ALPHA8 / RGBA16F) back each GL texture
// directly with a global IOSurface via wglExportTextureIOSurfaceWMGL so the application renders into the shared
// Metal texture with zero copy. Array, multisampled, mipmapped, or other formats render into standard GL storage
// and blit/resolve into per-slice IOSurface share textures on xrReleaseSwapchainImage.
#include "api.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <vector>

namespace metalvr {

namespace {

#ifndef GL_RGB8
#define GL_RGB8 0x8051
#endif
#ifndef GL_RGBA8
#define GL_RGBA8 0x8058
#endif
#ifndef GL_RGB10_A2
#define GL_RGB10_A2 0x8059
#endif
#ifndef GL_RGBA16
#define GL_RGBA16 0x805B
#endif
#ifndef GL_RGBA16F
#define GL_RGBA16F 0x881A
#endif
#ifndef GL_SRGB8
#define GL_SRGB8 0x8C41
#endif
#ifndef GL_SRGB8_ALPHA8
#define GL_SRGB8_ALPHA8 0x8C43
#endif
#ifndef GL_R11F_G11F_B10F
#define GL_R11F_G11F_B10F 0x8C3A
#endif
#ifndef GL_DEPTH_COMPONENT16
#define GL_DEPTH_COMPONENT16 0x81A5
#endif
#ifndef GL_DEPTH_COMPONENT24
#define GL_DEPTH_COMPONENT24 0x81A6
#endif
#ifndef GL_DEPTH24_STENCIL8
#define GL_DEPTH24_STENCIL8 0x88F0
#endif
#ifndef GL_DEPTH_COMPONENT32F
#define GL_DEPTH_COMPONENT32F 0x8CAC
#endif
#ifndef GL_DEPTH32F_STENCIL8
#define GL_DEPTH32F_STENCIL8 0x8CAD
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
#ifndef GL_TEXTURE_BINDING_2D_ARRAY
#define GL_TEXTURE_BINDING_2D_ARRAY 0x8C1D
#endif
#ifndef GL_TEXTURE_BINDING_2D_MULTISAMPLE
#define GL_TEXTURE_BINDING_2D_MULTISAMPLE 0x9104
#endif
#ifndef GL_TEXTURE_BINDING_2D_MULTISAMPLE_ARRAY
#define GL_TEXTURE_BINDING_2D_MULTISAMPLE_ARRAY 0x9105
#endif
#ifndef GL_READ_FRAMEBUFFER
#define GL_READ_FRAMEBUFFER 0x8CA8
#endif
#ifndef GL_DRAW_FRAMEBUFFER
#define GL_DRAW_FRAMEBUFFER 0x8CA9
#endif
#ifndef GL_READ_FRAMEBUFFER_BINDING
#define GL_READ_FRAMEBUFFER_BINDING 0x8CAA
#endif
#ifndef GL_DRAW_FRAMEBUFFER_BINDING
#define GL_DRAW_FRAMEBUFFER_BINDING 0x8CA6
#endif
#ifndef GL_COLOR_ATTACHMENT0
#define GL_COLOR_ATTACHMENT0 0x8CE0
#endif
#ifndef GL_FRAMEBUFFER_SRGB
#define GL_FRAMEBUFFER_SRGB 0x8DB9
#endif

#ifndef WGL_CONTEXT_MAJOR_VERSION_ARB
#define WGL_CONTEXT_MAJOR_VERSION_ARB 0x2091
#define WGL_CONTEXT_MINOR_VERSION_ARB 0x2092
#define WGL_CONTEXT_PROFILE_MASK_ARB 0x9126
#define WGL_CONTEXT_CORE_PROFILE_BIT_ARB 0x00000001
#define WGL_CONTEXT_COMPATIBILITY_PROFILE_BIT_ARB 0x00000002
#endif

using PFN_glTexStorage2D = void(APIENTRY *)(GLenum target, GLsizei levels, GLenum internalformat, GLsizei width,
                                            GLsizei height);
using PFN_glTexStorage3D = void(APIENTRY *)(GLenum target, GLsizei levels, GLenum internalformat, GLsizei width,
                                            GLsizei height, GLsizei depth);
using PFN_glTexStorage2DMultisample = void(APIENTRY *)(GLenum target, GLsizei samples, GLenum internalformat,
                                                       GLsizei width, GLsizei height, GLboolean fixedsamplelocations);
using PFN_glTexStorage3DMultisample = void(APIENTRY *)(GLenum target, GLsizei samples, GLenum internalformat,
                                                       GLsizei width, GLsizei height, GLsizei depth,
                                                       GLboolean fixedsamplelocations);
using PFN_glGenFramebuffers = void(APIENTRY *)(GLsizei n, GLuint *framebuffers);
using PFN_glDeleteFramebuffers = void(APIENTRY *)(GLsizei n, const GLuint *framebuffers);
using PFN_glBindFramebuffer = void(APIENTRY *)(GLenum target, GLuint framebuffer);
using PFN_glFramebufferTexture2D = void(APIENTRY *)(GLenum target, GLenum attachment, GLenum textarget, GLuint texture,
                                                    GLint level);
using PFN_glFramebufferTextureLayer = void(APIENTRY *)(GLenum target, GLenum attachment, GLuint texture, GLint level,
                                                       GLint layer);
using PFN_glBlitFramebuffer = void(APIENTRY *)(GLint srcX0, GLint srcY0, GLint srcX1, GLint srcY1, GLint dstX0,
                                               GLint dstY0, GLint dstX1, GLint dstY1, GLbitfield mask, GLenum filter);

using PFN_wglCreateContextAttribsARB = HGLRC(WINAPI *)(HDC hDC, HGLRC hShareContext, const int *attribList);
using PFN_wglGetExtensionsStringARB = const char *(WINAPI *)(HDC hdc);
using PFN_wglExportTextureIOSurfaceWMGL = UINT(WINAPI *)(UINT texture, UINT internalformat, INT width, INT height);
using PFN_wglMarkFrameWMGL = UINT64(WINAPI *)(void);
using PFN_wglWaitFrameMarkWMGL = BOOL(WINAPI *)(UINT64 mark, UINT timeout_ms);

struct GLProcs {
  PFN_glTexStorage2D tex_storage_2d = nullptr;
  PFN_glTexStorage3D tex_storage_3d = nullptr;
  PFN_glTexStorage2DMultisample tex_storage_2d_ms = nullptr;
  PFN_glTexStorage3DMultisample tex_storage_3d_ms = nullptr;
  PFN_glGenFramebuffers gen_framebuffers = nullptr;
  PFN_glDeleteFramebuffers delete_framebuffers = nullptr;
  PFN_glBindFramebuffer bind_framebuffer = nullptr;
  PFN_glFramebufferTexture2D framebuffer_texture_2d = nullptr;
  PFN_glFramebufferTextureLayer framebuffer_texture_layer = nullptr;
  PFN_glBlitFramebuffer blit_framebuffer = nullptr;

  PFN_wglExportTextureIOSurfaceWMGL export_iosurface = nullptr;
  PFN_wglMarkFrameWMGL mark_frame = nullptr;
  PFN_wglWaitFrameMarkWMGL wait_frame_mark = nullptr;
};

struct GLFormatInfo {
  GLenum gl_format;
  GLenum share_gl;
  uint32_t share_mvr; // MVR_FORMAT_UNKNOWN for depth
  bool direct_ok;
};

// In preference order: direct IOSurface-backed formats first, then indirect formats resolved via FBO blit.
const GLFormatInfo kFormats[] = {
    {GL_SRGB8_ALPHA8, GL_SRGB8_ALPHA8, MVR_FORMAT_RGBA8_SRGB, true},
    {GL_RGBA8, GL_RGBA8, MVR_FORMAT_RGBA8_UNORM, true},
    {GL_RGBA16F, GL_RGBA16F, MVR_FORMAT_RGBA16_FLOAT, true},
    {GL_RGB10_A2, GL_RGBA16F, MVR_FORMAT_RGBA16_FLOAT, false},
    {GL_R11F_G11F_B10F, GL_RGBA16F, MVR_FORMAT_RGBA16_FLOAT, false},
    {GL_RGBA16, GL_RGBA16F, MVR_FORMAT_RGBA16_FLOAT, false},
    {GL_SRGB8, GL_SRGB8_ALPHA8, MVR_FORMAT_RGBA8_SRGB, false},
    {GL_RGB8, GL_RGBA8, MVR_FORMAT_RGBA8_UNORM, false},
    {GL_DEPTH_COMPONENT32F, 0, MVR_FORMAT_UNKNOWN, false},
    {GL_DEPTH24_STENCIL8, 0, MVR_FORMAT_UNKNOWN, false},
    {GL_DEPTH_COMPONENT16, 0, MVR_FORMAT_UNKNOWN, false},
    {GL_DEPTH32F_STENCIL8, 0, MVR_FORMAT_UNKNOWN, false},
    {GL_DEPTH_COMPONENT24, 0, MVR_FORMAT_UNKNOWN, false},
};

const GLFormatInfo *formatInfo(int64_t format) {
  for (const GLFormatInfo &info : kFormats)
    if (static_cast<int64_t>(info.gl_format) == format)
      return &info;
  return nullptr;
}

GLenum bindingQueryForTarget(GLenum target) {
  switch (target) {
  case GL_TEXTURE_2D:
    return GL_TEXTURE_BINDING_2D;
  case GL_TEXTURE_2D_ARRAY:
    return GL_TEXTURE_BINDING_2D_ARRAY;
  case GL_TEXTURE_2D_MULTISAMPLE:
    return GL_TEXTURE_BINDING_2D_MULTISAMPLE;
  case GL_TEXTURE_2D_MULTISAMPLE_ARRAY:
    return GL_TEXTURE_BINDING_2D_MULTISAMPLE_ARRAY;
  default:
    return GL_TEXTURE_BINDING_2D;
  }
}

struct GLState {
  HDC app_dc = nullptr;
  HGLRC app_rc = nullptr;
  HWND dummy_hwnd = nullptr;
  HDC dummy_dc = nullptr;
  DWORD dummy_tid = 0;
  HGLRC worker_rc = nullptr;
  std::recursive_mutex worker_mutex;
  std::atomic<uint64_t> latest_release_mark{0};
  GLProcs procs{};

  ~GLState() {
    if (worker_rc) {
      if (wglGetCurrentContext() == worker_rc)
        wglMakeCurrent(nullptr, nullptr);
      wglDeleteContext(worker_rc);
    }
    if (dummy_hwnd && dummy_dc)
      ReleaseDC(dummy_hwnd, dummy_dc);
    if (dummy_hwnd) {
      if (GetCurrentThreadId() == dummy_tid)
        DestroyWindow(dummy_hwnd);
      else
        SendNotifyMessageA(dummy_hwnd, WM_CLOSE, 0, 0);
    }
  }
};

// Keeps any already-bound GL context on the calling thread untouched, and binds the shared worker context
// on a hidden dummy drawable whenever MetalVR is called from a non-GL thread (such as session teardown).
class ScopedGLContext {
public:
  explicit ScopedGLContext(GLState *state) : state_(state) {
    if (!state_)
      return;
    const HGLRC current = wglGetCurrentContext();
    if (current != nullptr)
      return;
    if (!state_->worker_rc || !state_->dummy_dc)
      return;
    lock_ = std::unique_lock<std::recursive_mutex>(state_->worker_mutex);
    switched_ = wglMakeCurrent(state_->dummy_dc, state_->worker_rc) != FALSE;
  }

  ~ScopedGLContext() {
    if (switched_)
      wglMakeCurrent(nullptr, nullptr);
  }

  bool ok() const { return state_ && wglGetCurrentContext() != nullptr; }

private:
  GLState *state_ = nullptr;
  std::unique_lock<std::recursive_mutex> lock_;
  bool switched_ = false;
};

template <typename Fn> bool loadProc(const char *name, Fn &out) {
  out = reinterpret_cast<Fn>(reinterpret_cast<void *>(wglGetProcAddress(name)));
  return out != nullptr;
}

bool hasWglExtension(HDC hdc, const char *ext) {
  PFN_wglGetExtensionsStringARB get_ext = nullptr;
  if (!loadProc("wglGetExtensionsStringARB", get_ext))
    return false;
  const char *list = get_ext(hdc);
  if (!list)
    return false;
  const size_t len = std::strlen(ext);
  const char *p = list;
  while ((p = std::strstr(p, ext)) != nullptr) {
    const bool left_ok = (p == list || p[-1] == ' ');
    const bool right_ok = (p[len] == '\0' || p[len] == ' ');
    if (left_ok && right_ok)
      return true;
    p += len;
  }
  return false;
}

struct OpenGLImages final : SwapchainImages {
  std::shared_ptr<GLState> state;
  std::vector<GLuint> app;
  std::vector<GLuint> shares; // empty when `app` are the IOSurface textures themselves
  GLenum app_target = GL_TEXTURE_2D;
  uint32_t width = 0, height = 0;
  uint32_t array_size = 1;
  uint32_t sample_count = 1;
  GLuint read_fbo = 0;
  GLuint draw_fbo = 0;
  HGLRC fbo_owner = nullptr;

  ~OpenGLImages() override {
    ScopedGLContext scope(state.get());
    if (!scope.ok())
      return;
    if ((read_fbo || draw_fbo) && wglGetCurrentContext() == fbo_owner) {
      GLuint fbos[2] = {read_fbo, draw_fbo};
      state->procs.delete_framebuffers(2, fbos);
    }
    if (!shares.empty())
      glDeleteTextures(static_cast<GLsizei>(shares.size()), shares.data());
    if (!app.empty())
      glDeleteTextures(static_cast<GLsizei>(app.size()), app.data());
  }

  XrResult enumerate(uint32_t capacity, uint32_t *count_out, XrSwapchainImageBaseHeader *images) override {
    if (!count_out)
      return XR_ERROR_VALIDATION_FAILURE;
    *count_out = count;
    if (capacity == 0)
      return XR_SUCCESS;
    if (capacity < count)
      return XR_ERROR_SIZE_INSUFFICIENT;
    if (!images)
      return XR_ERROR_VALIDATION_FAILURE;
    auto *out = reinterpret_cast<XrSwapchainImageOpenGLKHR *>(images);
    for (uint32_t i = 0; i < count; ++i) {
      if (out[i].type != XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_KHR)
        return XR_ERROR_VALIDATION_FAILURE;
      out[i].image = app[i];
    }
    return XR_SUCCESS;
  }

  void released(uint32_t index) override {
    if (index >= app.size())
      return;
    ScopedGLContext scope(state.get());
    if (!scope.ok())
      return;

    const GLProcs &p = state->procs;
    if (!shares.empty()) {
      const HGLRC current_rc = wglGetCurrentContext();
      if (read_fbo && fbo_owner != current_rc) {
        // FBOs are per-context in WGL/OpenGL; don't try to bind or delete FBOs owned by another context here.
        read_fbo = 0;
        draw_fbo = 0;
        fbo_owner = nullptr;
      }
      if (!read_fbo) {
        GLuint fbos[2] = {0, 0};
        p.gen_framebuffers(2, fbos);
        read_fbo = fbos[0];
        draw_fbo = fbos[1];
        fbo_owner = current_rc;
      }

      GLint prev_read_fbo = 0, prev_draw_fbo = 0;
      glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &prev_read_fbo);
      glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prev_draw_fbo);
      const GLboolean scissor_was_enabled = glIsEnabled(GL_SCISSOR_TEST);
      const GLboolean srgb_was_enabled = glIsEnabled(GL_FRAMEBUFFER_SRGB);

      if (scissor_was_enabled)
        glDisable(GL_SCISSOR_TEST);
      if (srgb_was_enabled)
        glDisable(GL_FRAMEBUFFER_SRGB);

      p.bind_framebuffer(GL_READ_FRAMEBUFFER, read_fbo);
      p.bind_framebuffer(GL_DRAW_FRAMEBUFFER, draw_fbo);

      for (uint32_t slice = 0; slice < array_size; ++slice) {
        if (app_target == GL_TEXTURE_2D_ARRAY || app_target == GL_TEXTURE_2D_MULTISAMPLE_ARRAY)
          p.framebuffer_texture_layer(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, app[index], 0,
                                      static_cast<GLint>(slice));
        else
          p.framebuffer_texture_2d(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, app_target, app[index], 0);

        const GLuint share = shares[index * array_size + slice];
        p.framebuffer_texture_2d(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, share, 0);
        p.blit_framebuffer(0, 0, static_cast<GLint>(width), static_cast<GLint>(height), 0, 0,
                           static_cast<GLint>(width), static_cast<GLint>(height), GL_COLOR_BUFFER_BIT, GL_NEAREST);
      }

      p.bind_framebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(prev_read_fbo));
      p.bind_framebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(prev_draw_fbo));
      if (srgb_was_enabled)
        glEnable(GL_FRAMEBUFFER_SRGB);
      if (scissor_was_enabled)
        glEnable(GL_SCISSOR_TEST);
    }

    // Flush the releasing context's WineMetalGL batch + Metal command buffer here so cross-thread xrEndFrame
    // observes all rendered work even when PostPresentHandoff runs on another thread.
    if (const uint64_t mark = p.mark_frame())
      state->latest_release_mark.store(mark, std::memory_order_release);
  }
};

class OpenGLBackend final : public GraphicsBackend {
public:
  explicit OpenGLBackend(std::shared_ptr<GLState> state) : state_(std::move(state)) {
    for (const GLFormatInfo &info : kFormats)
      formats_.push_back(static_cast<int64_t>(info.gl_format));
  }

  uint32_t api() const override { return MVR_GFX_OPENGL; }
  const std::vector<int64_t> &formats() const override { return formats_; }
  uint32_t maxSampleCount() const override { return kMaxSampleCount; }

  XrResult createSwapchain(const XrSwapchainCreateInfo &info, std::unique_ptr<SwapchainImages> &out,
                           mvr_swapchain_create_request &share, bool &composited) override {
    const GLFormatInfo *format = formatInfo(info.format);
    if (!format)
      return XR_ERROR_SWAPCHAIN_FORMAT_UNSUPPORTED;
    if (info.arraySize * info.sampleCount > 1 && info.mipCount > 1 && info.sampleCount > 1)
      return XR_ERROR_FEATURE_UNSUPPORTED;

    ScopedGLContext scope(state_.get());
    if (!scope.ok())
      return XR_ERROR_RUNTIME_FAILURE;

    composited = format->share_mvr != MVR_FORMAT_UNKNOWN;
    const uint32_t image_count = (info.createFlags & XR_SWAPCHAIN_CREATE_STATIC_IMAGE_BIT) ? 1 : 3;
    if (composited && image_count * info.arraySize > MVR_MAX_SWAPCHAIN_IMAGES)
      return XR_ERROR_FEATURE_UNSUPPORTED;
    const bool srgb_uav =
        format->gl_format == GL_SRGB8_ALPHA8 && (info.usageFlags & XR_SWAPCHAIN_USAGE_UNORDERED_ACCESS_BIT) != 0;
    const bool direct = composited && format->direct_ok && !srgb_uav && info.arraySize == 1 &&
                        info.sampleCount <= 1 && info.mipCount <= 1;

    auto images = std::make_unique<OpenGLImages>();
    images->state = state_;
    images->count = image_count;
    images->width = info.width;
    images->height = info.height;
    images->array_size = info.arraySize;
    images->sample_count = info.sampleCount;

    if (info.arraySize > 1)
      images->app_target = info.sampleCount > 1 ? GL_TEXTURE_2D_MULTISAMPLE_ARRAY : GL_TEXTURE_2D_ARRAY;
    else
      images->app_target = info.sampleCount > 1 ? GL_TEXTURE_2D_MULTISAMPLE : GL_TEXTURE_2D;

    images->app.resize(image_count, 0);
    glGenTextures(static_cast<GLsizei>(image_count), images->app.data());

    const GLProcs &p = state_->procs;
    if (direct) {
      share.width = info.width;
      share.height = info.height;
      share.format = format->share_mvr;
      share.array_size = 1;
      share.share_kind = MVR_SHARE_IOSURFACE_ID;
      share.image_count = image_count;
      for (uint32_t i = 0; i < image_count; ++i) {
        const uint32_t iosurface_id =
            p.export_iosurface(images->app[i], format->share_gl, static_cast<INT>(info.width),
                               static_cast<INT>(info.height));
        if (!iosurface_id) {
          logLine("xrCreateSwapchain: wglExportTextureIOSurfaceWMGL failed (format 0x%x, %ux%u)", format->share_gl,
                  info.width, info.height);
          return XR_ERROR_RUNTIME_FAILURE;
        }
        share.images[i].iosurface_id = iosurface_id;
      }
      out = std::move(images);
      return XR_SUCCESS;
    }

    const GLenum target = images->app_target;
    GLint prev_tex = 0;
    glGetIntegerv(bindingQueryForTarget(target), &prev_tex);
    for (uint32_t i = 0; i < image_count; ++i) {
      glBindTexture(target, images->app[i]);
      if (target == GL_TEXTURE_2D)
        p.tex_storage_2d(target, static_cast<GLsizei>(info.mipCount), format->gl_format,
                         static_cast<GLsizei>(info.width), static_cast<GLsizei>(info.height));
      else if (target == GL_TEXTURE_2D_ARRAY)
        p.tex_storage_3d(target, static_cast<GLsizei>(info.mipCount), format->gl_format,
                         static_cast<GLsizei>(info.width), static_cast<GLsizei>(info.height),
                         static_cast<GLsizei>(info.arraySize));
      else if (target == GL_TEXTURE_2D_MULTISAMPLE)
        p.tex_storage_2d_ms(target, static_cast<GLsizei>(info.sampleCount), format->gl_format,
                            static_cast<GLsizei>(info.width), static_cast<GLsizei>(info.height), GL_TRUE);
      else
        p.tex_storage_3d_ms(target, static_cast<GLsizei>(info.sampleCount), format->gl_format,
                            static_cast<GLsizei>(info.width), static_cast<GLsizei>(info.height),
                            static_cast<GLsizei>(info.arraySize), GL_TRUE);
    }
    glBindTexture(target, static_cast<GLuint>(prev_tex));

    if (composited) {
      const uint32_t share_count = image_count * info.arraySize;
      if (share_count > MVR_MAX_SWAPCHAIN_IMAGES)
        return XR_ERROR_VALIDATION_FAILURE;
      images->shares.resize(share_count, 0);
      glGenTextures(static_cast<GLsizei>(share_count), images->shares.data());
      share.width = info.width;
      share.height = info.height;
      share.format = format->share_mvr;
      share.array_size = info.arraySize;
      share.share_kind = MVR_SHARE_IOSURFACE_ID;
      share.image_count = image_count;
      for (uint32_t i = 0; i < share_count; ++i) {
        const uint32_t iosurface_id =
            p.export_iosurface(images->shares[i], format->share_gl, static_cast<INT>(info.width),
                               static_cast<INT>(info.height));
        if (!iosurface_id) {
          logLine("xrCreateSwapchain: wglExportTextureIOSurfaceWMGL failed for share (format 0x%x, %ux%u)",
                  format->share_gl, info.width, info.height);
          return XR_ERROR_RUNTIME_FAILURE;
        }
        share.images[i].iosurface_id = iosurface_id;
      }
    }

    out = std::move(images);
    return XR_SUCCESS;
  }

  uint64_t markFrame() override {
    ScopedGLContext scope(state_.get());
    const uint64_t now_mark = scope.ok() ? state_->procs.mark_frame() : 0;
    const uint64_t release_mark = state_->latest_release_mark.exchange(0, std::memory_order_acq_rel);
    return std::max(now_mark, release_mark);
  }

  bool markReached(uint64_t mark) override { return state_->procs.wait_frame_mark(mark, 0) != 0; }

  bool waitMark(uint64_t mark, uint32_t timeout_ms) override {
    return state_->procs.wait_frame_mark(mark, timeout_ms) != 0;
  }

  void finishFrame() override {
    if (const uint64_t mark = markFrame())
      state_->procs.wait_frame_mark(mark, 500);
  }

private:
  std::shared_ptr<GLState> state_;
  std::vector<int64_t> formats_;
};

bool initDummyDrawable(GLState &state) {
  int pf = GetPixelFormat(state.app_dc);
  PIXELFORMATDESCRIPTOR pfd{};
  if (pf <= 0 || !DescribePixelFormat(state.app_dc, pf, sizeof(pfd), &pfd)) {
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cDepthBits = 24;
    pfd.iLayerType = PFD_MAIN_PLANE;
    pf = 0;
  }

  static const bool class_registered = [] {
    WNDCLASSA wc{};
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = "MetalVRGLDummyClass";
    return RegisterClassA(&wc) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
  }();
  state.dummy_hwnd =
      class_registered
          ? CreateWindowExA(0, "MetalVRGLDummyClass", "MetalVRGLWorker", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr,
                            GetModuleHandleA(nullptr), nullptr)
          : CreateWindowExA(0, "STATIC", "MetalVRGLWorker", WS_OVERLAPPED, 0, 0, 1, 1, nullptr, nullptr, nullptr,
                            nullptr);
  if (!state.dummy_hwnd)
    return false;
  state.dummy_tid = GetCurrentThreadId();
  state.dummy_dc = GetDC(state.dummy_hwnd);
  if (!state.dummy_dc)
    return false;
  if (pf <= 0)
    pf = ChoosePixelFormat(state.dummy_dc, &pfd);
  if (pf <= 0 || !SetPixelFormat(state.dummy_dc, pf, &pfd))
    return false;
  return true;
}

bool createSharedWorkerContext(GLState &state, bool allow_create_attribs) {
  if (!state.dummy_dc && !initDummyDrawable(state))
    return false;

  if (allow_create_attribs) {
    PFN_wglCreateContextAttribsARB create_attribs = nullptr;
    if (loadProc("wglCreateContextAttribsARB", create_attribs)) {
      const int core_attribs[] = {
          WGL_CONTEXT_MAJOR_VERSION_ARB, 3,
          WGL_CONTEXT_MINOR_VERSION_ARB, 2,
          WGL_CONTEXT_PROFILE_MASK_ARB, WGL_CONTEXT_CORE_PROFILE_BIT_ARB,
          0,
      };
      state.worker_rc = create_attribs(state.dummy_dc, state.app_rc, core_attribs);
      if (!state.worker_rc) {
        const int compat_attribs[] = {0};
        state.worker_rc = create_attribs(state.dummy_dc, state.app_rc, compat_attribs);
      }
    }
  }
  if (!state.worker_rc) {
    state.worker_rc = wglCreateContext(state.dummy_dc);
    if (state.worker_rc && !wglShareLists(state.app_rc, state.worker_rc)) {
      wglDeleteContext(state.worker_rc);
      state.worker_rc = nullptr;
    }
  }
  return state.worker_rc != nullptr;
}

bool loadGLProcs(GLProcs &p) {
  return loadProc("glTexStorage2D", p.tex_storage_2d) && loadProc("glTexStorage3D", p.tex_storage_3d) &&
         loadProc("glTexStorage2DMultisample", p.tex_storage_2d_ms) &&
         loadProc("glTexStorage3DMultisample", p.tex_storage_3d_ms) &&
         loadProc("glGenFramebuffers", p.gen_framebuffers) &&
         loadProc("glDeleteFramebuffers", p.delete_framebuffers) &&
         loadProc("glBindFramebuffer", p.bind_framebuffer) &&
         loadProc("glFramebufferTexture2D", p.framebuffer_texture_2d) &&
         loadProc("glFramebufferTextureLayer", p.framebuffer_texture_layer) &&
         loadProc("glBlitFramebuffer", p.blit_framebuffer) &&
         loadProc("wglExportTextureIOSurfaceWMGL", p.export_iosurface) &&
         loadProc("wglMarkFrameWMGL", p.mark_frame) &&
         loadProc("wglWaitFrameMarkWMGL", p.wait_frame_mark);
}

} // namespace

XrResult createOpenGLBackend(const XrGraphicsBindingOpenGLWin32KHR &binding, std::unique_ptr<GraphicsBackend> &out) {
  if (!binding.hDC || !binding.hGLRC)
    return XR_ERROR_GRAPHICS_DEVICE_INVALID;

  auto state = std::make_shared<GLState>();
  state->app_dc = binding.hDC;
  state->app_rc = binding.hGLRC;

  const HDC prev_dc = wglGetCurrentDC();
  const HGLRC prev_rc = wglGetCurrentContext();
  bool temporarily_bound = false;
  HDC query_dc = binding.hDC;

  if (prev_rc != binding.hGLRC) {
    // Another thread (e.g. a render thread) may own binding.hGLRC, so create and share a worker context without
    // stealing the app's context first, falling back to binding.hGLRC only if sharing requires it.
    if (createSharedWorkerContext(*state, false) && wglMakeCurrent(state->dummy_dc, state->worker_rc)) {
      temporarily_bound = true;
      query_dc = state->dummy_dc;
    } else {
      if (state->worker_rc) {
        wglDeleteContext(state->worker_rc);
        state->worker_rc = nullptr;
      }
      if (!wglMakeCurrent(binding.hDC, binding.hGLRC)) {
        logLine("xrCreateSession: cannot bind OpenGL context during session creation");
        return XR_ERROR_GRAPHICS_DEVICE_INVALID;
      }
      temporarily_bound = true;
    }
  }

  auto restore = [&] {
    if (temporarily_bound)
      wglMakeCurrent(prev_rc ? prev_dc : nullptr, prev_rc);
  };

  if (!hasWglExtension(query_dc, "WGL_WMGL_metalvr_interop")) {
    logLine("xrCreateSession: OpenGL swapchains require WineMetalGL with WGL_WMGL_metalvr_interop");
    restore();
    return XR_ERROR_GRAPHICS_DEVICE_INVALID;
  }

  if (!loadGLProcs(state->procs)) {
    logLine("xrCreateSession: required OpenGL 4.3 / WGL_WMGL_metalvr_interop entry points are missing");
    restore();
    return XR_ERROR_GRAPHICS_DEVICE_INVALID;
  }

  if (!state->worker_rc && !createSharedWorkerContext(*state, true))
    logLine("xrCreateSession: OpenGL shared worker context unavailable; cross-thread teardown may skip GL deletes");

  restore();
  out = std::make_unique<OpenGLBackend>(std::move(state));
  return XR_SUCCESS;
}

namespace api {

MVR_API xrGetOpenGLGraphicsRequirementsKHR(XrInstance handle, XrSystemId system_id,
                                            XrGraphicsRequirementsOpenGLKHR *requirements) {
  MVR_INSTANCE(handle);
  if (!requirements || requirements->type != XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_KHR)
    return XR_ERROR_VALIDATION_FAILURE;
  if (system_id != kSystemId)
    return XR_ERROR_SYSTEM_INVALID;
  requirements->minApiVersionSupported = XR_MAKE_VERSION(3, 2, 0);
  requirements->maxApiVersionSupported = XR_MAKE_VERSION(4, 6, 0);
  instance->graphics_requirements_queried = true;
  return XR_SUCCESS;
}

} // namespace api
} // namespace metalvr
