// view MODEL.bin|REF.obj OUT.png [textures: material=file ...]: six views, drawn on the CPU
#include "mesh.h"
#import <Foundation/Foundation.h>
#import <ImageIO/ImageIO.h>
#import <CoreGraphics/CoreGraphics.h>
struct Img { int w = 0, h = 0; std::vector<uint8_t> d; };
static Img readImg(const char *p) { Img i; auto s = CGImageSourceCreateWithURL((__bridge CFURLRef)[NSURL fileURLWithPath:@(p)], 0); auto c = CGImageSourceCreateImageAtIndex(s, 0, 0); i.w = CGImageGetWidth(c); i.h = CGImageGetHeight(c); i.d.resize(i.w * i.h * 4); auto sp = CGColorSpaceCreateWithName(kCGColorSpaceSRGB); auto x = CGBitmapContextCreate(i.d.data(), i.w, i.h, 8, i.w * 4, sp, kCGImageAlphaNoneSkipLast); CGContextDrawImage(x, CGRectMake(0, 0, i.w, i.h), c); CGContextRelease(x); return i; }
int main(int argc, char **v) { @autoreleasepool {
  std::string f = v[1]; Mesh m = f.size() > 4 && f.substr(f.size() - 4) == ".obj" ? loadObj(v[1]) : load(v[1]);
  if (m.n.empty()) { m.n.assign(m.p.size(), {}); for (auto &t : m.t) { V3 a = cross(m.p[t.v[1]] - m.p[t.v[0]], m.p[t.v[2]] - m.p[t.v[0]]); for (int k : t.v) m.n[k] = m.n[k] + a; } for (auto &n : m.n) n = norm(n); }
  std::map<std::string, Img> tex; std::map<std::string, V3> flat = {{"Black_buttons", {.0627, .0667, .0706}}, {"Clean_charcoal_panel_1", {.1255, .1294, .1373}}, {"Crisp_markings_2", {.8667, .8667, .8667}}};
  Img t0; if (argc > 3) t0 = readImg(v[3]);
  V3 lo{1e9, 1e9, 1e9}, hi{-1e9, -1e9, -1e9}; for (auto &p : m.p) { lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)}; hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)}; }
  printf("%zu v %zu t, %.4f %.4f %.4f .. %.4f %.4f %.4f\n", m.p.size(), m.t.size(), lo.x, lo.y, lo.z, hi.x, hi.y, hi.z);
  V3 c = (lo + hi) * 0.5; double r = len(hi - lo) / 2; const int S = 480, W = S * 3, H = S * 2; std::vector<uint8_t> px(W * H * 4, 40); 
  const char *names[6] = {"+x", "+y", "+z", "-x", "-y", "-z"}; (void)names;
  V3 from[6] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {-1, 0, 0}, {0, -1, 0}, {0, 0, -1}};
  for (int view = 0; view < 6; ++view) { V3 z = from[view], up = std::fabs(z.y) > .5 ? V3{0, 0, -1} : V3{0, 1, 0}, x = norm(cross(up, z)), y = cross(z, x); std::vector<float> depth(S * S, -1e9);
    auto P = [&](V3 p) { p = p - c; return V3{S / 2 + dot(p, x) / r * S * .48, S / 2 - dot(p, y) / r * S * .48, dot(p, z)}; };
    for (size_t ti = 0; ti < m.t.size(); ++ti) { auto &t = m.t[ti]; V3 a = P(m.p[t.v[0]]), b = P(m.p[t.v[1]]), d = P(m.p[t.v[2]]); double A = (b.x - a.x) * (d.y - a.y) - (b.y - a.y) * (d.x - a.x); if (std::fabs(A) < 1e-12) continue;
      for (int py = std::max(0., std::floor(std::min({a.y, b.y, d.y}))); py <= std::min(S - 1., std::ceil(std::max({a.y, b.y, d.y}))); ++py) for (int pxx = std::max(0., std::floor(std::min({a.x, b.x, d.x}))); pxx <= std::min(S - 1., std::ceil(std::max({a.x, b.x, d.x}))); ++pxx) {
        double qx = pxx + .5, qy = py + .5, w1 = ((qx - a.x) * (d.y - a.y) - (qy - a.y) * (d.x - a.x)) / A, w2 = ((b.x - a.x) * (qy - a.y) - (b.y - a.y) * (qx - a.x)) / A, w0 = 1 - w1 - w2; if (w0 < 0 || w1 < 0 || w2 < 0) continue;
        double Z = a.z * w0 + b.z * w1 + d.z * w2; if (Z <= depth[py * S + pxx]) continue; depth[py * S + pxx] = Z;
        V3 n = norm(m.n[t.v[0]] * w0 + m.n[t.v[1]] * w1 + m.n[t.v[2]] * w2); double l = .35 + .65 * std::max(0., dot(n, norm(z + y * .6 + x * .3))) ; if (dot(n, z) < 0) l *= .5; V3 col{.55, .55, .55};
        std::string mn = t.mat >= 0 ? m.mats[t.mat] : ""; if (flat.count(mn)) col = flat[mn]; else if (t0.w) { double u = t.uv[0].u * w0 + t.uv[1].u * w1 + t.uv[2].u * w2, vv = t.uv[0].v * w0 + t.uv[1].v * w1 + t.uv[2].v * w2; int X = std::clamp(int(u * t0.w), 0, t0.w - 1), Y = std::clamp(int((1 - vv) * t0.h), 0, t0.h - 1); uint8_t *q = &t0.d[(Y * t0.w + X) * 4]; col = {q[0] / 255., q[1] / 255., q[2] / 255.}; }
        uint8_t *o = &px[((view / 3) * S + py) * W * 4 + ((view % 3) * S + pxx) * 4]; double k[3] = {col.x, col.y, col.z}; for (int i = 0; i < 3; ++i) o[i] = std::min(255., 255 * std::pow(k[i], .75) * l * 1.25); } } }
  auto sp = CGColorSpaceCreateWithName(kCGColorSpaceSRGB); auto x = CGBitmapContextCreate(px.data(), W, H, 8, W * 4, sp, kCGImageAlphaNoneSkipLast); auto im = CGBitmapContextCreateImage(x); auto d = CGImageDestinationCreateWithURL((__bridge CFURLRef)[NSURL fileURLWithPath:@(v[2])], CFSTR("public.png"), 1, 0); CGImageDestinationAddImage(d, im, 0); CGImageDestinationFinalize(d); } }
