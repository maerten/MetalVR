// Controllers as textured models, for the home: the Touch controllers of each Rift and Quest, Valve's Index controllers
// and the PlayStation VR2's Sense.
#pragma once

#import <Metal/Metal.h>

#include <string>

#include "metalvr_math.h"
#include "metalvr_protocol.h"

namespace metalvr {

// share/metalvr/controllers/<name>.mvrc. The file, little-endian:
//   uint32 "MVRC", version 2, vertices, indices, bytes of the mesh, bytes of the picture
//   the mesh, deflated: 20 bytes a vertex (int16 position[3] in 0.25 m / 32767; uint16 part; int8 normal[4]; uint16
//     uv[2]; uint8 colour[4], whose alpha is 255 where the picture is multiplied in), then uint32 indices
//   the picture, a JPEG
// Positions are in the frame SteamVR's models of these controllers have (+y up, the handle toward +z). The parts are
// the ones that move: 0 body, 1 A or X (cross or square), 2 B or Y (circle or triangle), 3 menu or Meta (Options or
// Create), 4 thumbstick, 5 trigger, 6 grip, 7 the PS button or the Index's system button.
constexpr int kControllerParts = 8;

// How the home shows the controllers: the built-in shape with or without a tracking ring, or a model of its own
enum class HomeControllers { Ring, Ringless, Rift, RiftS, Quest2, Quest3, QuestPro, Index, Sense };
constexpr int kHomeControllers = static_cast<int>(HomeControllers::Sense) + 1;

// The ones to show for a headset (mvr_headset) with those controllers (mvr_controller_kind)
HomeControllers homeControllers(uint32_t headset, uint32_t controllers);

// The built-in shape that stands in for a model that is not there: whether it has a tracking ring
bool homeControllersHaveRing(HomeControllers kind);

struct ControllerModel {
  id<MTLBuffer> vertices = nil, indices = nil;
  id<MTLTexture> picture = nil;
  NSUInteger index_count = 0;
};

struct ControllerUniforms {
  float part[kControllerParts][3][4]; // each part's place in the home, as the rows of a 3x4 matrix
  float glow[8];                      // how lit up each part is
  float tint[4];
};
static_assert(sizeof(ControllerUniforms) == 432, "the shader's ControllerUniforms struct");

// Reads the model named `name` from share/metalvr/controllers beside the directory metalvrd is in, or from the
// directory in METALVR_CONTROLLER_MODELS. False, with the reason logged, when it is not there or not whole.
bool loadControllerModel(id<MTLDevice> device, id<MTLCommandQueue> queue, const std::string &name,
                         ControllerModel &model);

// Where the parts of hand `hand` (0 left, 1 right) are, with the controller held at `grip` (its OpenXR grip pose, in
// the home) and its buttons, triggers and stick as `state` says.
void poseController(HomeControllers kind, int hand, const mvr_pose &grip, const mvr_controller_state &state,
                    ControllerUniforms &out);

// An eye the models are drawn for: where it is in the home, the tangents of its view (left, right, up, down, with
// their signs), and its part of the picture
struct ControllerEye {
  mvr_pose pose;
  float tangents[4];
  MTLViewport viewport;
};

// Draws the controllers that have models.
class ControllerModels {
public:
  static constexpr NSUInteger kSamples = 4;

  // `color` is what the passes given to draw() have; they have kSamples samples and a Depth32Float depth, cleared to 0
  bool setUp(id<MTLDevice> device, id<MTLCommandQueue> queue, MTLPixelFormat color);

  // Whether there are models of `kind`; they are read the first time they are asked for
  bool have(HomeControllers kind);

  // The controllers whose `shown` is set, as poseController placed them, in front of what the pass has
  void draw(id<MTLRenderCommandEncoder> enc, HomeControllers kind, const ControllerEye eyes[2], const bool shown[2],
            const ControllerUniforms held[2]);

  // The same by themselves, on nothing, in a picture with both eyes side by side: its colour is multiplied by how much
  // they cover. Null when that fails. The next call draws into the same picture.
  id<MTLTexture> drawAlone(id<MTLCommandBuffer> cmd, HomeControllers kind, const ControllerEye eyes[2],
                           const bool shown[2], const ControllerUniforms held[2], uint32_t eye_width,
                           uint32_t eye_height);

private:
  struct Pair {
    bool tried = false, have = false;
    ControllerModel hand[2];
  };
  Pair &pair(HomeControllers kind) { return pairs_[static_cast<int>(kind)]; }

  id<MTLDevice> device_ = nil;
  id<MTLCommandQueue> queue_ = nil;
  MTLPixelFormat color_ = MTLPixelFormatInvalid;
  id<MTLRenderPipelineState> pipeline_ = nil;
  id<MTLDepthStencilState> depth_state_ = nil;
  id<MTLSamplerState> sampler_ = nil;
  id<MTLTexture> alone_ = nil, samples_ = nil, depth_ = nil;
  Pair pairs_[kHomeControllers];
};

} // namespace metalvr
