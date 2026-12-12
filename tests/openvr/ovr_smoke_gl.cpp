// An OpenVR application using OpenGL: drives OpenComposite's openvr_api.dll with vr::TextureType_OpenGL.
//
//   ovr_smoke_gl [--frames N] [--pattern] [--flipped] [--msaa] [--manifest Z:\path\actions.json]
#include <windows.h>
#include <GL/gl.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <vector>
#include "openvr-1.16.8.h"

#ifndef GL_RGBA8
#define GL_RGBA8 0x8058
#endif
#ifndef GL_TEXTURE_2D_MULTISAMPLE
#define GL_TEXTURE_2D_MULTISAMPLE 0x9100
#endif
#ifndef GL_SCISSOR_TEST
#define GL_SCISSOR_TEST 0x0C11
#endif
#ifndef GL_DRAW_FRAMEBUFFER
#define GL_DRAW_FRAMEBUFFER 0x8CA9
#endif
#ifndef GL_READ_FRAMEBUFFER
#define GL_READ_FRAMEBUFFER 0x8CA8
#endif
#ifndef GL_COLOR_ATTACHMENT0
#define GL_COLOR_ATTACHMENT0 0x8CE0
#endif
#ifndef GL_COLOR
#define GL_COLOR 0x1800
#endif
#ifndef WGL_CONTEXT_MAJOR_VERSION_ARB
#define WGL_CONTEXT_MAJOR_VERSION_ARB 0x2091
#define WGL_CONTEXT_MINOR_VERSION_ARB 0x2092
#define WGL_CONTEXT_PROFILE_MASK_ARB 0x9126
#define WGL_CONTEXT_CORE_PROFILE_BIT_ARB 0x00000001
#endif

using PFN_wglCreateContextAttribsARB = HGLRC(WINAPI *)(HDC hDC, HGLRC hShareContext, const int *attribList);
using PFN_glGenFramebuffers = void(APIENTRY *)(GLsizei n, GLuint *framebuffers);
using PFN_glBindFramebuffer = void(APIENTRY *)(GLenum target, GLuint framebuffer);
using PFN_glFramebufferTexture2D = void(APIENTRY *)(GLenum target, GLenum attachment, GLenum textarget, GLuint texture,
                                                    GLint level);
using PFN_glClearBufferfv = void(APIENTRY *)(GLenum buffer, GLint drawbuffer, const GLfloat *value);
using PFN_glTexImage2DMultisample = void(APIENTRY *)(GLenum target, GLsizei samples, GLenum internalformat,
                                                     GLsizei width, GLsizei height, GLboolean fixedsamplelocations);

static void say(const char *fmt, ...) {
  va_list a;
  va_start(a, fmt);
  vprintf(fmt, a);
  va_end(a);
  printf("\n");
  fflush(stdout);
}

int main(int argc, char **argv) {
  int frames = 150;
  bool flipped = false, manifest = false, msaa = false, pattern = false;
  const char *manifest_path = nullptr;
  for (int i = 1; i < argc; ++i) {
    if (!strcmp(argv[i], "--frames") && i + 1 < argc)
      frames = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--flipped"))
      flipped = true;
    else if (!strcmp(argv[i], "--msaa"))
      msaa = true;
    else if (!strcmp(argv[i], "--pattern"))
      pattern = true;
    else if (!strcmp(argv[i], "--manifest") && i + 1 < argc) {
      manifest = true;
      manifest_path = argv[++i];
    }
  }

  say("step: VR_Init");
  vr::EVRInitError err = vr::VRInitError_None;
  vr::IVRSystem *sys = vr::VR_Init(&err, vr::VRApplication_Scene);
  if (!sys) {
    say("VR_Init failed: %d (%s)", (int)err, vr::VR_GetVRInitErrorAsEnglishDescription(err));
    return 1;
  }

  uint32_t w = 0, h = 0;
  sys->GetRecommendedRenderTargetSize(&w, &h);
  say("recommended size %ux%u", w, h);

  vr::IVRCompositor *comp = vr::VRCompositor();
  if (!comp) {
    say("no compositor");
    return 1;
  }

  vr::VRActionSetHandle_t set = 0;
  vr::VRActionHandle_t a_fire = 0, a_jump = 0, a_move = 0, a_pose = 0, a_haptic = 0;
  if (manifest) {
    vr::VRInput()->SetActionManifestPath(manifest_path);
    vr::IVRInput *in = vr::VRInput();
    in->GetActionSetHandle("/actions/main", &set);
    in->GetActionHandle("/actions/main/in/fire", &a_fire);
    in->GetActionHandle("/actions/main/in/jump", &a_jump);
    in->GetActionHandle("/actions/main/in/move", &a_move);
    in->GetActionHandle("/actions/main/in/hand_right", &a_pose);
    in->GetActionHandle("/actions/main/out/haptic", &a_haptic);
  }

  HWND hwnd = CreateWindowExA(0, "STATIC", "ovr_smoke_gl", WS_OVERLAPPED, 0, 0, 64, 64, nullptr, nullptr, nullptr, nullptr);
  HDC hdc = GetDC(hwnd);
  PIXELFORMATDESCRIPTOR pfd{};
  pfd.nSize = sizeof(pfd);
  pfd.nVersion = 1;
  pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
  pfd.iPixelType = PFD_TYPE_RGBA;
  pfd.cColorBits = 32;
  pfd.cDepthBits = 24;
  pfd.iLayerType = PFD_MAIN_PLANE;
  const int pf = ChoosePixelFormat(hdc, &pfd);
  if (pf <= 0 || !SetPixelFormat(hdc, pf, &pfd)) {
    say("SetPixelFormat failed");
    return 1;
  }
  HGLRC temp = wglCreateContext(hdc);
  if (!temp || !wglMakeCurrent(hdc, temp)) {
    say("wglMakeCurrent failed");
    return 1;
  }
  auto create_attribs =
      reinterpret_cast<PFN_wglCreateContextAttribsARB>(wglGetProcAddress("wglCreateContextAttribsARB"));
  HGLRC hglrc = temp;
  if (create_attribs) {
    const int attribs[] = {
        WGL_CONTEXT_MAJOR_VERSION_ARB, 4,
        WGL_CONTEXT_MINOR_VERSION_ARB, 3,
        WGL_CONTEXT_PROFILE_MASK_ARB, WGL_CONTEXT_CORE_PROFILE_BIT_ARB,
        0,
    };
    if (HGLRC core = create_attribs(hdc, nullptr, attribs)) {
      wglMakeCurrent(hdc, core);
      wglDeleteContext(temp);
      hglrc = core;
    }
  }

  auto glGenFramebuffers_ = reinterpret_cast<PFN_glGenFramebuffers>(wglGetProcAddress("glGenFramebuffers"));
  auto glBindFramebuffer_ = reinterpret_cast<PFN_glBindFramebuffer>(wglGetProcAddress("glBindFramebuffer"));
  auto glFramebufferTexture2D_ =
      reinterpret_cast<PFN_glFramebufferTexture2D>(wglGetProcAddress("glFramebufferTexture2D"));
  auto glClearBufferfv_ = reinterpret_cast<PFN_glClearBufferfv>(wglGetProcAddress("glClearBufferfv"));
  auto glTexImage2DMultisample_ =
      reinterpret_cast<PFN_glTexImage2DMultisample>(wglGetProcAddress("glTexImage2DMultisample"));

  GLuint tex[2] = {};
  glGenTextures(2, tex);
  GLuint fbo = 0;
  glGenFramebuffers_(1, &fbo);

  for (int eye = 0; eye < 2; ++eye) {
    if (msaa) {
      glBindTexture(GL_TEXTURE_2D_MULTISAMPLE, tex[eye]);
      glTexImage2DMultisample_(GL_TEXTURE_2D_MULTISAMPLE, 4, GL_RGBA8, static_cast<GLsizei>(w),
                               static_cast<GLsizei>(h), GL_TRUE);
      glBindTexture(GL_TEXTURE_2D_MULTISAMPLE, 0);
    } else {
      glBindTexture(GL_TEXTURE_2D, tex[eye]);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
      std::vector<uint32_t> pixels;
      if (pattern) {
        pixels.resize((size_t)w * h, eye == 0 ? 0xff2020c0u : 0xffc02020u);
        // OpenGL y=0 is bottom; top quarter is y >= 3*h/4.
        for (uint32_t y = 0; y < h; ++y)
          for (uint32_t x = 0; x < w; ++x) {
            if (y >= h - h / 4)
              pixels[(size_t)y * w + x] = 0xffffffffu;
            else if (x < w / 8)
              pixels[(size_t)y * w + x] = 0xff20c020u;
          }
      }
      glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, static_cast<GLsizei>(w), static_cast<GLsizei>(h), 0, GL_RGBA,
                   GL_UNSIGNED_BYTE, pattern ? pixels.data() : nullptr);
      glBindTexture(GL_TEXTURE_2D, 0);
    }
  }

  vr::VRTextureBounds_t bounds = {0, 1, 1, 0};
  for (int frame = 0; frame < frames; ++frame) {
    vr::TrackedDevicePose_t poses[vr::k_unMaxTrackedDeviceCount];
    vr::EVRCompositorError ce = comp->WaitGetPoses(poses, vr::k_unMaxTrackedDeviceCount, nullptr, 0);
    if (frame < 3 || frame % 30 == 0)
      say("frame %d: WaitGetPoses=%d ctl1 conn=%d valid=%d ctl2 conn=%d valid=%d", frame, (int)ce,
          (int)poses[1].bDeviceIsConnected, (int)poses[1].bPoseIsValid, (int)poses[2].bDeviceIsConnected,
          (int)poses[2].bPoseIsValid);

    if (!pattern) {
      const float c = (frame % 60) / 60.0f;
      const float left[4] = {c, 0.2f, 0.2f, 1}, right[4] = {0.2f, 0.2f, c, 1};
      glBindFramebuffer_(GL_DRAW_FRAMEBUFFER, fbo);
      for (int eye = 0; eye < 2; ++eye) {
        glFramebufferTexture2D_(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                msaa ? GL_TEXTURE_2D_MULTISAMPLE : GL_TEXTURE_2D, tex[eye], 0);
        glClearBufferfv_(GL_COLOR, 0, eye == 0 ? left : right);
      }
      glBindFramebuffer_(GL_DRAW_FRAMEBUFFER, 0);
    } else if (msaa && frame == 0) {
      // Populate the 4x MSAA textures with the same orientation pattern (bottom-up OpenGL coordinates).
      const float left_bg[4] = {0.75f, 0.125f, 0.125f, 1.0f};
      const float right_bg[4] = {0.125f, 0.125f, 0.75f, 1.0f};
      const float green[4] = {0.125f, 0.75f, 0.125f, 1.0f};
      const float white[4] = {1.0f, 1.0f, 1.0f, 1.0f};
      glBindFramebuffer_(GL_DRAW_FRAMEBUFFER, fbo);
      for (int eye = 0; eye < 2; ++eye) {
        glFramebufferTexture2D_(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D_MULTISAMPLE, tex[eye], 0);
        glDisable(GL_SCISSOR_TEST);
        glClearBufferfv_(GL_COLOR, 0, eye == 0 ? left_bg : right_bg);
        glEnable(GL_SCISSOR_TEST);
        glScissor(0, 0, static_cast<GLsizei>(w / 8), static_cast<GLsizei>(h));
        glClearBufferfv_(GL_COLOR, 0, green);
        glScissor(0, static_cast<GLsizei>(h - h / 4), static_cast<GLsizei>(w), static_cast<GLsizei>(h / 4));
        glClearBufferfv_(GL_COLOR, 0, white);
      }
      glDisable(GL_SCISSOR_TEST);
      glBindFramebuffer_(GL_DRAW_FRAMEBUFFER, 0);
    }

    for (int eye = 0; eye < 2; ++eye) {
      vr::Texture_t vt = {reinterpret_cast<void *>(static_cast<uintptr_t>(tex[eye])), vr::TextureType_OpenGL,
                          vr::ColorSpace_Auto};
      ce = comp->Submit(static_cast<vr::EVREye>(eye), &vt, flipped ? &bounds : nullptr, vr::Submit_Default);
      if (ce != vr::VRCompositorError_None || frame < 2)
        say("frame %d: Submit eye %d -> %d", frame, eye, (int)ce);
    }
    vr::VREvent_t ev;
    while (sys->PollNextEvent(&ev, sizeof(ev))) {
    }
    if (manifest) {
      vr::VRActiveActionSet_t active{};
      active.ulActionSet = set;
      vr::VRInput()->UpdateActionState(&active, sizeof(active), 1);
      if (frame == 100)
        say("frame %d: haptic -> %d", frame,
            (int)vr::VRInput()->TriggerHapticVibrationAction(a_haptic, 0, 0.1f, 160.0f, 0.8f,
                                                             vr::k_ulInvalidInputValueHandle));
    }
  }

  say("step: VR_Shutdown");
  vr::VR_Shutdown();
  say("done");
  return 0;
}
