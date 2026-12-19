#import "controller_model.h"

#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>
#import <ImageIO/ImageIO.h>
#include <mach-o/dyld.h>
#include <zlib.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include "common.h"

namespace metalvr {

namespace {

NSString *const kControllerShaderSource = @R"(
#include <metal_stdlib>
using namespace metal;

struct ModelVertex {
  packed_short3 position;
  ushort part;
  packed_char4 normal;
  packed_ushort2 uv;
  packed_uchar4 color;
};

struct ControllerUniforms {
  float4 part[8][3];
  float4 glow[2];
  float4 tint;
};

struct ControllerEye {
  float4 axes[3];  // the eye's axes in the home
  float4 position; // and where it is
  float4 tangents; // left, right, up, down, with their signs
};

struct ModelOut {
  float4 position [[position]];
  float3 normal;
  float3 to_eye;
  float2 uv;
  float4 color;
  float glow;
};

vertex ModelOut controller_vertex(uint vid [[vertex_id]], const device ModelVertex *vertices [[buffer(0)]],
                                  constant ControllerUniforms &c [[buffer(1)]], constant ControllerEye &e [[buffer(2)]]) {
  const device ModelVertex &v = vertices[vid];
  const float4 p = float4(float3(short3(v.position)) * (0.25 / 32767.0), 1.0);
  const float3 n = float3(char4(v.normal).xyz) / 127.0;
  const uint part = min(uint(v.part), 7u);
  constant float4 *m = c.part[part];
  const float3 world = float3(dot(m[0], p), dot(m[1], p), dot(m[2], p));
  ModelOut out;
  out.normal = float3(dot(m[0].xyz, n), dot(m[1].xyz, n), dot(m[2].xyz, n));
  out.to_eye = e.position.xyz - world;
  const float3 view = -out.to_eye * float3x3(e.axes[0].xyz, e.axes[1].xyz, e.axes[2].xyz);
  const float l = e.tangents.x, r = e.tangents.y, u = e.tangents.z, d = e.tangents.w;
  // depth runs from 1 at 2 cm to 0 far away
  out.position = float4((2.0 * view.x + (r + l) * view.z) / (r - l), (2.0 * view.y + (u + d) * view.z) / (u - d), 0.02,
                        -view.z);
  out.uv = float2(ushort2(v.uv)) / 65535.0;
  out.color = float4(uchar4(v.color)) / 255.0;
  out.color.rgb = pow(out.color.rgb, 2.2);
  out.glow = c.glow[part >> 2][part & 3];
  return out;
}

fragment float4 controller_fragment(ModelOut in [[stage_in]], constant ControllerUniforms &c [[buffer(1)]],
                                    texture2d<float> picture [[texture(0)]], sampler s [[sampler(0)]],
                                    bool outside [[front_facing]]) {
  if (!outside)
    return float4(0.004, 0.004, 0.005, 1.0); // the dark inside of the shell, through the gaps between its parts
  float3 base = in.color.a > 0.5 ? in.color.rgb * picture.sample(s, in.uv).rgb : in.color.rgb;
  float3 v = normalize(in.to_eye), n = normalize(in.normal);
  if (dot(n, v) < 0.0)
    n = normalize(n - 1.02 * dot(n, v) * v); // a smoothed normal just past the edge
  // lit from above and behind the viewer, with the light of space from below
  const float3 key = normalize(float3(0.25, 0.85, 0.45));
  const float lambert = max(dot(n, key), 0.0), facing = max(dot(n, v), 0.0);
  const float3 ambient = mix(float3(0.10, 0.10, 0.16), float3(0.26, 0.27, 0.32), n.y * 0.5 + 0.5);
  const float shine = pow(max(dot(n, normalize(key + v)), 0.0), 40.0);
  float3 color = base * (ambient + 0.62 * lambert) + 0.10 * shine * lambert;
  color += c.tint.rgb * 0.10 * pow(1.0 - facing, 3.0);
  color += c.tint.rgb * in.glow * (0.35 + 0.30 * facing);
  return float4(color, 1.0);
}
)";

struct EyeUniforms {
  float axes[3][4];
  float position[4];
  float tangents[4];
};
static_assert(sizeof(EyeUniforms) == 80, "the shader's ControllerEye struct");

constexpr uint32_t kMagic = 0x4352564d; // "MVRC"
constexpr size_t kVertexBytes = 20;

std::string modelPath(const std::string &name) {
  NSString *file = [NSString stringWithFormat:@"%s.mvrc", name.c_str()];
  if (const char *dir = std::getenv("METALVR_CONTROLLER_MODELS"))
    return [@(dir) stringByAppendingPathComponent:file].UTF8String;
  char exe[4096];
  uint32_t size = sizeof(exe);
  if (_NSGetExecutablePath(exe, &size) != 0)
    return "";
  NSString *dir = [[@(exe) stringByResolvingSymlinksInPath] stringByDeletingLastPathComponent];
  return [[[dir stringByAppendingPathComponent:@"../share/metalvr/controllers"] stringByAppendingPathComponent:file]
             stringByStandardizingPath]
      .UTF8String;
}

id<MTLTexture> loadPicture(id<MTLDevice> device, id<MTLCommandQueue> queue, NSData *jpeg) {
  CGImageSourceRef source = CGImageSourceCreateWithData((__bridge CFDataRef)jpeg, nullptr);
  CGImageRef image = source ? CGImageSourceCreateImageAtIndex(source, 0, nullptr) : nullptr;
  if (source)
    CFRelease(source);
  if (!image)
    return nil;
  const size_t w = CGImageGetWidth(image), h = CGImageGetHeight(image);
  if (!w || !h || w > 8192 || h > 8192) {
    CGImageRelease(image);
    return nil;
  }
  std::vector<uint8_t> pixels(w * h * 4);
  CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  CGContextRef context = CGBitmapContextCreate(pixels.data(), w, h, 8, w * 4, space, kCGImageAlphaNoneSkipLast);
  CGContextDrawImage(context, CGRectMake(0, 0, w, h), image);
  CGContextRelease(context);
  CGColorSpaceRelease(space);
  CGImageRelease(image);
  MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm_sRGB
                                                                                width:w
                                                                               height:h
                                                                            mipmapped:YES];
  id<MTLTexture> texture = [device newTextureWithDescriptor:td];
  [texture replaceRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0 withBytes:pixels.data() bytesPerRow:w * 4];
  id<MTLCommandBuffer> cmd = [queue commandBuffer];
  id<MTLBlitCommandEncoder> blit = [cmd blitCommandEncoder];
  [blit generateMipmapsForTexture:texture];
  [blit endEncoding];
  [cmd commit];
  return texture;
}

constexpr float degrees(float d) { return d * 3.14159265f / 180.0f; }

// turned by `q` about `pivot`, then moved by `by`
mvr_pose about(mvr_vec3 pivot, mvr_quat q, mvr_vec3 by = {0, 0, 0}) {
  return {q, pivot - quatRotate(q, pivot) + by};
}

} // namespace

bool loadControllerModel(id<MTLDevice> device, id<MTLCommandQueue> queue, const std::string &name,
                         ControllerModel &model) {
  const std::string path = modelPath(name);
  NSData *file = [NSData dataWithContentsOfFile:@(path.c_str())];
  if (!file) {
    logInfo("home: no controller model %s", path.c_str());
    return false;
  }
  const auto *bytes = static_cast<const uint8_t *>(file.bytes);
  uint32_t header[6] = {};
  if (file.length >= sizeof(header))
    std::memcpy(header, bytes, sizeof(header));
  const uint64_t vertices = header[2], indices = header[3], mesh = header[4], picture = header[5];
  if (header[0] != kMagic || header[1] != 2 || !vertices || vertices > 1'000'000 || !indices || indices > 6'000'000 ||
      indices % 3 || sizeof(header) + mesh + picture != file.length) {
    logInfo("home: %s is not a controller model", path.c_str());
    return false;
  }
  std::vector<uint8_t> raw(vertices * kVertexBytes + indices * 4);
  uLongf size = raw.size();
  if (uncompress(raw.data(), &size, bytes + sizeof(header), mesh) != Z_OK || size != raw.size()) {
    logInfo("home: %s is damaged", path.c_str());
    return false;
  }
  const uint8_t *index_bytes = raw.data() + vertices * kVertexBytes;
  for (uint64_t i = 0; i < indices; ++i) {
    uint32_t index;
    std::memcpy(&index, index_bytes + i * 4, 4);
    if (index >= vertices) {
      logInfo("home: %s is damaged", path.c_str());
      return false;
    }
  }
  model.picture = loadPicture(device, queue, [file subdataWithRange:NSMakeRange(sizeof(header) + mesh, picture)]);
  model.vertices = [device newBufferWithBytes:raw.data() length:vertices * kVertexBytes options:0];
  model.indices = [device newBufferWithBytes:index_bytes length:indices * 4 options:0];
  model.index_count = indices;
  if (!model.picture || !model.vertices || !model.indices) {
    logInfo("home: %s could not be loaded", path.c_str());
    return false;
  }
  return true;
}

namespace {

// A controller that has a model: how its parts move, in the model's frame, for the right one; the left one is its mirror
// image, but for the Sense's, which were measured one by one
struct Kind {
  const char *file;   // the models' names without -left and -right
  const char *called; // for the log
  bool own_frame;     // its grip pose is the model's frame (what Lighthouse tracks), not OpenXR's grip on a Touch model
  bool system_button; // the system button is a part of its own, not the menu button
  mvr_vec3 into_face; // the way a button goes in
  mvr_vec3 stick_pivot, trigger_pivot; // the trigger turns about x there
  float trigger_turn;                  // degrees, squeezed
  float button, menu, click, grip;     // how far in those go, meters
};

constexpr Kind kRift = {"rift", "Oculus Touch", false, false, {0.0f, -0.773f, 0.635f},
                        {0.0015f, -0.0108f, 0.0500f}, {0.0f, -0.0215f, 0.0422f}, -15.0f,
                        0.0014f, 0.0006f, 0.0010f, 0.0028f};
constexpr Kind kRiftS = {"rifts", "Rift S's", false, false, {0.0f, -0.850f, 0.527f},
                         {0.0108f, -0.0136f, 0.0471f}, {0.0f, -0.0270f, 0.0431f}, -15.0f,
                         0.0014f, 0.0006f, 0.0010f, 0.0028f};
constexpr Kind kQuest2 = {"quest2", "Quest 2's", false, false, {0.105f, -0.796f, 0.596f},
                          {0.0010f, -0.0064f, 0.0522f}, {0.0f, -0.0276f, 0.0443f}, -15.0f,
                          0.0014f, 0.0006f, 0.0010f, 0.0028f};
constexpr Kind kQuest3 = {"quest3", "Quest 3's", false, false, {0.008f, -0.817f, 0.577f},
                          {0.0052f, -0.0053f, 0.0434f}, {0.0f, -0.0245f, 0.0375f}, -15.0f,
                          0.0014f, 0.0006f, 0.0010f, 0.0028f};
constexpr Kind kQuestPro = {"questpro", "Quest Pro's", false, false, {-0.018f, -0.849f, 0.528f},
                            {0.0040f, -0.0034f, 0.0448f}, {0.0f, -0.0245f, 0.0375f}, -15.0f,
                            0.0014f, 0.0006f, 0.0010f, 0.0028f};
constexpr Kind kIndex = {"index", "Valve Index", true, true, {0.0f, -0.909f, 0.418f},
                         {0.0124f, -0.0036f, 0.0475f}, {-0.0050f, -0.0238f, 0.0491f}, -15.0f,
                         0.0013f, 0.0005f, 0.0010f, 0.0006f};
constexpr Kind kSense = {"sense", "PlayStation VR2's", false, true, {0.0f, -0.979f, 0.206f},
                         {-0.0044f, 0.0206f, 0.0678f}, {0.0f, 0.0030f, 0.0535f}, -9.0f,
                         0.0014f, 0.0005f, 0.0010f, 0.0010f};
constexpr mvr_vec3 kSenseLeftStick = {-0.0039f, 0.0208f, 0.0653f}, kSenseLeftTrigger = {0.0f, 0.0035f, 0.0515f};

const Kind *kindOf(HomeControllers kind) {
  switch (kind) {
  case HomeControllers::Rift: return &kRift;
  case HomeControllers::RiftS: return &kRiftS;
  case HomeControllers::Quest2: return &kQuest2;
  case HomeControllers::Quest3: return &kQuest3;
  case HomeControllers::QuestPro: return &kQuestPro;
  case HomeControllers::Index: return &kIndex;
  case HomeControllers::Sense: return &kSense;
  case HomeControllers::Ring:
  case HomeControllers::Ringless: break;
  }
  return nullptr;
}

} // namespace

HomeControllers homeControllers(uint32_t headset, uint32_t controllers) {
  switch (controllers) {
  case MVR_CONTROLLERS_TOUCH:
    // the first Quest came with the Rift S's
    return headset == MVR_HEADSET_RIFT_CV1                                       ? HomeControllers::Rift
           : headset == MVR_HEADSET_RIFT_S || headset == MVR_HEADSET_QUEST_1 ? HomeControllers::RiftS
                                                                                 : HomeControllers::Quest2;
  case MVR_CONTROLLERS_TOUCH_PLUS:
    return headset == MVR_HEADSET_QUEST_PRO ? HomeControllers::QuestPro : HomeControllers::Quest3;
  case MVR_CONTROLLERS_INDEX: return HomeControllers::Index;
  case MVR_CONTROLLERS_PS_SENSE: return HomeControllers::Sense;
  case MVR_CONTROLLERS_STEAM_FRAME: return HomeControllers::Ringless;
  default: return HomeControllers::Ring;
  }
}

bool homeControllersHaveRing(HomeControllers kind) {
  return kind != HomeControllers::Ringless && kind != HomeControllers::Quest3 && kind != HomeControllers::QuestPro;
}

void poseController(HomeControllers home_kind, int hand, const mvr_pose &grip, const mvr_controller_state &state,
                    ControllerUniforms &out) {
  const Kind *known = kindOf(home_kind);
  const Kind &kind = known ? *known : kQuest3;
  const float side = hand == 0 ? 1.0f : -1.0f; // the model's +x is toward the buttons of the left one
  const auto mirrored = [&](mvr_vec3 v) { return mvr_vec3{-side * v.x, v.y, v.z}; };
  const bool left_sense = home_kind == HomeControllers::Sense && hand == 0;
  const mvr_vec3 into_face = mirrored(kind.into_face);
  const mvr_vec3 face_up = {0.0f, -into_face.z, into_face.y}; // up the face, away from the palm
  const mvr_vec3 stick_pivot = left_sense                              ? kSenseLeftStick
                               : home_kind == HomeControllers::Sense ? kind.stick_pivot
                                                                       : mirrored(kind.stick_pivot);
  const mvr_vec3 trigger_pivot = left_sense ? kSenseLeftTrigger : mirrored(kind.trigger_pivot);
  // where the OpenXR grip pose is on a Touch model
  const mvr_pose held = {quatAxisAngle({1, 0, 0}, degrees(20.6f)), {0.007f * side, -0.00183f, 0.10195f}};
  const mvr_pose model = kind.own_frame ? grip : poseMul(grip, poseInverse(held));

  const auto pressed = [&](uint32_t bits) { return (state.buttons & bits) ? 1.0f : 0.0f; };
  const auto touched = [&](uint32_t bits) { return (state.touches & bits) ? 1.0f : 0.0f; };
  const float primary = pressed(MVR_BUTTON_PRIMARY), secondary = pressed(MVR_BUTTON_SECONDARY);
  const float system = pressed(MVR_BUTTON_SYSTEM), click = pressed(MVR_BUTTON_THUMBSTICK);
  const float menu = std::max(pressed(MVR_BUTTON_MENU), kind.system_button ? 0.0f : system);
  const float x = std::clamp(state.thumbstick_x, -1.0f, 1.0f), y = std::clamp(state.thumbstick_y, -1.0f, 1.0f);
  const float trigger = std::clamp(state.trigger, 0.0f, 1.0f), squeeze = std::clamp(state.squeeze, 0.0f, 1.0f);

  // the stick leans about the face's own axes: pushed away it tips toward the front of the controller, pushed
  // right to the right
  const mvr_quat lean = quatMul(quatAxisAngle(face_up, degrees(18.0f * x)),
                                quatAxisAngle({1, 0, 0}, degrees(-18.0f * y)));
  const auto in = [&](float by) { return mvr_pose{quatIdentity(), into_face * by}; };
  const mvr_pose parts[kControllerParts] = {
      poseIdentity(),
      in(kind.button * primary),
      in(kind.button * secondary),
      in(kind.menu * menu),
      about(stick_pivot, lean, into_face * (kind.click * click)),
      about(trigger_pivot, quatAxisAngle({1, 0, 0}, degrees(kind.trigger_turn * trigger))),
      {quatIdentity(), {-kind.grip * side * squeeze, 0.0f, 0.0f}},
      in(kind.menu * system),
  };
  for (int i = 0; i < kControllerParts; ++i) {
    const mvr_pose p = poseMul(model, parts[i]);
    const mvr_vec3 a = quatRotate(p.orientation, {1, 0, 0}), b = quatRotate(p.orientation, {0, 1, 0}),
                   c = quatRotate(p.orientation, {0, 0, 1});
    const float rows[3][4] = {{a.x, b.x, c.x, p.position.x}, {a.y, b.y, c.y, p.position.y}, {a.z, b.z, c.z, p.position.z}};
    std::memcpy(out.part[i], rows, sizeof(rows));
  }
  out.glow[0] = 0;
  out.glow[1] = std::max(primary, 0.3f * touched(MVR_BUTTON_PRIMARY));
  out.glow[2] = std::max(secondary, 0.3f * touched(MVR_BUTTON_SECONDARY));
  out.glow[3] = menu;
  out.glow[4] = std::max({click, std::min(std::hypot(x, y), 1.0f) * 0.6f, 0.3f * touched(MVR_BUTTON_THUMBSTICK)});
  out.glow[5] = std::max(trigger, 0.15f * touched(MVR_BUTTON_TRIGGER));
  out.glow[6] = squeeze;
  out.glow[7] = system;
  const float tint[2][4] = {{0.25f, 0.55f, 1.00f, 0}, {0.72f, 0.38f, 1.00f, 0}};
  std::memcpy(out.tint, tint[hand], sizeof(out.tint));
}

bool ControllerModels::setUp(id<MTLDevice> device, id<MTLCommandQueue> queue, MTLPixelFormat color) {
  device_ = device;
  queue_ = queue;
  color_ = color;
  NSError *error = nil;
  id<MTLLibrary> library = [device_ newLibraryWithSource:kControllerShaderSource options:nil error:&error];
  MTLRenderPipelineDescriptor *desc = [MTLRenderPipelineDescriptor new];
  desc.vertexFunction = [library newFunctionWithName:@"controller_vertex"];
  desc.fragmentFunction = [library newFunctionWithName:@"controller_fragment"];
  desc.colorAttachments[0].pixelFormat = color;
  desc.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
  desc.rasterSampleCount = kSamples;
  pipeline_ = library ? [device_ newRenderPipelineStateWithDescriptor:desc error:&error] : nil;
  if (!pipeline_) {
    logInfo("home: the controllers' models cannot be drawn: %s", error.localizedDescription.UTF8String);
    return false;
  }
  MTLDepthStencilDescriptor *depth = [MTLDepthStencilDescriptor new];
  depth.depthCompareFunction = MTLCompareFunctionGreater;
  depth.depthWriteEnabled = YES;
  depth_state_ = [device_ newDepthStencilStateWithDescriptor:depth];
  MTLSamplerDescriptor *sampler = [MTLSamplerDescriptor new];
  sampler.minFilter = MTLSamplerMinMagFilterLinear;
  sampler.magFilter = MTLSamplerMinMagFilterLinear;
  sampler.mipFilter = MTLSamplerMipFilterLinear;
  sampler.maxAnisotropy = 4;
  sampler_ = [device_ newSamplerStateWithDescriptor:sampler];
  return true;
}

bool ControllerModels::have(HomeControllers kind) {
  const Kind *known = kindOf(kind);
  if (!pipeline_ || !known)
    return false;
  Pair &p = pair(kind);
  if (!p.tried) {
    p.tried = true;
    const std::string name = known->file;
    p.have = loadControllerModel(device_, queue_, name + "-left", p.hand[0]) &&
             loadControllerModel(device_, queue_, name + "-right", p.hand[1]);
    if (p.have)
      logInfo("home: with the %s controllers", known->called);
  }
  return p.have;
}

void ControllerModels::draw(id<MTLRenderCommandEncoder> enc, HomeControllers kind, const ControllerEye eyes[2],
                            const bool shown[2], const ControllerUniforms held[2]) {
  if (!have(kind) || (!shown[0] && !shown[1]))
    return;
  [enc setRenderPipelineState:pipeline_];
  [enc setDepthStencilState:depth_state_];
  [enc setFrontFacingWinding:MTLWindingCounterClockwise];
  [enc setFragmentSamplerState:sampler_ atIndex:0];
  for (int eye = 0; eye < 2; ++eye) {
    const ControllerEye &e = eyes[eye];
    const mvr_vec3 x = quatRotate(e.pose.orientation, {1, 0, 0}), y = quatRotate(e.pose.orientation, {0, 1, 0}),
                   z = quatRotate(e.pose.orientation, {0, 0, 1});
    const EyeUniforms u = {{{x.x, x.y, x.z, 0}, {y.x, y.y, y.z, 0}, {z.x, z.y, z.z, 0}},
                           {e.pose.position.x, e.pose.position.y, e.pose.position.z, 1},
                           {e.tangents[0], e.tangents[1], e.tangents[2], e.tangents[3]}};
    [enc setViewport:e.viewport];
    [enc setScissorRect:MTLScissorRect{static_cast<NSUInteger>(e.viewport.originX),
                                       static_cast<NSUInteger>(e.viewport.originY),
                                       static_cast<NSUInteger>(e.viewport.width),
                                       static_cast<NSUInteger>(e.viewport.height)}];
    [enc setVertexBytes:&u length:sizeof(u) atIndex:2];
    for (int hand = 0; hand < 2; ++hand) {
      if (!shown[hand])
        continue;
      const ControllerModel &model = pair(kind).hand[hand];
      [enc setVertexBuffer:model.vertices offset:0 atIndex:0];
      [enc setVertexBytes:&held[hand] length:sizeof(held[hand]) atIndex:1];
      [enc setFragmentBytes:&held[hand] length:sizeof(held[hand]) atIndex:1];
      [enc setFragmentTexture:model.picture atIndex:0];
      [enc drawIndexedPrimitives:MTLPrimitiveTypeTriangle
                      indexCount:model.index_count
                       indexType:MTLIndexTypeUInt32
                     indexBuffer:model.indices
               indexBufferOffset:0];
    }
  }
}

id<MTLTexture> ControllerModels::drawAlone(id<MTLCommandBuffer> cmd, HomeControllers kind, const ControllerEye eyes[2],
                                           const bool shown[2], const ControllerUniforms held[2], uint32_t eye_width,
                                           uint32_t eye_height) {
  if (!have(kind) || !eye_width || !eye_height)
    return nil;
  if (!alone_ || alone_.width != eye_width * 2 || alone_.height != eye_height) {
    MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:color_
                                                                                  width:eye_width * 2
                                                                                 height:eye_height
                                                                              mipmapped:NO];
    td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
    td.storageMode = MTLStorageModePrivate;
    alone_ = [device_ newTextureWithDescriptor:td];
    td.textureType = MTLTextureType2DMultisample;
    td.sampleCount = kSamples;
    td.usage = MTLTextureUsageRenderTarget;
    td.storageMode = MTLStorageModeMemoryless;
    samples_ = [device_ newTextureWithDescriptor:td];
    td.pixelFormat = MTLPixelFormatDepth32Float;
    depth_ = [device_ newTextureWithDescriptor:td];
    if (!alone_ || !samples_ || !depth_) {
      alone_ = nil;
      return nil;
    }
  }
  ControllerEye here[2] = {eyes[0], eyes[1]};
  for (int eye = 0; eye < 2; ++eye)
    here[eye].viewport = {static_cast<double>(eye * eye_width), 0, static_cast<double>(eye_width),
                          static_cast<double>(eye_height), 0, 1};
  MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
  pass.colorAttachments[0].texture = samples_;
  pass.colorAttachments[0].resolveTexture = alone_;
  pass.colorAttachments[0].loadAction = MTLLoadActionClear;
  pass.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 0);
  pass.colorAttachments[0].storeAction = MTLStoreActionMultisampleResolve;
  pass.depthAttachment.texture = depth_;
  pass.depthAttachment.loadAction = MTLLoadActionClear;
  pass.depthAttachment.clearDepth = 0;
  pass.depthAttachment.storeAction = MTLStoreActionDontCare;
  id<MTLRenderCommandEncoder> enc = [cmd renderCommandEncoderWithDescriptor:pass];
  draw(enc, kind, here, shown, held);
  [enc endEncoding];
  return alone_;
}

} // namespace metalvr
