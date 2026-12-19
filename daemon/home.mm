#import "home.h"

#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>
#import <ImageIO/ImageIO.h>
#include <mach-o/dyld.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include "common.h"
#include "home_panel.h"
#include "home_shader.h"
#include "metalvr_math.h"

namespace metalvr {

namespace {

// Kept out of home_shader.h: the space drawn into a cube map, and an eye's picture with no lens to correct for
NSString *const kStreamShaderSource = @R"(
struct StreamEye {
  float4 to_home[3]; // the eye's axes in the home
  float4 to_sky[3];  // the home's axes in tracking space, where the space stays put
  float4 tangents;   // left, right, up, down, with their signs
  float4 viewport;   // x, y, width, height in pixels
  uint eye;
};

struct StreamOut {
  float4 position [[position]];
};

vertex StreamOut stream_fullscreen(uint vid [[vertex_id]]) {
  float2 p = float2((vid << 1) & 2, vid & 2);
  StreamOut out;
  out.position = float4(p * 2.0 - 1.0, 0.0, 1.0);
  return out;
}

fragment float4 stream_sky(StreamOut in [[stage_in]], constant uint2 &face_size [[buffer(0)]]) {
  float3 sum = float3(0.0);
  for (int i = 0; i < 4; ++i) { // the stars are smaller than a pixel
    float2 p = (in.position.xy - 0.25 + 0.5 * float2(i & 1, i >> 1)) / float(face_size.y) * 2.0 - 1.0;
    float3 w;
    switch (face_size.x) {
    case 0: w = float3(1.0, -p.y, -p.x); break;
    case 1: w = float3(-1.0, -p.y, p.x); break;
    case 2: w = float3(p.x, 1.0, p.y); break;
    case 3: w = float3(p.x, -1.0, -p.y); break;
    case 4: w = float3(p.x, -p.y, 1.0); break;
    default: w = float3(-p.x, -p.y, -1.0); break;
    }
    sum += space_color(normalize(w));
  }
  return float4(sum * 0.25, 1.0);
}

fragment float4 stream_home(StreamOut in [[stage_in]], constant StreamEye &e [[buffer(0)]],
                            constant Home &home [[buffer(1)]], texture2d<float> logo [[texture(0)]],
                            texturecube<float> sky [[texture(1)]], array<texture2d<float>, 3> apps [[texture(2)]],
                            sampler s [[sampler(0)]]) {
  float2 uv = (in.position.xy - e.viewport.xy) / e.viewport.zw;
  float3 view = float3(mix(e.tangents.x, e.tangents.y, uv.x), mix(e.tangents.z, e.tangents.w, uv.y), -1.0);
  float3 dir = normalize(float3x3(e.to_home[0].xyz, e.to_home[1].xyz, e.to_home[2].xyz) * view);
  float3 far = float3x3(e.to_sky[0].xyz, e.to_sky[1].xyz, e.to_sky[2].xyz) * dir;
  const float3 origin = home.eye[e.eye].xyz;
  float3 color = sky.sample(s, far, level(0.0)).rgb;
  float4 panel = logo_panel(origin, dir, home, logo, s);
  color = mix(color, panel.rgb, panel.a);
  float4 window = app_panels(origin, dir, home, apps);
  color = mix(color, window.rgb, window.a);
  float4 hand = hands(origin, dir, home);
  color = mix(color, hand.rgb, hand.a);
  return float4(color, 1.0);
}
)";

struct StreamEyeUniforms {
  float to_home[3][4];
  float to_sky[3][4];
  float tangents[4];
  float viewport[4];
  uint32_t eye;
  uint32_t pad[3];
};
static_assert(sizeof(StreamEyeUniforms) == 144, "the shader's StreamEye struct");

constexpr NSUInteger kSamples = ControllerModels::kSamples; // for the edges of the controllers' models

constexpr uint32_t kSkyFace = 2048; // about the pixels per degree of a Quest 3's picture

void axes(mvr_quat q, float out[3][4]) {
  const mvr_vec3 x = quatRotate(q, {1, 0, 0}), y = quatRotate(q, {0, 1, 0}), z = quatRotate(q, {0, 0, 1});
  const float columns[3][4] = {{x.x, x.y, x.z, 0}, {y.x, y.y, y.z, 0}, {z.x, z.y, z.z, 0}};
  std::memcpy(out, columns, sizeof(columns));
}

} // namespace

id<MTLTexture> loadHomeLogo(id<MTLDevice> device, std::string path) {
  if (path.empty()) {
    char exe[4096];
    uint32_t size = sizeof(exe);
    if (_NSGetExecutablePath(exe, &size) == 0) {
      NSString *dir = [[[NSString stringWithUTF8String:exe] stringByResolvingSymlinksInPath]
          stringByDeletingLastPathComponent];
      path = [[dir stringByAppendingPathComponent:@"../share/metalvr/home-logo.png"] stringByStandardizingPath]
                 .UTF8String;
    }
  }
  if (path.empty() || ![[NSFileManager defaultManager] fileExistsAtPath:@(path.c_str())])
    return nil;
  CGImageSourceRef source =
      CGImageSourceCreateWithURL((__bridge CFURLRef)[NSURL fileURLWithPath:@(path.c_str())], nullptr);
  CGImageRef image = source ? CGImageSourceCreateImageAtIndex(source, 0, nullptr) : nullptr;
  if (source)
    CFRelease(source);
  if (!image) {
    logInfo("cannot read the home logo %s", path.c_str());
    return nil;
  }
  const size_t w = CGImageGetWidth(image), h = CGImageGetHeight(image);
  std::vector<uint8_t> pixels(w * h * 4);
  CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  CGContextRef context = CGBitmapContextCreate(pixels.data(), w, h, 8, w * 4, space,
                                               kCGImageAlphaPremultipliedLast);
  CGContextDrawImage(context, CGRectMake(0, 0, w, h), image);
  CGContextRelease(context);
  CGColorSpaceRelease(space);
  CGImageRelease(image);
  MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm_sRGB
                                                                                width:w
                                                                               height:h
                                                                            mipmapped:NO];
  id<MTLTexture> texture = [device newTextureWithDescriptor:td];
  [texture replaceRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0 withBytes:pixels.data() bytesPerRow:w * 4];
  logInfo("home logo %s (%zux%zu)", path.c_str(), w, h);
  return texture;
}

StreamedHome::StreamedHome(id<MTLDevice> device, const std::string &logo) : device_(device) {
  queue_ = [device_ newCommandQueue];
  queue_.label = @"metalvr-home";
  NSString *source = [NSString stringWithFormat:@"#include <metal_stdlib>\nusing namespace metal;\n%@%@",
                                                kHomeShaderSource, kStreamShaderSource];
  NSError *error = nil;
  id<MTLLibrary> library = [device_ newLibraryWithSource:source options:nil error:&error];
  if (!library) {
    logInfo("home: shader compile failed: %s", error.localizedDescription.UTF8String);
    return;
  }
  MTLRenderPipelineDescriptor *desc = [MTLRenderPipelineDescriptor new];
  desc.vertexFunction = [library newFunctionWithName:@"stream_fullscreen"];
  desc.fragmentFunction = [library newFunctionWithName:@"stream_sky"];
  desc.colorAttachments[0].pixelFormat = MTLPixelFormatRG11B10Float;
  sky_pipeline_ = [device_ newRenderPipelineStateWithDescriptor:desc error:&error];
  desc.fragmentFunction = [library newFunctionWithName:@"stream_home"];
  desc.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm_sRGB;
  desc.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
  desc.rasterSampleCount = kSamples;
  id<MTLRenderPipelineState> home = sky_pipeline_ ? [device_ newRenderPipelineStateWithDescriptor:desc error:&error]
                                                  : nil;
  if (!home) {
    logInfo("home: no pipeline: %s", error.localizedDescription.UTF8String);
    return;
  }
  behind_ = [device_ newDepthStencilStateWithDescriptor:[MTLDepthStencilDescriptor new]];
  models_.setUp(device_, queue_, MTLPixelFormatBGRA8Unorm_sRGB);
  MTLSamplerDescriptor *sampler = [MTLSamplerDescriptor new];
  sampler.minFilter = MTLSamplerMinMagFilterLinear;
  sampler.magFilter = MTLSamplerMinMagFilterLinear;
  sampler.sAddressMode = MTLSamplerAddressModeClampToEdge;
  sampler.tAddressMode = MTLSamplerAddressModeClampToEdge;
  sampler_ = [device_ newSamplerStateWithDescriptor:sampler];
  MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                width:1
                                                                               height:1
                                                                            mipmapped:NO];
  blank_ = [device_ newTextureWithDescriptor:td];
  const uint32_t black = 0xff000000;
  [blank_ replaceRegion:MTLRegionMake2D(0, 0, 1, 1) mipmapLevel:0 withBytes:&black bytesPerRow:4];
  logo_ = loadHomeLogo(device_, logo);
  if (!logo_)
    logInfo("home: no logo (share/metalvr/home-logo.png)");
  pipeline_ = home;
}

StreamedHome::~StreamedHome() = default;

bool StreamedHome::bakeSky() {
  MTLTextureDescriptor *td = [MTLTextureDescriptor textureCubeDescriptorWithPixelFormat:MTLPixelFormatRG11B10Float
                                                                                   size:kSkyFace
                                                                              mipmapped:NO];
  td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
  td.storageMode = MTLStorageModePrivate;
  id<MTLTexture> sky = [device_ newTextureWithDescriptor:td];
  if (!sky)
    return false;
  const int64_t begin = nowNs();
  for (uint32_t face = 0; face < 6; ++face) {
    // a command buffer each, so that a slow GPU's watchdog has nothing to say
    id<MTLCommandBuffer> cmd = [queue_ commandBuffer];
    MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
    pass.colorAttachments[0].texture = sky;
    pass.colorAttachments[0].slice = face;
    pass.colorAttachments[0].loadAction = MTLLoadActionDontCare;
    pass.colorAttachments[0].storeAction = MTLStoreActionStore;
    id<MTLRenderCommandEncoder> enc = [cmd renderCommandEncoderWithDescriptor:pass];
    [enc setRenderPipelineState:sky_pipeline_];
    const uint32_t face_size[2] = {face, kSkyFace};
    [enc setFragmentBytes:face_size length:sizeof(face_size) atIndex:0];
    [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    [enc endEncoding];
    [cmd commit];
    [cmd waitUntilCompleted];
    if (cmd.status == MTLCommandBufferStatusError) {
      logInfo("home: drawing the sky failed on the GPU: %s", cmd.error.localizedDescription.UTF8String);
      return false;
    }
  }
  sky_ = sky;
  logDebug("home: the sky is drawn (%.0f ms)", (nowNs() - begin) / 1e6);
  return true;
}

// Where the logo hangs. It goes in front of the head when the home appears. The headset may be lying on a desk then,
// and be put on later or recentered, so it comes to the front again once the head has been turned well away from it,
// or been somewhere else, for a while. The space around does not move with it: the logo is out of sight when it goes.
void StreamedHome::place(const mvr_tracking_response &tracking) {
  const int64_t now = nowNs();
  if (placed_) {
    const mvr_vec3 ahead = quatRotate(tracking.head.orientation, {0, 0, -1});
    const mvr_vec3 logo = quatRotate(origin_.orientation, {0, 0, -1});
    const mvr_vec3 from = tracking.head.position - origin_.position;
    const float turned = ahead.x * logo.x + ahead.y * logo.y + ahead.z * logo.z; // the cosine
    const bool astray = turned < -0.2f || std::fabs(from.y) > 0.35f || std::hypot(from.x, from.z) > 1.2f;
    if (!astray) {
      astray_since_ns_ = 0;
      return;
    }
    if (!astray_since_ns_)
      astray_since_ns_ = now;
    if (now - astray_since_ns_ < 2'500'000'000)
      return;
  }
  origin_.orientation = quatYawOnly(tracking.head.orientation);
  origin_.position = tracking.head.position;
  astray_since_ns_ = 0;
  placed_ = true;
}

bool StreamedHome::draw(const mvr_tracking_response &tracking, uint32_t eye_width, uint32_t eye_height,
                        HomeControllers controllers, ComposeFrame &frame) {
  if (!pipeline_ || failed_ || !eye_width || !eye_height)
    return false;
  if (!sky_ && !bakeSky()) {
    failed_ = true;
    return false;
  }
  if (!target_ || target_.width != eye_width * 2 || target_.height != eye_height) {
    MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm_sRGB
                                                                                  width:eye_width * 2
                                                                                 height:eye_height
                                                                              mipmapped:NO];
    td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
    td.storageMode = MTLStorageModePrivate;
    target_ = [device_ newTextureWithDescriptor:td];
    td.textureType = MTLTextureType2DMultisample;
    td.sampleCount = kSamples;
    td.usage = MTLTextureUsageRenderTarget;
    td.storageMode = MTLStorageModeMemoryless;
    samples_ = [device_ newTextureWithDescriptor:td];
    td.pixelFormat = MTLPixelFormatDepth32Float;
    depth_ = [device_ newTextureWithDescriptor:td];
    if (!target_ || !samples_ || !depth_) {
      target_ = nil;
      return false;
    }
  }
  place(tracking);
  const mvr_pose to_home = poseInverse(origin_);

  HomeUniforms home{};
  axes(quatIdentity(), home.columns);
  if (logo_) {
    home.logo[0] = 1;
    home.logo[1] = static_cast<float>(logo_.height) / logo_.width;
  }
  const bool with_models = models_.have(controllers);
  home.passthrough[3] = with_models ? 2 : homeControllersHaveRing(controllers) ? 0 : 1;
  ControllerUniforms held[2]{};
  bool shown[2] = {};
  mvr_pose aims[2]{};
  for (int hand = 0; hand < 2; ++hand) {
    const mvr_controller_state &c = tracking.controllers[hand];
    if (!(c.flags & MVR_CONTROLLER_POSE_VALID))
      continue;
    if (with_models) {
      shown[hand] = true;
      poseController(controllers, hand, poseMul(to_home, c.grip), c, held[hand]);
    }
    // the aim pose is the controller's own frame, which the model is built in
    const mvr_pose aim = aims[hand] = poseMul(to_home, c.aim);
    float hand_axes[3][4];
    axes(aim.orientation, hand_axes);
    const float values[3][4] = {
        {aim.position.x, aim.position.y, aim.position.z, 0},
        {c.thumbstick_x, c.thumbstick_y, c.trigger, c.squeeze},
        {static_cast<float>(c.buttons), static_cast<float>(c.touches), 1, hand == 0 ? -1.0f : 1.0f}};
    std::memcpy(home.hand_pos[hand], values[0], sizeof(values[0]));
    std::memcpy(home.hand_x[hand], hand_axes[0], sizeof(hand_axes[0]));
    std::memcpy(home.hand_y[hand], hand_axes[1], sizeof(hand_axes[1]));
    std::memcpy(home.hand_z[hand], hand_axes[2], sizeof(hand_axes[2]));
    std::memcpy(home.hand_in0[hand], values[1], sizeof(values[1]));
    std::memcpy(home.hand_in1[hand], values[2], sizeof(values[2]));
  }
  id<MTLTexture> apps[HomeScreens::kScreens];
  HomeScreens::shared().frame(aims, tracking.controllers, nowNs(), home, apps, ticks_);
  StreamEyeUniforms eyes[2]{};
  ControllerEye model_eyes[2]{};
  for (int eye = 0; eye < 2; ++eye) {
    const mvr_pose pose = poseMul(to_home, tracking.views[eye].pose);
    const mvr_fov &fov = tracking.views[eye].fov;
    home.eye[eye][0] = pose.position.x;
    home.eye[eye][1] = pose.position.y;
    home.eye[eye][2] = pose.position.z;
    StreamEyeUniforms &u = eyes[eye];
    axes(pose.orientation, u.to_home);
    axes(origin_.orientation, u.to_sky);
    u.tangents[0] = std::tan(fov.left);
    u.tangents[1] = std::tan(fov.right);
    u.tangents[2] = std::tan(fov.up);
    u.tangents[3] = std::tan(fov.down);
    u.viewport[0] = static_cast<float>(eye * eye_width);
    u.viewport[2] = static_cast<float>(eye_width);
    u.viewport[3] = static_cast<float>(eye_height);
    u.eye = static_cast<uint32_t>(eye);
    model_eyes[eye].pose = pose;
    std::memcpy(model_eyes[eye].tangents, u.tangents, sizeof(u.tangents));
    model_eyes[eye].viewport = {static_cast<double>(eye * eye_width), 0, static_cast<double>(eye_width),
                                static_cast<double>(eye_height), 0, 1};
  }

  id<MTLCommandBuffer> cmd = [queue_ commandBuffer];
  MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
  pass.colorAttachments[0].texture = samples_;
  pass.colorAttachments[0].resolveTexture = target_;
  pass.colorAttachments[0].loadAction = MTLLoadActionDontCare;
  pass.colorAttachments[0].storeAction = MTLStoreActionMultisampleResolve;
  pass.depthAttachment.texture = depth_;
  pass.depthAttachment.loadAction = MTLLoadActionClear;
  pass.depthAttachment.clearDepth = 0;
  pass.depthAttachment.storeAction = MTLStoreActionDontCare;
  id<MTLRenderCommandEncoder> enc = [cmd renderCommandEncoderWithDescriptor:pass];
  [enc setRenderPipelineState:pipeline_];
  [enc setDepthStencilState:behind_];
  [enc setFragmentTexture:(logo_ ?: blank_) atIndex:0];
  [enc setFragmentTexture:sky_ atIndex:1];
  for (uint32_t i = 0; i < HomeScreens::kScreens; ++i)
    [enc setFragmentTexture:(apps[i] ?: blank_) atIndex:2 + i];
  [enc setFragmentSamplerState:sampler_ atIndex:0];
  [enc setFragmentBytes:&home length:sizeof(home) atIndex:1];
  for (int eye = 0; eye < 2; ++eye) {
    [enc setViewport:MTLViewport{static_cast<double>(eye * eye_width), 0, static_cast<double>(eye_width),
                                 static_cast<double>(eye_height), 0, 1}];
    [enc setScissorRect:MTLScissorRect{eye * static_cast<NSUInteger>(eye_width), 0, eye_width, eye_height}];
    [enc setFragmentBytes:&eyes[eye] length:sizeof(eyes[eye]) atIndex:0];
    [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
  }
  models_.draw(enc, controllers, model_eyes, shown, held);
  [enc endEncoding];
  [cmd commit];
  [cmd waitUntilCompleted];
  if (cmd.status == MTLCommandBufferStatusError) {
    logInfo("home: drawing failed on the GPU: %s", cmd.error.localizedDescription.UTF8String);
    failed_ = true;
    return false;
  }

  ComposeLayer layer;
  layer.type = MVR_LAYER_PROJECTION;
  frame = {};
  for (int eye = 0; eye < 2; ++eye) {
    layer.views[eye].texture = target_;
    layer.views[eye].rect = {static_cast<int32_t>(eye * eye_width), 0, static_cast<int32_t>(eye_width),
                             static_cast<int32_t>(eye_height)};
    frame.eye_pose[eye] = tracking.views[eye].pose;
    frame.eye_fov[eye] = tracking.views[eye].fov;
  }
  frame.head_pose = tracking.head;
  frame.layers.push_back(layer);
  return true;
}

} // namespace metalvr
