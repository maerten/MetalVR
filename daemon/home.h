// The home as a streamed headset sees it: the scene the Rift's home shows (home_shader.h), drawn as an ordinary
// stereo picture, which goes to the headset as video like an application's frames.
#pragma once

#import <Metal/Metal.h>

#include <cstdint>
#include <memory>
#include <string>

#include "compositor.h"
#include "controller_model.h"
#include "metalvr_protocol.h"

namespace metalvr {

// The home's logo: the PNG at `path`, or with none home-logo.png in share/metalvr beside the directory metalvrd is in
id<MTLTexture> loadHomeLogo(id<MTLDevice> device, std::string path);

class StreamedHome {
public:
  // `logo` is a PNG's path (loadHomeLogo)
  StreamedHome(id<MTLDevice> device, const std::string &logo);
  ~StreamedHome();

  bool ready() const { return pipeline_ != nil; }

  // The home is about to show after something else did: the logo goes in front of the head as it is then
  void restart() { placed_ = false; }

  // Draws both eyes, `eye_width` x `eye_height` each, for the poses in `tracking`, and waits for the GPU. The
  // frame's one layer covers it: the compositor makes the video frame of it, with foveated encoding when that is on. False when there is nothing to show.
  bool draw(const mvr_tracking_response &tracking, uint32_t eye_width, uint32_t eye_height,
            HomeControllers controllers, ComposeFrame &frame);

  // a bit for each hand that pressed something on the panel in the last frame drawn (home_panel.h)
  uint32_t ticks() const { return ticks_; }

private:
  bool bakeSky();
  void place(const mvr_tracking_response &tracking);

  id<MTLDevice> device_;
  id<MTLCommandQueue> queue_;
  id<MTLRenderPipelineState> pipeline_ = nil, sky_pipeline_ = nil;
  id<MTLSamplerState> sampler_;
  id<MTLTexture> sky_ = nil; // the space around, drawn once: it never changes, and is far too slow to draw per frame
  id<MTLTexture> logo_ = nil, blank_ = nil;
  id<MTLTexture> target_ = nil; // both eyes side by side
  id<MTLTexture> samples_ = nil, depth_ = nil; // what target_ is resolved from
  id<MTLDepthStencilState> behind_ = nil;
  ControllerModels models_;
  uint32_t ticks_ = 0;
  bool placed_ = false;
  bool failed_ = false;
  mvr_pose origin_{}; // the home's origin in tracking space: level, the logo straight ahead of it
  int64_t astray_since_ns_ = 0;
};

} // namespace metalvr
