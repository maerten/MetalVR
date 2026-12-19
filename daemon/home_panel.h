// A window of a program on this Mac, shown in the home: MetalSharp's, so that games are started and set up without
// taking the headset off. The program draws into IOSurfaces it shares over the protocol (MVR_MSG_PANEL_OPEN) and asks
// for what the controllers did to it (MVR_MSG_PANEL_POLL): the server finds where each one points on the panel, and the
// trigger and the thumbstick become a mouse's button and wheel there.
#pragma once

#import <Metal/Metal.h>

#include <cstdint>
#include <deque>
#include <mutex>

#include "home_shader.h"
#include "metalvr_math.h"
#include "metalvr_protocol.h"

namespace metalvr {

class HomePanel {
public:
  // The one there is: the server's connections fill it, and whichever home is shown draws it
  static HomePanel &shared();

  void setDevice(id<MTLDevice> device);

  // ---- the program's side ----

  // Takes the panel for connection `owner`; false when another has it or a surface cannot be read
  bool open(uint64_t owner, const mvr_panel_open_request &request);
  void close(uint64_t owner);
  bool poll(uint64_t owner, const mvr_panel_poll_request &request, mvr_panel_poll_response &response);

  // ---- the home's side ----

  // One frame of the home is about to be drawn: `aim` and `state` are the controllers as it places them (a hand
  // without MVR_CONTROLLER_POSE_VALID points nowhere). Fills in the home's app fields and returns the picture, or null
  // with no panel to show. `ticks` gets a bit for each hand that pressed something.
  id<MTLTexture> frame(const mvr_pose aim[2], const mvr_controller_state state[2], int64_t now, HomeUniforms &home,
                       uint32_t &ticks);

private:
  struct Hand {
    bool armed = false;  // the trigger has been let go of since the panel appeared
    bool down = false;   // it is pressed on the panel
    bool back = false;   // B or Y is held
    bool on = false;     // it points at the panel
    float u = 0, v = 0;  // where, from its top left corner
    float distance = 0;
  };

  void push(const mvr_panel_event &event);
  void point(int hand, const mvr_pose &aim, const mvr_controller_state &state, bool appeared);

  std::mutex mutex_;
  id<MTLDevice> device_ = nil;
  id<MTLCommandQueue> queue_ = nil;
  uint64_t owner_ = 0;
  uint32_t width_ = 0, height_ = 0; // pixels
  float scale_ = 1;
  uint32_t image_count_ = 0;
  id<MTLTexture> images_[MVR_PANEL_IMAGES] = {}; // the program's
  id<MTLTexture> copies_[3] = {};                // what the home samples: a copy with smaller ones for the distance
  uint32_t next_copy_ = 0;
  id<MTLTexture> picture_ = nil;
  uint32_t serial_ = 0;
  int64_t drawn_ns_ = 0;  // when the home last drew
  int64_t since_ns_ = 0;  // since when the panel shows
  Hand hands_[2];
  int active_ = 1; // the hand whose pointing is the mouse's
  bool pointing_ = false;
  bool held_still_ = false; // a press that has not become a drag: the pointer stays where it was pressed
  float press_u_ = 0, press_v_ = 0;
  float told_x_ = -1e6f, told_y_ = -1e6f; // the pointer as the program last heard of it
  std::deque<mvr_panel_event> events_;
};

} // namespace metalvr
