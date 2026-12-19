#import "home_panel.h"

#include <notify.h>
#include <time.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>

#include "common.h"
#include "shared_texture.h"

namespace metalvr {

namespace {

// Where a window hangs in the home, meters: alone and MetalSharp's, within reach of the eye, its middle a little below
// it; beside others, or a game's, further away and turned to the middle
constexpr float kCenterY = -0.12f;
constexpr float kNear = 1.75f, kFar = 2.3f;
constexpr float kWidth = 2.35f, kMaxHeight = 1.6f;
constexpr float kGameWidth = 2.95f, kGameMaxHeight = 1.75f;
constexpr float kGap = 0.06f; // radians between two
constexpr float kCorner = 0.035f;

constexpr int64_t kHiddenAfterNs = 300'000'000; // without a frame of the home for this long, nobody sees the panels
constexpr float kFadeSeconds = 0.3f;
constexpr float kGlide = 9.0f; // how quickly a screen goes to its place: 1 / the time for most of the way

constexpr float kPress = 0.6f, kRelease = 0.35f; // of the trigger's travel
constexpr float kDragStart = 0.022f; // meters on the panel a press may wander before it is a drag: pulling a trigger
                                     // moves the hand
constexpr float kStickDead = 0.2f;
constexpr float kScrollSpeed = 1900.0f; // points a second with the stick all the way over

constexpr float kBarReachX = 0.07f, kBarReachY = 0.045f; // around the bar, meters: what still counts as pointing at it

float length(float x, float y) { return std::sqrt(x * x + y * y); }

bool squeezed(const mvr_controller_state &state) {
  return state.trigger > kPress || (state.buttons & (MVR_BUTTON_TRIGGER | MVR_BUTTON_PRIMARY));
}

bool released(const mvr_controller_state &state) {
  return state.trigger < kRelease && !(state.buttons & (MVR_BUTTON_TRIGGER | MVR_BUTTON_PRIMARY));
}

// Where a ray meets the plane of a panel: meters right of and over its middle, and how far that is; false beside or
// behind it
bool meet(const HomePanel &panel, const mvr_pose &aim, float &x, float &y, float &distance) {
  const mvr_vec3 dir = quatRotate(aim.orientation, {0, 0, -1});
  const float s = std::sin(panel.yaw), c = std::cos(panel.yaw);
  const mvr_vec3 center{panel.radius * s, panel.center_y, -panel.radius * c};
  const float toward = -dir.x * s + dir.z * c;
  if (toward > -0.05f)
    return false;
  const mvr_vec3 to = center - aim.position;
  distance = (-to.x * s + to.z * c) / toward;
  if (distance < 0.05f)
    return false;
  const mvr_vec3 at{aim.position.x + dir.x * distance - center.x, aim.position.y + dir.y * distance - center.y,
                    aim.position.z + dir.z * distance - center.z};
  x = at.x * c + at.z * s;
  y = at.y;
  return true;
}

} // namespace

// ---- one window ----

void HomePanel::push(const mvr_panel_event &event) {
  if (event.type == MVR_PANEL_MOVE) {
    // a pointer that rests is not news
    if (std::fabs(event.x - told_x) < 0.25f && std::fabs(event.y - told_y) < 0.25f)
      return;
    told_x = event.x;
    told_y = event.y;
  } else if (event.type == MVR_PANEL_LEAVE) {
    told_x = told_y = -1e6f;
  }
  // a program slow to ask gets where the pointer is, not everywhere it has been
  if (!events.empty() && events.back().type == event.type) {
    mvr_panel_event &last = events.back();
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
  if (events.size() < 256)
    events.push_back(event);
}

void HomePanel::appear() {
  if (hands[0].down || hands[1].down)
    push({MVR_PANEL_UP, press_u * width / scale, press_v * height / scale, 0, 0});
  for (Hand &hand : hands)
    hand.armed = hand.down = hand.back = false;
  if (pointing)
    push({MVR_PANEL_LEAVE, 0, 0, 0, 0});
  pointing = false;
  fade = glow = 0;
  placed = false;
}

void HomePanel::work(const mvr_controller_state state[2], float elapsed, uint32_t &ticks) {
  const float points_x = width / scale, points_y = height / scale;
  // the hand that last pressed something is the mouse; the other takes over by pressing, or when the mouse points away
  if (!hands[active].down) {
    const int other = 1 - active;
    if (hands[other].on &&
        (!hands[active].on || (hands[other].armed && squeezed(state[other]) && !squeezed(state[active]))))
      active = other;
  }
  for (int hand = 0; hand < 2; ++hand) {
    Hand &h = hands[hand];
    const float u = std::clamp(h.u, 0.0f, 1.0f), v = std::clamp(h.v, 0.0f, 1.0f);
    const bool known = state[hand].flags & MVR_CONTROLLER_POSE_VALID;
    if (hand == active) {
      if (h.down) {
        if (held_still && length((u - press_u) * size_w, (v - press_v) * size_h) > kDragStart)
          held_still = false;
        const float at_u = held_still || !known ? press_u : u, at_v = held_still || !known ? press_v : v;
        if (!known || released(state[hand])) {
          h.down = false;
          push({MVR_PANEL_UP, at_u * points_x, at_v * points_y, 0, 0});
        } else if (!held_still) {
          push({MVR_PANEL_MOVE, at_u * points_x, at_v * points_y, 0, 0});
          press_u = at_u; // where it is let go of if the controller is lost
          press_v = at_v;
        }
      } else if (h.on) {
        push({MVR_PANEL_MOVE, u * points_x, v * points_y, 0, 0});
        pointing = true;
        if (h.armed && squeezed(state[hand])) {
          h.down = true;
          held_still = true;
          press_u = u;
          press_v = v;
          ticks |= 1u << hand;
          push({MVR_PANEL_DOWN, u * points_x, v * points_y, 0, 0});
        }
      } else if (pointing) {
        pointing = false;
        push({MVR_PANEL_LEAVE, 0, 0, 0, 0});
      }
    }
    if (known && released(state[hand]))
      h.armed = true;
    else if (known && squeezed(state[hand]) && !h.down)
      h.armed = false; // a press that began beside the panel does nothing when it wanders onto it
    const bool is_back = known && (state[hand].buttons & MVR_BUTTON_SECONDARY);
    if (is_back && !h.back && h.on)
      push({MVR_PANEL_BACK, u * points_x, v * points_y, 0, 0});
    h.back = is_back;
    // the stick scrolls under its own hand's pointer, whichever hand is the mouse
    if (known && h.on && elapsed > 0 && !hands[active].down) {
      const float x = std::fabs(state[hand].thumbstick_x) > 0.01f ? state[hand].thumbstick_x : state[hand].trackpad_x;
      const float y = std::fabs(state[hand].thumbstick_y) > 0.01f ? state[hand].thumbstick_y : state[hand].trackpad_y;
      const auto speed = [](float s) {
        const float over = (std::fabs(s) - kStickDead) / (1.0f - kStickDead);
        return over <= 0 ? 0.0f : std::copysign(over * over, s) * kScrollSpeed;
      };
      // along the one the stick is pushed most: a list does not slide sideways under a thumb that is not quite straight
      const float dx = std::fabs(x) > std::fabs(y) ? -speed(x) * elapsed : 0;
      const float dy = std::fabs(y) >= std::fabs(x) ? speed(y) * elapsed : 0;
      if (dx != 0 || dy != 0)
        push({MVR_PANEL_SCROLL, u * points_x, v * points_y, dx, dy});
    }
  }
}

// ---- all of them ----

HomeScreens &HomeScreens::shared() {
  static HomeScreens *screens = new HomeScreens;
  return *screens;
}

void HomeScreens::setDevice(id<MTLDevice> device) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (device_ == device)
    return;
  device_ = device;
  queue_ = [device newCommandQueue];
  queue_.label = @"metalvr-home-panel";
}

void HomeScreens::announce(uint16_t port) {
  std::lock_guard<std::mutex> lock(mutex_);
  notification_ = MVR_HOME_NOTIFICATION + std::to_string(port);
  if (notify_register_check(notification_.c_str(), &notify_) != NOTIFY_STATUS_OK) {
    logInfo("home: programs cannot be told when it shows");
    notify_ = -1;
  }
}

void HomeScreens::remember(const std::string &path) {
  std::lock_guard<std::mutex> lock(mutex_);
  path_ = path;
  std::FILE *file = std::fopen(path.c_str(), "r");
  if (!file)
    return;
  unsigned kinds[MVR_PANEL_KINDS] = {};
  uint32_t seen = 0;
  if (std::fscanf(file, "%u %u %u", &kinds[0], &kinds[1], &kinds[2]) == 3)
    for (const unsigned kind : kinds)
      seen |= kind < MVR_PANEL_KINDS ? 1u << kind : 0;
  std::fclose(file);
  if (seen == (1u << MVR_PANEL_KINDS) - 1)
    std::copy(std::begin(kinds), std::end(kinds), order_);
}

std::shared_ptr<HomePanel> HomeScreens::find(uint64_t owner) const {
  for (const auto &panel : panels_)
    if (panel->owner == owner)
      return panel;
  return nullptr;
}

HomePanel *HomeScreens::newest(uint32_t kind, bool with_picture) const {
  HomePanel *found = nullptr;
  for (const auto &panel : panels_)
    if (panel->kind == kind && (!with_picture || panel->picture) && (!found || panel->number > found->number))
      found = panel.get();
  return found;
}

bool HomeScreens::open(uint64_t owner, const mvr_panel_open_request &request) {
  if (!request.image_count || request.image_count > MVR_PANEL_IMAGES || request.width < 64 || request.height < 64 ||
      request.width > 8192 || request.height > 8192 || !(request.scale >= 0.25f && request.scale <= 4.0f) ||
      request.kind >= MVR_PANEL_KINDS)
    return false;
  std::lock_guard<std::mutex> lock(mutex_);
  if (!device_)
    return false;
  auto panel = std::make_shared<HomePanel>();
  for (uint32_t i = 0; i < request.image_count; ++i) {
    panel->images[i] = openIOSurfaceTexture(device_, request.iosurface_ids[i], MTLPixelFormatBGRA8Unorm_sRGB);
    if (!panel->images[i] || panel->images[i].width != request.width || panel->images[i].height != request.height)
      return false;
  }
  MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm_sRGB
                                                                                width:request.width
                                                                               height:request.height
                                                                            mipmapped:YES];
  td.usage = MTLTextureUsageShaderRead;
  td.storageMode = MTLStorageModePrivate;
  for (id<MTLTexture> __strong &copy : panel->copies) {
    copy = [device_ newTextureWithDescriptor:td];
    if (!copy)
      return false;
  }
  panel->owner = owner;
  panel->kind = request.kind;
  panel->width = request.width;
  panel->height = request.height;
  panel->scale = request.scale;
  panel->image_count = request.image_count;
  const auto before = find(owner);
  if (!before) {
    if (panels_.size() >= 32)
      return false;
    panel->number = ++opened_;
    panels_.push_back(panel);
    return true;
  }
  // the same program with a window of another size: it stays where it is, with its last picture until the next
  panel->number = before->kind == panel->kind ? before->number : ++opened_;
  if (before->kind == panel->kind) {
    panel->picture = before->picture;
    panel->placed = before->placed;
    panel->yaw = before->yaw;
    panel->radius = before->radius;
    panel->center_y = before->center_y;
    panel->size_w = before->size_w;
    panel->size_h = before->size_h;
    panel->fade = before->fade;
    panel->glow = before->glow;
    panel->active = before->active;
  }
  std::replace(panels_.begin(), panels_.end(), before, panel);
  return true;
}

void HomeScreens::close(uint64_t owner) {
  std::lock_guard<std::mutex> lock(mutex_);
  panels_.erase(std::remove_if(panels_.begin(), panels_.end(), [&](const auto &panel) { return panel->owner == owner; }),
                panels_.end());
  if (held_ == owner)
    held_ = 0;
}

bool HomeScreens::poll(uint64_t owner, const mvr_panel_poll_request &request, mvr_panel_poll_response &response) {
  std::unique_lock<std::mutex> lock(mutex_);
  const std::shared_ptr<HomePanel> panel = find(owner);
  if (!panel)
    return false;
  if (request.serial && request.serial != panel->serial && request.image < panel->image_count) {
    // copied here, and not read by the home itself, so that the program can draw its next picture right away; the home
    // draws on meanwhile, as only this connection's own thread touches the copy
    id<MTLTexture> copy = panel->copies[panel->next_copy];
    panel->next_copy = (panel->next_copy + 1) % 3;
    id<MTLTexture> image = panel->images[request.image];
    id<MTLCommandBuffer> cmd = [queue_ commandBuffer];
    lock.unlock();
    id<MTLBlitCommandEncoder> blit = [cmd blitCommandEncoder];
    [blit copyFromTexture:image
              sourceSlice:0
              sourceLevel:0
             sourceOrigin:MTLOriginMake(0, 0, 0)
               sourceSize:MTLSizeMake(copy.width, copy.height, 1)
                toTexture:copy
         destinationSlice:0
         destinationLevel:0
        destinationOrigin:MTLOriginMake(0, 0, 0)];
    [blit generateMipmapsForTexture:copy];
    [blit endEncoding];
    [cmd commit];
    [cmd waitUntilCompleted];
    lock.lock();
    if (cmd.status == MTLCommandBufferStatusCompleted) {
      panel->picture = copy;
      panel->serial = request.serial;
    } else {
      logInfo("home: copying a panel's picture failed on the GPU: %s", cmd.error.localizedDescription.UTF8String);
    }
  }
  response.result = MVR_OK;
  response.serial = panel->serial;
  if (drawn_ns_ && nowNs() - drawn_ns_ < kHiddenAfterNs && newest(panel->kind, false) == panel.get())
    response.flags |= MVR_PANEL_VISIBLE;
  if (newest(MVR_PANEL_GAME, false))
    response.flags |= MVR_PANEL_GAME_OPEN;
  while (!panel->events.empty() && response.event_count < MVR_PANEL_MAX_EVENTS) {
    response.events[response.event_count++] = panel->events.front();
    panel->events.pop_front();
  }
  return true;
}

std::vector<HomePanel *> HomeScreens::inOrder() const {
  std::vector<HomePanel *> row;
  for (const uint32_t kind : order_)
    if (HomePanel *panel = newest(kind, true))
      row.push_back(panel);
  return row;
}

// Where each of a row of screens goes: side by side, as seen from the middle of the home
std::vector<HomeScreens::Place> HomeScreens::places(const std::vector<HomePanel *> &row) {
  std::vector<Place> result;
  std::vector<float> half;
  float total = 0;
  for (const HomePanel *panel : row) {
    const bool game = panel->kind == MVR_PANEL_GAME;
    const float aspect = static_cast<float>(panel->height) / panel->width;
    Place place{};
    place.radius = row.size() == 1 && !game ? kNear : kFar;
    place.height = std::min((game ? kGameWidth : kWidth) * aspect, game ? kGameMaxHeight : kMaxHeight);
    place.width = place.height / aspect;
    result.push_back(place);
    half.push_back(std::atan(place.width * 0.5f / place.radius));
    total += 2 * half.back() + kGap;
  }
  if (row.empty())
    return result;
  // three have the one in the middle straight ahead; two share the view
  // the middle one of three is straight ahead, and a game beside one other; else the middle of the row is
  float at = -(total - kGap) * 0.5f;
  if (row.size() == 3)
    at = -half[1] - kGap - 2 * half[0];
  else if (row.size() == 2 && row[0]->kind == MVR_PANEL_GAME)
    at = -half[0];
  else if (row.size() == 2 && row[1]->kind == MVR_PANEL_GAME)
    at = -half[1] - kGap - 2 * half[0];
  for (size_t i = 0; i < row.size(); ++i) {
    result[i].yaw = at + half[i];
    at += 2 * half[i] + kGap;
  }
  return result;
}

// The kinds of `row` take its order; a kind that is not there now keeps its place among them
void HomeScreens::reorder(const std::vector<HomePanel *> &row) {
  size_t next = 0;
  for (uint32_t &kind : order_)
    if (std::any_of(row.begin(), row.end(), [&](const HomePanel *panel) { return panel->kind == kind; }))
      kind = 1000 + row[next++]->kind;
  for (uint32_t &kind : order_)
    kind %= 1000;
}

// The bars: taking one, carrying its screen, and the others making room
void HomeScreens::drag(const std::vector<HomePanel *> &row, const mvr_pose aim[2], const mvr_controller_state state[2],
                       uint32_t &ticks) {
  HomePanel *held = nullptr;
  for (HomePanel *panel : row)
    if (held_ && panel->owner == held_)
      held = panel;
  if (held_ && (!held || released(state[holder_]) || !(state[holder_].flags & MVR_CONTROLLER_POSE_VALID))) {
    if (held) {
      ticks |= 1u << holder_;
      if (!path_.empty()) {
        if (std::FILE *file = std::fopen(path_.c_str(), "w")) {
          std::fprintf(file, "%u %u %u\n", order_[0], order_[1], order_[2]);
          std::fclose(file);
        }
      }
    }
    held_ = 0;
    held = nullptr;
  }
  // how far around a hand points, on the arc the screens stand on
  const auto around = [&](int hand) {
    const mvr_vec3 p = aim[hand].position, d = quatRotate(aim[hand].orientation, {0, 0, -1});
    const float a = d.x * d.x + d.z * d.z, b = p.x * d.x + p.z * d.z, c = p.x * p.x + p.z * p.z - kFar * kFar;
    const float t = a < 1e-4f ? 0 : (-b + std::sqrt(std::max(b * b - a * c, 0.0f))) / a;
    return std::atan2(p.x + d.x * t, -(p.z + d.z * t));
  };
  for (int hand = 0; hand < 2; ++hand) {
    const bool now = squeezed(state[hand]), pressed = now && !squeezed_[hand];
    squeezed_[hand] = squeezed_[hand] ? !released(state[hand]) : now;
    if (held || !pressed || !(state[hand].flags & MVR_CONTROLLER_POSE_VALID))
      continue;
    for (HomePanel *panel : row) {
      float x, y, distance;
      if (!meet(*panel, aim[hand], x, y, distance) || std::fabs(x) > kHomeBarHalf + kBarReachX ||
          std::fabs(y + panel->size_h * 0.5f + kHomeBarDrop) > kBarReachY)
        continue;
      held = panel;
      held_ = panel->owner;
      holder_ = hand;
      grip_yaw_ = panel->yaw - around(hand);
      ticks |= 1u << hand;
      break;
    }
  }
  if (!held)
    return;
  held->yaw = std::clamp(around(holder_) + grip_yaw_, -2.2f, 2.2f);
  // the place in the row nearest to where it is carried; a little more than halfway, so that it does not flicker
  std::vector<HomePanel *> others;
  for (HomePanel *panel : row)
    if (panel != held)
      others.push_back(panel);
  size_t best = 0, current = std::find(row.begin(), row.end(), held) - row.begin();
  float nearest = 1e9f;
  for (size_t i = 0; i <= others.size(); ++i) {
    std::vector<HomePanel *> as = others;
    as.insert(as.begin() + i, held);
    const float off = std::fabs(places(as)[i].yaw - held->yaw) - (i == current ? 0.12f : 0.0f);
    if (off < nearest) {
      nearest = off;
      best = i;
    }
  }
  if (best != current) {
    others.insert(others.begin() + best, held);
    reorder(others);
    ticks |= 1u << holder_;
  }
}

bool HomeScreens::frame(const mvr_pose aim[2], const mvr_controller_state state[2], int64_t now, HomeUniforms &home,
                        id<MTLTexture> __strong pictures[kScreens], uint32_t &ticks) {
  std::lock_guard<std::mutex> lock(mutex_);
  const bool appeared = !drawn_ns_ || now - drawn_ns_ >= kHiddenAfterNs;
  const float elapsed = appeared ? 0.0f : std::clamp((now - drawn_ns_) / 1e9f, 0.0f, 0.1f);
  drawn_ns_ = now;
  ticks = 0;
  for (uint32_t i = 0; i < kScreens; ++i)
    pictures[i] = nil;
  if (notify_ >= 0) {
    const int64_t second = static_cast<int64_t>(clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW) / 1'000'000'000);
    if (second != told_second_) {
      notify_set_state(notify_, static_cast<uint64_t>(second));
      if (second - told_second_ > 2)
        notify_post(notification_.c_str());
      told_second_ = second;
    }
  }
  if (appeared) {
    for (const auto &panel : panels_)
      panel->appear();
    held_ = 0;
    squeezed_[0] = squeezed_[1] = true;
  }

  std::vector<HomePanel *> row = inOrder();
  for (const auto &panel : panels_) // one that another has taken the place of
    if (panel->placed && std::find(row.begin(), row.end(), panel.get()) == row.end())
      panel->appear();
  if (row.empty())
    return false;
  // a new one comes up in its place
  {
    const std::vector<Place> place = places(row);
    for (size_t i = 0; i < row.size(); ++i) {
      HomePanel &panel = *row[i];
      if (panel.placed)
        continue;
      panel.placed = true;
      panel.yaw = place[i].yaw;
      panel.radius = place[i].radius;
      panel.center_y = kCenterY;
      panel.size_w = place[i].width;
      panel.size_h = place[i].height;
    }
  }
  drag(row, aim, state, ticks);
  row = inOrder();
  HomePanel *held = nullptr;
  for (HomePanel *panel : row)
    if (held_ && panel->owner == held_)
      held = panel;
  const std::vector<Place> place = places(row);
  const float glide = 1.0f - std::exp(-elapsed * kGlide);
  for (size_t i = 0; i < row.size(); ++i) {
    HomePanel &panel = *row[i];
    if (&panel != held)
      panel.yaw += (place[i].yaw - panel.yaw) * glide;
    // one that is carried comes a little closer, in front of the others
    panel.radius += (place[i].radius * (&panel == held ? 0.9f : 1.0f) - panel.radius) * glide;
    panel.center_y = kCenterY;
    panel.size_w += (place[i].width - panel.size_w) * glide;
    panel.size_h += (place[i].height - panel.size_h) * glide;
    panel.fade = std::min(panel.fade + elapsed / kFadeSeconds, 1.0f);
  }

  // what each hand points at: the nearest window, or its bar
  const HomePanel *at_bar[2] = {};
  for (int hand = 0; hand < 2; ++hand) {
    HomePanel *nearest = nullptr;
    float nearest_distance = 1e9f;
    const bool known = state[hand].flags & MVR_CONTROLLER_POSE_VALID;
    for (HomePanel *panel : row) {
      HomePanel::Hand &h = panel->hands[hand];
      h.on = false;
      float x, y, distance;
      if (!known || !meet(*panel, aim[hand], x, y, distance))
        continue;
      h.u = x / panel->size_w + 0.5f;
      h.v = 0.5f - y / panel->size_h;
      h.distance = distance;
      const bool on = h.u >= 0 && h.u <= 1 && h.v >= 0 && h.v <= 1;
      const bool bar = !on && std::fabs(x) < kHomeBarHalf + kBarReachX &&
                       std::fabs(y + panel->size_h * 0.5f + kHomeBarDrop) < kBarReachY;
      if ((on || bar) && distance < nearest_distance) {
        nearest_distance = distance;
        nearest = panel;
        at_bar[hand] = bar ? panel : nullptr;
      }
    }
    if (held_ && holder_ == hand) {
      at_bar[hand] = held;
      continue;
    }
    // one that is pressed on a window belongs to it until it lets go
    for (HomePanel *panel : row)
      if (panel->hands[hand].down) {
        nearest = panel->hands[hand].u >= 0 && panel->hands[hand].u <= 1 && panel->hands[hand].v >= 0 &&
                          panel->hands[hand].v <= 1
                      ? panel
                      : nullptr;
        at_bar[hand] = nullptr;
      }
    if (nearest && !at_bar[hand])
      nearest->hands[hand].on = true;
  }
  for (HomePanel *panel : row)
    panel->work(state, elapsed, ticks);

  // drawn in this order: the one that is carried last, over the others
  std::stable_partition(row.begin(), row.end(), [&](const HomePanel *panel) { return panel != held; });
  float top = 0;
  for (size_t i = 0; i < row.size(); ++i) {
    HomePanel &panel = *row[i];
    const float want = &panel == held ? 1.0f : at_bar[0] == &panel || at_bar[1] == &panel ? 0.65f : 0.22f;
    panel.glow += (want - panel.glow) * (1.0f - std::exp(-elapsed * 14.0f));
    const float fade = panel.fade * panel.fade * (3 - 2 * panel.fade);
    const float s = std::sin(panel.yaw), c = std::cos(panel.yaw);
    const float app[4] = {1, kCorner, panel.size_w, panel.size_h};
    const float at[4] = {panel.radius * s, panel.center_y, -panel.radius * c, fade};
    const float turn[4] = {c, s, std::max(panel.glow, 0.01f), 0};
    std::memcpy(home.app[i], app, sizeof(app));
    std::memcpy(home.app_at[i], at, sizeof(at));
    std::memcpy(home.app_turn[i], turn, sizeof(turn));
    pictures[i] = panel.picture;
    top = std::max(top, panel.center_y + panel.size_h * 0.5f);
    for (int hand = 0; hand < 2; ++hand) {
      const HomePanel::Hand &h = panel.hands[hand];
      const bool still = h.down && panel.held_still;
      if (!h.on && !h.down && at_bar[hand] != &panel)
        continue;
      const float where[4] = {still ? panel.press_u : h.down ? std::clamp(h.u, 0.0f, 1.0f) : h.u,
                              still ? panel.press_v : h.down ? std::clamp(h.v, 0.0f, 1.0f) : h.v, h.distance,
                              h.down ? 1.0f : 0.0f};
      std::memcpy(home.app_hand[hand], where, sizeof(where));
      home.app_on[hand] = static_cast<float>(i);
    }
  }
  home.logo[2] = top + 0.17f;
  home.logo[3] = row.size() == 1 && row[0]->kind != MVR_PANEL_GAME ? -kNear : -kFar;
  return true;
}

} // namespace metalvr
