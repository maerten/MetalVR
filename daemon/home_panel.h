// Windows of programs on this Mac, shown on screens in the home: MetalSharp's, so that games are started and set up
// without taking the headset off, a Windows program's, such as Steam's, and a game's that is not for VR, as in a
// theater. Each program draws into IOSurfaces it shares over the protocol (MVR_MSG_PANEL_OPEN) and asks for what the
// controllers did to it (MVR_MSG_PANEL_POLL): the server finds where each one points on which screen, and the trigger
// and the thumbstick become a mouse's button and wheel there.
// The screens stand side by side in an arc around the middle of the home. Under each is a glowing bar: dragging it
// carries the screen to another place in the row, and the others make room.
#pragma once

#import <Metal/Metal.h>

#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "home_shader.h"
#include "metalvr_math.h"
#include "metalvr_protocol.h"

namespace metalvr {

// One program's window. HomeScreens' lock guards it.
struct HomePanel {
  struct Hand {
    bool armed = false;  // the trigger has been let go of since the panel appeared
    bool down = false;   // it is pressed on the panel
    bool back = false;   // B or Y is held
    bool on = false;     // it points at the panel, and nothing is in front of it there
    float u = 0, v = 0;  // where on the panel's plane, from its top left corner
    float distance = 0;
  };

  void push(const mvr_panel_event &event);
  // What the controllers do to it in a frame of the home; hands' `on`, `u`, `v` and `distance` are filled in
  void work(const mvr_controller_state state[2], float elapsed, uint32_t &ticks);
  // The home showed again after something else, or the panel did: nothing that is held presses anything on it
  void appear();

  uint64_t owner = 0;
  uint64_t number = 0; // counts up: which was opened last
  uint32_t kind = MVR_PANEL_APP;
  uint32_t width = 0, height = 0; // pixels
  float scale = 1;                // pixels a point
  uint32_t image_count = 0;
  id<MTLTexture> images[MVR_PANEL_IMAGES] = {}; // the program's
  id<MTLTexture> copies[3] = {};                // what the home samples: a copy with smaller ones for the distance
  uint32_t next_copy = 0;
  id<MTLTexture> picture = nil;
  uint32_t serial = 0;

  // where it is in the home: its middle, how far it is turned (radians, to the right), its size in meters
  bool placed = false;
  float yaw = 0, radius = 0, center_y = 0, size_w = 0, size_h = 0;
  float fade = 0, glow = 0;

  Hand hands[2];
  int active = 1; // the hand whose pointing is the mouse's
  bool pointing = false;
  bool held_still = false; // a press that has not become a drag: the pointer stays where it was pressed
  float press_u = 0, press_v = 0;
  float told_x = -1e6f, told_y = -1e6f; // the pointer as the program last heard of it
  std::deque<mvr_panel_event> events;
};

class HomeScreens {
public:
  static constexpr uint32_t kScreens = 3;

  // The ones there are: the server's connections fill them, and whichever home is shown draws them
  static HomeScreens &shared();

  void setDevice(id<MTLDevice> device);
  // Programs hear of the home by the notification for `port` (MVR_HOME_NOTIFICATION)
  void announce(uint16_t port);
  // The order the screens were left in is kept in this file
  void remember(const std::string &path);

  // ---- the programs' side ----

  // Shows `request`'s pictures for connection `owner`; false when one cannot be read
  bool open(uint64_t owner, const mvr_panel_open_request &request);
  void close(uint64_t owner);
  bool poll(uint64_t owner, const mvr_panel_poll_request &request, mvr_panel_poll_response &response);

  // ---- the home's side ----

  // One frame of the home is about to be drawn: `aim` and `state` are the controllers as it places them (a hand
  // without MVR_CONTROLLER_POSE_VALID points nowhere). Fills in the home's app fields and the pictures that go with
  // them, nil for none. `ticks` gets a bit for each hand that pressed or moved something. True with a screen to show.
  bool frame(const mvr_pose aim[2], const mvr_controller_state state[2], int64_t now, HomeUniforms &home,
             id<MTLTexture> __strong pictures[kScreens], uint32_t &ticks);

private:
  struct Place {
    float yaw, radius, width, height;
  };

  std::shared_ptr<HomePanel> find(uint64_t owner) const;
  HomePanel *newest(uint32_t kind, bool with_picture) const;
  std::vector<HomePanel *> inOrder() const; // the ones shown, from left to right
  static std::vector<Place> places(const std::vector<HomePanel *> &row);
  void reorder(const std::vector<HomePanel *> &row);
  void drag(const std::vector<HomePanel *> &row, const mvr_pose aim[2], const mvr_controller_state state[2],
            uint32_t &ticks);

  mutable std::mutex mutex_;
  id<MTLDevice> device_ = nil;
  id<MTLCommandQueue> queue_ = nil;
  std::vector<std::shared_ptr<HomePanel>> panels_;
  uint64_t opened_ = 0;
  int64_t drawn_ns_ = 0; // when the home last drew
  int notify_ = -1;
  std::string notification_;
  int64_t told_second_ = 0;
  std::string path_;
  // from left to right, the kinds of window: a game goes between the others
  uint32_t order_[MVR_PANEL_KINDS] = {MVR_PANEL_WINDOW, MVR_PANEL_GAME, MVR_PANEL_APP};

  uint64_t held_ = 0; // whose screen is carried by its bar
  int holder_ = 0;    // by which hand
  float grip_yaw_ = 0; // how far from where that hand points
  bool squeezed_[2] = {true, true}; // as of the last frame: a bar is taken by a press that starts on it
};

} // namespace metalvr
