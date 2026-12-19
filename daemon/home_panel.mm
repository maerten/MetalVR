#import "home_panel.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "common.h"
#include "shared_texture.h"

namespace metalvr {

namespace {

// Where the panel hangs in the home, meters: within reach of the eye, its middle a little below it
constexpr mvr_vec3 kCenter = {0.0f, -0.12f, -1.75f};
constexpr float kWidth = 2.35f;
constexpr float kMaxHeight = 1.6f;
constexpr float kCorner = 0.035f;

constexpr int64_t kHiddenAfterNs = 300'000'000; // without a frame of the home for this long, nobody sees the panel
constexpr float kFadeSeconds = 0.3f;

constexpr float kPress = 0.6f, kRelease = 0.35f; // of the trigger's travel
constexpr float kDragStart = 0.022f; // meters on the panel a press may wander before it is a drag: pulling a trigger
                                     // moves the hand
constexpr float kStickDead = 0.2f;
constexpr float kScrollSpeed = 1900.0f; // points a second with the stick all the way over

float length(float x, float y) { return std::sqrt(x * x + y * y); }

} // namespace

HomePanel &HomePanel::shared() {
  static HomePanel *panel = new HomePanel;
  return *panel;
}

void HomePanel::setDevice(id<MTLDevice> device) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (device_ == device)
    return;
  device_ = device;
  queue_ = [device newCommandQueue];
  queue_.label = @"metalvr-home-panel";
}

bool HomePanel::open(uint64_t owner, const mvr_panel_open_request &request) {
  if (!request.image_count || request.image_count > MVR_PANEL_IMAGES || request.width < 64 || request.height < 64 ||
      request.width > 8192 || request.height > 8192 || !(request.scale >= 0.5f && request.scale <= 4.0f))
    return false;
  std::lock_guard<std::mutex> lock(mutex_);
  if (!device_ || (owner_ && owner_ != owner))
    return false;
  id<MTLTexture> images[MVR_PANEL_IMAGES] = {};
  for (uint32_t i = 0; i < request.image_count; ++i) {
    images[i] = openIOSurfaceTexture(device_, request.iosurface_ids[i], MTLPixelFormatBGRA8Unorm_sRGB);
    if (!images[i] || images[i].width != request.width || images[i].height != request.height)
      return false;
  }
  MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm_sRGB
                                                                                width:request.width
                                                                               height:request.height
                                                                            mipmapped:YES];
  td.usage = MTLTextureUsageShaderRead;
  td.storageMode = MTLStorageModePrivate;
  for (id<MTLTexture> __strong &copy : copies_) {
    copy = [device_ newTextureWithDescriptor:td];
    if (!copy)
      return false;
  }
  for (uint32_t i = 0; i < MVR_PANEL_IMAGES; ++i)
    images_[i] = images[i];
  owner_ = owner;
  width_ = request.width;
  height_ = request.height;
  scale_ = request.scale;
  image_count_ = request.image_count;
  picture_ = nil;
  serial_ = 0;
  since_ns_ = 0;
  events_.clear();
  pointing_ = false;
  hands_[0] = hands_[1] = {};
  told_x_ = told_y_ = -1e6f;
  return true;
}

void HomePanel::close(uint64_t owner) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!owner_ || owner_ != owner)
    return;
  owner_ = 0;
  picture_ = nil;
  for (id<MTLTexture> __strong &image : images_)
    image = nil;
  for (id<MTLTexture> __strong &copy : copies_)
    copy = nil;
  events_.clear();
}

bool HomePanel::poll(uint64_t owner, const mvr_panel_poll_request &request, mvr_panel_poll_response &response) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!owner_ || owner_ != owner)
    return false;
  if (request.serial && request.serial != serial_ && request.image < image_count_) {
    // copied here, and not read by the home itself, so that the program can draw its next picture right away
    id<MTLTexture> copy = copies_[next_copy_];
    next_copy_ = (next_copy_ + 1) % 3;
    id<MTLCommandBuffer> cmd = [queue_ commandBuffer];
    id<MTLBlitCommandEncoder> blit = [cmd blitCommandEncoder];
    [blit copyFromTexture:images_[request.image]
              sourceSlice:0
              sourceLevel:0
             sourceOrigin:MTLOriginMake(0, 0, 0)
               sourceSize:MTLSizeMake(width_, height_, 1)
                toTexture:copy
         destinationSlice:0
         destinationLevel:0
        destinationOrigin:MTLOriginMake(0, 0, 0)];
    [blit generateMipmapsForTexture:copy];
    [blit endEncoding];
    [cmd commit];
    [cmd waitUntilCompleted];
    if (cmd.status == MTLCommandBufferStatusCompleted) {
      picture_ = copy;
      serial_ = request.serial;
    } else {
      logInfo("home: copying the panel's picture failed on the GPU: %s", cmd.error.localizedDescription.UTF8String);
    }
  }
  response.result = MVR_OK;
  response.serial = serial_;
  if (drawn_ns_ && nowNs() - drawn_ns_ < kHiddenAfterNs)
    response.flags |= MVR_PANEL_VISIBLE;
  while (!events_.empty() && response.event_count < MVR_PANEL_MAX_EVENTS) {
    response.events[response.event_count++] = events_.front();
    events_.pop_front();
  }
  return true;
}

void HomePanel::push(const mvr_panel_event &event) {
  if (event.type == MVR_PANEL_MOVE) {
    // a pointer that rests is not news
    if (std::fabs(event.x - told_x_) < 0.25f && std::fabs(event.y - told_y_) < 0.25f)
      return;
    told_x_ = event.x;
    told_y_ = event.y;
  } else if (event.type == MVR_PANEL_LEAVE) {
    told_x_ = told_y_ = -1e6f;
  }
  // a program slow to ask gets where the pointer is, not everywhere it has been
  if (!events_.empty() && events_.back().type == event.type) {
    mvr_panel_event &last = events_.back();
    if (event.type == MVR_PANEL_MOVE) {
      last = event;
      return;
    }
    if (event.type == MVR_PANEL_SCROLL) {
      last.x = event.x;
      last.y = event.y;
      last.dx += event.dx;
      last.dy += event.dy;
      return;
    }
  }
  if (events_.size() < 256)
    events_.push_back(event);
}

// Where hand `hand` points on the panel's plane
void HomePanel::point(int hand, const mvr_pose &aim, const mvr_controller_state &state, bool appeared) {
  Hand &h = hands_[hand];
  h.on = false;
  if (appeared)
    h.armed = h.down = h.back = false;
  if (!(state.flags & MVR_CONTROLLER_POSE_VALID))
    return;
  const float height = kWidth * height_ / width_, width = height > kMaxHeight ? kWidth * kMaxHeight / height : kWidth;
  const mvr_vec3 dir = quatRotate(aim.orientation, {0, 0, -1});
  if (dir.z > -0.05f)
    return;
  const float t = (kCenter.z - aim.position.z) / dir.z;
  if (t < 0.05f)
    return;
  h.u = (aim.position.x + dir.x * t - kCenter.x) / width + 0.5f;
  h.v = 0.5f - (aim.position.y + dir.y * t - kCenter.y) / std::min(height, kMaxHeight);
  h.distance = t;
  h.on = h.u >= 0 && h.u <= 1 && h.v >= 0 && h.v <= 1;
}

id<MTLTexture> HomePanel::frame(const mvr_pose aim[2], const mvr_controller_state state[2], int64_t now,
                                HomeUniforms &home, uint32_t &ticks) {
  std::lock_guard<std::mutex> lock(mutex_);
  const bool appeared = !drawn_ns_ || now - drawn_ns_ >= kHiddenAfterNs;
  const float elapsed = appeared ? 0.0f : std::clamp((now - drawn_ns_) / 1e9f, 0.0f, 0.1f);
  drawn_ns_ = now;
  ticks = 0;
  if (!owner_)
    return nil;
  if (appeared) {
    since_ns_ = 0;
    if (pointing_)
      push({MVR_PANEL_LEAVE, 0, 0, 0, 0});
    pointing_ = false;
  }
  if (!picture_)
    return nil;
  if (!since_ns_)
    since_ns_ = now;

  const float points_x = width_ / scale_, points_y = height_ / scale_;
  const float height = std::min(kWidth * height_ / width_, kMaxHeight), width = height * width_ / height_;
  for (int hand = 0; hand < 2; ++hand)
    point(hand, aim[hand], state[hand], appeared);

  // the hand that last pressed something is the mouse; the other takes over by pressing, or when the mouse points away
  const auto squeezed = [&](int hand) {
    return state[hand].trigger > kPress || (state[hand].buttons & (MVR_BUTTON_TRIGGER | MVR_BUTTON_PRIMARY));
  };
  const auto released = [&](int hand) {
    return state[hand].trigger < kRelease && !(state[hand].buttons & (MVR_BUTTON_TRIGGER | MVR_BUTTON_PRIMARY));
  };
  if (!hands_[active_].down) {
    const int other = 1 - active_;
    if (hands_[other].on && (!hands_[active_].on || (hands_[other].armed && squeezed(other) && !squeezed(active_))))
      active_ = other;
  }
  for (int hand = 0; hand < 2; ++hand) {
    Hand &h = hands_[hand];
    const float u = std::clamp(h.u, 0.0f, 1.0f), v = std::clamp(h.v, 0.0f, 1.0f);
    const bool known = state[hand].flags & MVR_CONTROLLER_POSE_VALID;
    if (hand == active_) {
      if (h.down) {
        if (held_still_ && length((u - press_u_) * width, (v - press_v_) * height) > kDragStart)
          held_still_ = false;
        const float at_u = held_still_ || !known ? press_u_ : u, at_v = held_still_ || !known ? press_v_ : v;
        if (!known || released(hand)) {
          h.down = false;
          push({MVR_PANEL_UP, at_u * points_x, at_v * points_y, 0, 0});
        } else if (!held_still_) {
          push({MVR_PANEL_MOVE, at_u * points_x, at_v * points_y, 0, 0});
          press_u_ = at_u; // where it is let go of if the controller is lost
          press_v_ = at_v;
        }
      } else if (h.on) {
        push({MVR_PANEL_MOVE, u * points_x, v * points_y, 0, 0});
        pointing_ = true;
        if (h.armed && squeezed(hand)) {
          h.down = true;
          held_still_ = true;
          press_u_ = u;
          press_v_ = v;
          ticks |= 1u << hand;
          push({MVR_PANEL_DOWN, u * points_x, v * points_y, 0, 0});
        }
      } else if (pointing_) {
        pointing_ = false;
        push({MVR_PANEL_LEAVE, 0, 0, 0, 0});
      }
    }
    if (known && released(hand))
      h.armed = true;
    else if (known && squeezed(hand) && !h.down)
      h.armed = false; // a press that began beside the panel does nothing when it wanders onto it
    const bool back = known && (state[hand].buttons & MVR_BUTTON_SECONDARY);
    if (back && !h.back && h.on)
      push({MVR_PANEL_BACK, u * points_x, v * points_y, 0, 0});
    h.back = back;
    // the stick scrolls under its own hand's pointer, whichever hand is the mouse
    if (known && h.on && elapsed > 0 && !hands_[active_].down) {
      const float x = std::fabs(state[hand].thumbstick_x) > 0.01f ? state[hand].thumbstick_x : state[hand].trackpad_x;
      const float y = std::fabs(state[hand].thumbstick_y) > 0.01f ? state[hand].thumbstick_y : state[hand].trackpad_y;
      const auto speed = [](float s) {
        const float over = (std::fabs(s) - kStickDead) / (1.0f - kStickDead);
        return over <= 0 ? 0.0f : std::copysign(over * over, s) * kScrollSpeed;
      };
      // along the one the stick is pushed most: a list does not slide sideways under a thumb that is not quite straight
      const float dx = std::fabs(x) > std::fabs(y) ? -speed(x) * elapsed : 0, dy = std::fabs(y) >= std::fabs(x) ? speed(y) * elapsed : 0;
      if (dx != 0 || dy != 0)
        push({MVR_PANEL_SCROLL, u * points_x, v * points_y, dx, dy});
    }
  }

  const float fade = std::clamp((now - since_ns_) / 1e9f / kFadeSeconds, 0.0f, 1.0f);
  home.app[0] = 1;
  home.app[1] = kCorner;
  home.app[2] = width;
  home.app[3] = height;
  home.app_at[0] = kCenter.x;
  home.app_at[1] = kCenter.y;
  home.app_at[2] = kCenter.z;
  home.app_at[3] = fade * fade * (3 - 2 * fade);
  for (int hand = 0; hand < 2; ++hand) {
    const Hand &h = hands_[hand];
    const bool still = h.down && held_still_;
    const float at[4] = {still ? press_u_ : std::clamp(h.u, 0.0f, 1.0f), still ? press_v_ : std::clamp(h.v, 0.0f, 1.0f),
                         h.on || h.down ? h.distance : 0, h.down ? 1.0f : 0.0f};
    std::memcpy(home.app_hand[hand], at, sizeof(at));
  }
  return picture_;
}

} // namespace metalvr
