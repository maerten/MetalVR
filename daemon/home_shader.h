// The home's scene as Metal source: deep space all around, the logo ahead, and the controllers in the
// hands. A headset on the Mac's own display draws it through its lens
// correction (driver_rift.mm); a streamed one gets it as video (home.mm).
#pragma once

#import <Foundation/Foundation.h>

#include <cstdint>

namespace metalvr {

// The bar a program's window is moved by (app_panels): half its length, and how far under the window it is, meters
constexpr float kHomeBarHalf = 0.21f, kHomeBarDrop = 0.065f;

// needs metal_stdlib and "using namespace metal" in front of it
inline NSString *const kHomeShaderSource = @R"(
// ---- the home: deep space all around and the logo ahead ----

struct Home {
  float4 columns[3]; // head to world
  float4 eye[2];     // each eye's position in the world, meters (the head is at the origin)
  float4 logo;       // x: 1 when there is a logo; y: its height over its width; over a window, z: how high it hangs and
                     // w: how far away (0: no window, and it hangs in the middle)
  float4 passthrough; // x: 1 when the headset's cameras are shown; y: the tangent of their half field of view;
                      // z: 1 when the picture holds both eyes side by side; w: 1 for controllers without a ring, 2 for
                      // ones drawn elsewhere (only the line they point along is)
  // each Touch controller, in the world with the head at the origin: where it is, its three axes, and its inputs.
  // hand_in0 is the thumbstick's x and y, the trigger and the grip; hand_in1 is the buttons pressed and touched
  // (mvr_button bits), 1 when the controller is on, and -1 for the left hand or 1 for the right
  float4 hand_pos[2];
  float4 hand_x[2];
  float4 hand_y[2];
  float4 hand_z[2];
  float4 hand_in0[2];
  float4 hand_in1[2];
  // the programs' windows (home_panel.h), the one in front last. Of each: 1 when there is one, its corners' radius, its
  // width and height; its middle and how far it has faded in; the cosine and sine of how far it is turned, and how
  // brightly the bar under it glows. Then of each controller: where it points on a window (u, v), how far away that is
  // (0: elsewhere), and 1 while it is pressed; and the number of that window
  float4 app[3];
  float4 app_at[3];
  float4 app_turn[3];
  float4 app_hand[2];
  float4 app_on;
  uint test_scene;
};

static float hash13(float3 p) {
  p = fract(p * 0.1031);
  p += dot(p, p.zyx + 31.32);
  return fract((p.x + p.y) * p.z);
}

static float3 hash33(float3 p) {
  p = fract(p * float3(0.1031, 0.1030, 0.0973));
  p += dot(p, p.yxz + 33.33);
  return fract((p.xxy + p.yxx) * p.zyx);
}

static float noise3(float3 p) {
  float3 i = floor(p), f = fract(p);
  f = f * f * (3.0 - 2.0 * f);
  float n000 = hash13(i), n100 = hash13(i + float3(1, 0, 0)), n010 = hash13(i + float3(0, 1, 0));
  float n110 = hash13(i + float3(1, 1, 0)), n001 = hash13(i + float3(0, 0, 1)), n101 = hash13(i + float3(1, 0, 1));
  float n011 = hash13(i + float3(0, 1, 1)), n111 = hash13(i + float3(1, 1, 1));
  return mix(mix(mix(n000, n100, f.x), mix(n010, n110, f.x), f.y), mix(mix(n001, n101, f.x), mix(n011, n111, f.x), f.y),
             f.z);
}

static float fbm(float3 p) {
  float v = 0.0, a = 0.5;
  for (int i = 0; i < 5; ++i) {
    v += a * noise3(p);
    p = p * 2.03 + 17.1;
    a *= 0.5;
  }
  return v;
}

// one star per lit cell of a grid of directions; `size` is the star's radius in cells
static float3 star_layer(float3 w, float scale, float threshold, float size) {
  float3 p = w * scale;
  float3 c = floor(p);
  float h = hash13(c);
  if (h < threshold)
    return float3(0.0);
  float3 pos = c + 0.3 + 0.4 * hash33(c);
  float d = length(p - pos);
  float brightness = exp(-d * d / (size * size)) * (0.35 + 0.65 * (h - threshold) / (1.0 - threshold));
  float3 tint = mix(float3(0.70, 0.80, 1.00), float3(1.00, 0.86, 0.72), hash13(c + 7.0));
  return tint * brightness;
}

// a spiral galaxy seen from `center`, `radius` its size in radians, `tilt` how flat it looks
static float3 galaxy(float3 w, float3 center, float radius, float tilt, float twist, float3 tint) {
  center = normalize(center);
  float cosang = dot(w, center);
  if (cosang < cos(radius * 3.0))
    return float3(0.0);
  float3 u = normalize(cross(center, abs(center.y) < 0.9 ? float3(0, 1, 0) : float3(1, 0, 0)));
  float3 v = cross(center, u);
  float2 q = float2(dot(w, u), dot(w, v)) / radius;
  q.y /= tilt;
  float r = length(q);
  float theta = atan2(q.y, q.x);
  float arms = 0.5 + 0.5 * cos(2.0 * theta - log(r + 0.05) * twist);
  float disk = exp(-r * 2.2) * (0.35 + 0.65 * arms * smoothstep(0.05, 0.4, r));
  float core = exp(-r * r * 40.0) * 1.6;
  return tint * disk * 0.55 + float3(1.0, 0.92, 0.85) * core;
}

static float3 space_color(float3 w) {
  float3 color = float3(0.004, 0.005, 0.012);
  // a band of nebula across the sky, purple and blue like the logo
  float3 band_normal = normalize(float3(0.35, 1.0, 0.25));
  float band = exp(-pow(dot(w, band_normal) / 0.32, 2.0));
  float n = fbm(w * 2.4 + 3.0);
  float m = fbm(w * 5.1 - 11.0);
  float cloud = smoothstep(0.35, 0.85, n) * band;
  float3 nebula = mix(float3(0.22, 0.05, 0.42), float3(0.03, 0.20, 0.55), smoothstep(0.3, 0.7, m));
  color += nebula * cloud * 0.55 + float3(0.10, 0.08, 0.16) * band * smoothstep(0.45, 0.9, m) * 0.25;
  // dust lanes darken it
  color *= 1.0 - 0.55 * smoothstep(0.55, 0.8, fbm(w * 9.0 + 5.0)) * band;
  color += galaxy(w, float3(-0.75, 0.45, -0.55), 0.10, 0.45, 5.0, float3(0.55, 0.45, 1.0));
  color += galaxy(w, float3(0.85, 0.25, 0.30), 0.06, 0.75, 6.0, float3(0.40, 0.70, 1.0));
  color += galaxy(w, float3(0.20, -0.55, 0.80), 0.08, 0.30, 4.0, float3(0.85, 0.50, 0.95));
  color += galaxy(w, float3(-0.30, 0.85, 0.45), 0.045, 0.6, 5.5, float3(0.60, 0.60, 1.0));
  color += star_layer(w, 340.0, 0.965, 0.22) * 0.9;
  color += star_layer(w, 150.0, 0.975, 0.18) * 1.2;
  color += star_layer(w, 60.0, 0.985, 0.10) * 1.8 * (1.0 + band);
  return color;
}

// Where a ray from `origin` along `dir` meets a panel facing the viewer (+z) at `center`, as UV in [0, 1] with v
// down; false when it misses
static bool panel_hit(float3 origin, float3 dir, float3 center, float2 size, thread float2 &uv) {
  if (dir.z >= -1e-4)
    return false;
  float t = (center.z - origin.z) / dir.z;
  if (t <= 0.0)
    return false;
  float3 hit = origin + dir * t;
  uv = float2((hit.x - center.x) / size.x + 0.5, 0.5 - (hit.y - center.y) / size.y);
  return all(uv >= 0.0) && all(uv <= 1.0);
}

// the logo in front of the space, as a colour and how much it covers
static float4 logo_panel(float3 origin, float3 dir, constant Home &home, texture2d<float> logo, sampler s) {
  float2 uv;
  if (home.logo.x > 0.5) {
    // over a program's window when there is one, and otherwise in the middle
    const bool over = home.logo.w < 0.0;
    const float width = over ? 0.95 : 2.0;
    const float3 center = over ? float3(0.0, home.logo.z, home.logo.w)
                               : float3(0.0, 0.05, -2.6);
    if (panel_hit(origin, dir, center, float2(width, width * home.logo.y), uv)) {
      float3 c = logo.sample(s, uv).rgb;
      // the logo is drawn on black: black is see-through
      float a = smoothstep(0.03, 0.22, max(c.r, max(c.g, c.b)));
      return float4(c, a);
    }
  }
  return float4(0.0);
}

constant float kBarHalf = 0.21, kBarDrop = 0.065; // kHomeBarHalf, kHomeBarDrop

// The colour of a hand's light
static float3 hand_tint(int hand) { return hand == 0 ? float3(0.25, 0.55, 1.00) : float3(0.72, 0.38, 1.00); }

// The programs' windows, with a dot where each controller points at one and a glowing bar under each to move it by, as
// a colour and how much it covers
static float4 app_panels(float3 origin, float3 dir, constant Home &home, array<texture2d<float>, 3> apps) {
  constexpr sampler smooth(filter::linear, mip_filter::linear, max_anisotropy(4), address::clamp_to_edge);
  float4 all = float4(0.0); // premultiplied
  for (int n = 0; n < 3; ++n) {
    if (home.app[n].x < 0.5)
      continue;
    const float2 turn = home.app_turn[n].xy;
    const float3 right = float3(turn.x, 0.0, turn.y), normal = float3(-turn.y, 0.0, turn.x);
    const float toward = dot(dir, normal); // negative: it looks at the front
    const float t = dot(home.app_at[n].xyz - origin, normal) / min(toward, -1e-3);
    const float3 from = origin + dir * t - home.app_at[n].xyz;
    const float2 at = float2(dot(from, right), from.y); // meters from its middle
    const float2 size = home.app[n].zw;
    const float2 uv = float2(at.x / size.x + 0.5, 0.5 - at.y / size.y);
    const float2 corner = abs(at) - size * 0.5 + home.app[n].y;
    const float outside = length(max(corner, 0.0)) + min(max(corner.x, corner.y), 0.0) - home.app[n].y;
    const float pixel = clamp(fwidth(outside), 1e-4, 0.05);
    // a little sharper than the distance asks for: it is text that is read here
    float3 color = apps[n].sample(smooth, uv, bias(-0.6)).rgb;
    if (toward > -1e-3 || t < 0.05)
      continue;
    const float cover = clamp(0.5 - outside / pixel, 0.0, 1.0) * home.app_at[n].w;
    if (cover > 0.0) {
      color = mix(color, float3(0.30, 0.28, 0.38), clamp(1.0 - (abs(outside + 0.0015) - 0.0012) / pixel, 0.0, 1.0) * 0.7);
      for (int i = 0; i < 2; ++i) {
        if (home.app_hand[i].z <= 0.0 || int(home.app_on[i]) != n)
          continue;
        const float2 away = (uv - home.app_hand[i].xy) * size;
        const float far = home.app_hand[i].z / 1.75; // as large to the eye on a screen further away
        const float r = length(away), radius = (home.app_hand[i].w > 0.5 ? 0.0075 : 0.0105) * far;
        const float disc = clamp(0.5 - (r - radius) / pixel, 0.0, 1.0);
        const float ring = clamp(0.5 - (r - radius - 0.003 * far) / pixel, 0.0, 1.0);
        color = mix(color, float3(0.0), ring * 0.55);
        color = mix(color, home.app_hand[i].w > 0.5 ? float3(1.0) : mix(hand_tint(i), float3(1.0), 0.35), disc);
      }
      all = float4(color * cover, cover) + all * (1.0 - cover);
      continue;
    }
    // the bar: a rod of light that brightens as a controller points at it
    const float glow = home.app_turn[n].z;
    if (glow <= 0.0)
      continue;
    const float2 bar = float2(max(abs(at.x) - kBarHalf, 0.0), at.y + size.y * 0.5 + kBarDrop);
    const float off = length(bar) - mix(0.0085, 0.0125, glow);
    const float rod = clamp(0.5 - off / pixel, 0.0, 1.0);
    const float halo = exp(-max(off, 0.0) * mix(55.0, 26.0, glow)) * mix(0.10, 0.55, glow);
    const float3 tint = mix(hand_tint(0), hand_tint(1), clamp(at.x / kBarHalf * 0.5 + 0.5, 0.0, 1.0));
    const float lit = max(rod * mix(0.62, 1.0, glow), halo) * home.app_at[n].w;
    if (lit > 0.004)
      all = float4(mix(tint, float3(1.0), rod * mix(0.25, 0.75, glow)) * lit, lit) + all * (1.0 - lit);
  }
  return all.a > 0.0 ? float4(all.rgb / all.a, all.a) : all;
}

// Where a ray meets a capsule from `pa` to `pb` of radius `r`, or a negative number; `n` is the surface normal there
static float capsule_hit(float3 ro, float3 rd, float3 pa, float3 pb, float r, thread float3 &n) {
  float3 ba = pb - pa, oa = ro - pa;
  float baba = dot(ba, ba), bard = dot(ba, rd), baoa = dot(ba, oa), rdoa = dot(rd, oa), oaoa = dot(oa, oa);
  float a = baba - bard * bard, b = baba * rdoa - baoa * bard, c = baba * oaoa - baoa * baoa - r * r * baba;
  float h = b * b - a * c;
  if (h < 0.0 || a < 1e-9)
    return -1.0;
  float t = (-b - sqrt(h)) / a;
  float y = baoa + t * bard;
  if (y <= 0.0 || y >= baba) {
    // one of the round ends
    float3 oc = y <= 0.0 ? oa : ro - pb;
    b = dot(rd, oc);
    c = dot(oc, oc) - r * r;
    h = b * b - c;
    if (h <= 0.0)
      return -1.0;
    t = -b - sqrt(h);
  }
  if (t <= 0.0)
    return -1.0;
  float3 pos = ro + rd * t;
  float along = clamp(dot(pos - pa, ba) / baba, 0.0, 1.0);
  n = normalize(pos - pa - ba * along);
  return t;
}

// ---- a Touch controller, as a distance field in its own frame (meters; -z is the way it points, +y is up) ----
// It is modelled for the right hand and mirrored for the left: a round face plate tilted toward the thumb, with the
// thumbstick, two buttons and the small menu button on it; the handle running back and down into the palm; the
// tracking ring around the knuckles; the trigger under the index finger and the grip button under the middle one.
// Each moving part is where the controller's own inputs say it is.

struct TouchInputs {
  float2 stick;   // mirrored for the left hand, as the model is
  float trigger;
  float grip;
  float primary;  // 1 pressed, 0 released
  float secondary;
  float menu;
  float click;    // the thumbstick's click
  bool ring;      // the tracking ring, which newer controllers do not have
};

static float sd_capsule(float3 p, float3 a, float3 b, float r) {
  float3 pa = p - a, ba = b - a;
  return length(pa - ba * clamp(dot(pa, ba) / dot(ba, ba), 0.0, 1.0)) - r;
}

// a disc of radius `r` and half height `h` lying in the xy plane, with rounded edges
static float sd_disc(float3 p, float r, float h, float round) {
  float2 d = float2(length(p.xy) - r + round, abs(p.z) - h + round);
  return length(max(d, 0.0)) + min(max(d.x, d.y), 0.0) - round;
}

static float sd_box(float3 p, float3 half_size, float round) {
  float3 d = abs(p) - half_size + round;
  return length(max(d, 0.0)) + min(max(d.x, max(d.y, d.z)), 0.0) - round;
}

static float smooth_min(float a, float b, float k) {
  float h = clamp(0.5 + 0.5 * (b - a) / k, 0.0, 1.0);
  return mix(b, a, h) - k * h * (1.0 - h);
}

// materials: 0 body, 1 primary button, 2 secondary button, 3 menu button, 4 thumbstick, 5 trigger, 6 grip
static float2 nearer(float2 a, float d, float material) { return d < a.x ? float2(d, material) : a; }

static float2 touch_map(float3 p, TouchInputs in) {
  // the face plate's own axes: across it, up it (away from the palm), and out of it
  const float3 face_center = float3(0.0, 0.016, -0.010);
  const float3 face_up = float3(0.0, 0.574, -0.819);
  const float3 face_out = float3(0.0, 0.819, 0.574);
  float3 q = p - face_center;
  float3 f = float3(q.x, dot(q, face_up), dot(q, face_out));

  const float3 handle_top = float3(0.0, -0.004, 0.018), handle_end = float3(0.0, -0.078, 0.092);
  float body = sd_disc(f, 0.0275, 0.0065, 0.004);
  body = smooth_min(body, sd_capsule(p, handle_top, handle_end, 0.0165), 0.014);
  // the ring: around the outside of the hand, hung from the plate
  float3 r = f - float3(0.031, -0.004, -0.013);
  float ring = length(float2(length(r.xy) - 0.048, r.z)) - 0.0055;
  float2 result = float2(in.ring ? smooth_min(body, ring, 0.006) : body, 0.0);

  // the buttons sit proud of the plate and sink when pressed
  result = nearer(result, sd_disc(f - float3(-0.0045, -0.0115, 0.0078 - 0.0016 * in.primary), 0.0058, 0.0020, 0.0012), 1.0);
  result = nearer(result, sd_disc(f - float3(-0.0135, 0.0035, 0.0078 - 0.0016 * in.secondary), 0.0058, 0.0020, 0.0012), 2.0);
  result = nearer(result, sd_disc(f - float3(0.0165, -0.0075, 0.0072 - 0.0012 * in.menu), 0.0036, 0.0016, 0.0010), 3.0);

  // the thumbstick leans the way it is pushed and sinks when clicked
  float3 stick_base = float3(0.0065, 0.0095, 0.0055 - 0.0015 * in.click);
  float3 lean = normalize(float3(in.stick.x * 0.55, in.stick.y * 0.55, 1.0));
  float3 stick_top = stick_base + lean * 0.0135;
  float stick = min(sd_capsule(f, stick_base, stick_top, 0.0034),
                    sd_disc(f - stick_top, 0.0078, 0.0026, 0.0022));
  result = nearer(result, stick, 4.0);

  // the trigger swings back into the body, the grip button into the handle
  float3 trigger = p - float3(0.0, -0.012 - 0.002 * in.trigger, -0.034 + 0.009 * in.trigger);
  result = nearer(result, sd_box(trigger, float3(0.0062, 0.0115, 0.0085), 0.0035), 5.0);
  float3 grip = p - (mix(handle_top, handle_end, 0.34) + float3(-0.0025, -0.011, -0.012) * (1.0 - 0.3 * in.grip));
  result = nearer(result, sd_box(grip, float3(0.0055, 0.0125, 0.0050), 0.0030), 6.0);
  return result;
}

// The Touch controllers, as a colour and how much it covers: each one ray-marched in its own frame, shaded as
// dark plastic, with the part being touched or pressed lit in the hand's colour.
static float4 hands(float3 origin, float3 dir, constant Home &home) {
  float nearest = 1e9;
  float4 result = float4(0.0);
  for (int i = 0; i < 2; ++i) {
    if (home.hand_in1[i].z < 0.5)
      continue;
    const float side = home.hand_in1[i].w;
    const float3 tint = hand_tint(i);
    const float3 ax = home.hand_x[i].xyz, ay = home.hand_y[i].xyz, az = home.hand_z[i].xyz;
    // the ray in the controller's frame, mirrored for the left hand
    float3 rel = origin - home.hand_pos[i].xyz;
    float3 ro = float3(dot(rel, ax) * side, dot(rel, ay), dot(rel, az));
    float3 rd = float3(dot(dir, ax) * side, dot(dir, ay), dot(dir, az));

    // the faint line the way it points, up to the window it points at
    float3 line_n;
    const float reach = home.app_hand[i].z > 0.1 ? home.app_hand[i].z : 0.65;
    float line_t = capsule_hit(ro, rd, float3(0.0, 0.0, -0.05), float3(0.0, 0.0, -reach), 0.0014, line_n);
    if (line_t > 0.0 && line_t < nearest) {
      nearest = line_t;
      result = float4(tint, 0.45);
    }

    if (home.passthrough.w > 1.5)
      continue;

    // everything of the controller is inside this sphere: most rays miss it and stop here
    const float3 bound_center = float3(0.012, -0.022, 0.028);
    const float bound_radius = 0.105;
    float3 oc = ro - bound_center;
    float b = dot(oc, rd), c = dot(oc, oc) - bound_radius * bound_radius;
    float h = b * b - c;
    if (h <= 0.0)
      continue;
    float root = sqrt(h);
    float t = max(-b - root, 0.0);
    const float t_end = -b + root;
    if (t_end <= 0.0 || t > nearest)
      continue;

    const uint pressed = uint(home.hand_in1[i].x), touched = uint(home.hand_in1[i].y);
    TouchInputs in;
    in.stick = float2(home.hand_in0[i].x * side, home.hand_in0[i].y);
    in.trigger = home.hand_in0[i].z;
    in.grip = home.hand_in0[i].w;
    in.primary = (pressed & 1u) ? 1.0 : 0.0;
    in.secondary = (pressed & 2u) ? 1.0 : 0.0;
    in.menu = (pressed & 12u) ? 1.0 : 0.0;
    in.click = (pressed & 64u) ? 1.0 : 0.0;
    in.ring = home.passthrough.w < 0.5;

    float2 hit = float2(1.0, 0.0);
    bool found = false;
    for (int step = 0; step < 56 && t < t_end; ++step) {
      hit = touch_map(ro + rd * t, in);
      if (hit.x < 0.00025) {
        found = true;
        break;
      }
      t += hit.x;
    }
    if (!found || t >= nearest)
      continue;
    nearest = t;

    float3 pos = ro + rd * t;
    const float2 e = float2(0.0004, 0.0);
    float3 n = normalize(float3(touch_map(pos + e.xyy, in).x - touch_map(pos - e.xyy, in).x,
                                touch_map(pos + e.yxy, in).x - touch_map(pos - e.yxy, in).x,
                                touch_map(pos + e.yyx, in).x - touch_map(pos - e.yyx, in).x));
    // how lit up the part is: touched a little, pressed fully, and by how far for the trigger, grip and stick
    const int material = int(hit.y + 0.5);
    float glow = 0.0;
    if (material == 1)
      glow = max(in.primary, (touched & 1u) ? 0.30 : 0.0);
    else if (material == 2)
      glow = max(in.secondary, (touched & 2u) ? 0.30 : 0.0);
    else if (material == 3)
      glow = in.menu;
    else if (material == 4)
      glow = max(max(in.click, min(length(in.stick), 1.0)), (touched & 64u) ? 0.30 : 0.0);
    else if (material == 5)
      glow = max(in.trigger, (touched & 16u) ? 0.25 : 0.0);
    else if (material == 6)
      glow = in.grip;

    // lit from above and behind the viewer, in the controller's frame turned back to the world
    float3 world_n = ax * (n.x * side) + ay * n.y + az * n.z;
    float light = 0.22 + 0.78 * max(dot(world_n, normalize(float3(0.25, 0.85, 0.45))), 0.0);
    float facing = max(dot(world_n, -dir), 0.0);
    float rim = pow(1.0 - facing, 3.0);
    float3 base = material == 0 ? float3(0.055, 0.058, 0.066) : float3(0.11, 0.115, 0.13);
    float3 shaded = base * light + float3(0.20) * pow(facing, 24.0) * light + tint * 0.22 * rim;
    shaded += tint * glow * (0.55 + 0.45 * facing);
    result = float4(shaded, 1.0);
  }
  return result;
}
)";

struct HomeUniforms {
  float columns[3][4]; // head to world
  float eye[2][4];     // each eye's position in the world, meters
  float logo[4];       // 1 when there is a logo, its height over its width; over a window, where it hangs (y and z)
  float passthrough[4]; // 1 when the cameras are shown, the tangent of their half field of view, 1 for stereo,
                        // 1 for controllers without a ring, 2 for ones drawn elsewhere
  float hand_pos[2][4]; // each controller: where it is, seen from the head
  float hand_x[2][4];   // its axes
  float hand_y[2][4];
  float hand_z[2][4];
  float hand_in0[2][4]; // thumbstick x and y, trigger, grip
  float hand_in1[2][4]; // buttons pressed, buttons touched, 1 when it is on, -1 left or 1 right
  // the programs' windows (HomeScreens::frame), the one in front last
  float app[3][4];      // 1 when there is one, corner radius, width, height
  float app_at[3][4];   // its middle, and how far it has faded in
  float app_turn[3][4]; // the cosine and sine of how far it is turned, and how brightly its bar glows
  float app_hand[2][4]; // where each controller points on one, how far that is, and 1 while it is pressed
  float app_on[4];      // which one that is, for each controller
  uint32_t test_scene;
  uint32_t pad[3];
};
static_assert(sizeof(HomeUniforms) == 512, "the shader's Home struct");

} // namespace metalvr
