// sculpt MODEL mesh OUT.bin: the model's pieces as fine meshes
// sculpt MODEL pack IN.bin DIR NAME [SHOW.bin SHOW.png]: the reduced meshes back on the solids, shaded, both hands, as .mvrc
#include "controllers.h"
#include "rings.h"
#import <CoreText/CoreText.h>
#import <Foundation/Foundation.h>
#import <ImageIO/ImageIO.h>
#include <array>
#include <dispatch/dispatch.h>
#include <zlib.h>
template <class G> static void each(size_t n, G g) { dispatch_apply(n, dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^(size_t i) { g(i); }); }
static V3 slope(const F &f, V3 p, double e) { return V3{f({p.x + e, p.y, p.z}) - f({p.x - e, p.y, p.z}), f({p.x, p.y + e, p.z}) - f({p.x, p.y - e, p.z}), f({p.x, p.y, p.z + e}) - f({p.x, p.y, p.z - e})} * (.5 / e); }
static V3 onto(const F &f, V3 p, double most) { V3 s = p; for (int i = 0; i < 4; ++i) { double d = f(p); V3 g = slope(f, p, .04); double l = dot(g, g); if (l < 1e-3) break; V3 by = g * (-d / l); double k = len(by); if (k > most) by = by * (most / k); p = p + by; } return len(p - s) < most * 2 ? p : s; }

static void net(const Piece &pc, Mesh &out, int id) {
  // the box it is in, from coarse steps
  const int N = 64; const double S = 4; std::vector<float> c((N + 1) * (N + 1) * (N + 1)); V3 o{-110, -120, -10};
  each(N + 1, [&](size_t k) { for (int j = 0; j <= N; ++j) for (int i = 0; i <= N; ++i) c[(k * (N + 1) + j) * (N + 1) + i] = pc.f(o + V3{i * S, j * S, k * S}); });
  V3 lo{1e9, 1e9, 1e9}, hi{-1e9, -1e9, -1e9}; for (int k = 0; k <= N; ++k) for (int j = 0; j <= N; ++j) for (int i = 0; i <= N; ++i) if (c[(k * (N + 1) + j) * (N + 1) + i] < 6) { V3 p = o + V3{i * S, j * S, k * S}; lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)}; hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)}; }
  if (lo.x > hi.x) { fprintf(stderr, "%s: nothing\n", pc.name.c_str()); return; }
  lo = lo - V3{4.1, 4.2, 4.3}; hi = hi + V3{4, 4, 4}; const double h = pc.cell; const int B = 8; int nx = std::ceil((hi.x - lo.x) / h / B) * B, ny = std::ceil((hi.y - lo.y) / h / B) * B, nz = std::ceil((hi.z - lo.z) / h / B) * B; size_t sx = nx + 1, sy = ny + 1;
  std::vector<float> d(sx * sy * (nz + 1), 1e3f); int bx = nx / B, by = ny / B, bz = nz / B; double reach = h * B * .87 * 2.4 + 1;
  each(bz, [&](size_t k) { for (int j = 0; j < by; ++j) for (int i = 0; i < bx; ++i) { double m = pc.f(lo + V3{(i + .5) * B * h, (j + .5) * B * h, (k + .5) * B * h}); bool far = std::fabs(m) > reach; int ek = k + 1 == (size_t)bz, ej = j + 1 == by, ei = i + 1 == bx;
    for (int z = 0; z < B + ek; ++z) for (int y = 0; y < B + ej; ++y) for (int x = 0; x < B + ei; ++x) { size_t at = ((k * B + z) * sy + j * B + y) * sx + i * B + x; d[at] = far ? m : pc.f(lo + V3{(i * B + x) * h, (j * B + y) * h, (k * B + z) * h}); } } });
  std::vector<int> v((size_t)nx * ny * nz, -1); size_t first = out.p.size(), t0 = out.t.size(); std::vector<V3> pts;
  auto D = [&](int i, int j, int k) { return d[((size_t)k * sy + j) * sx + i]; };
  for (int k = 0; k < nz; ++k) for (int j = 0; j < ny; ++j) for (int i = 0; i < nx; ++i) { float q[8]; int in = 0; for (int e = 0; e < 8; ++e) { q[e] = D(i + (e & 1), j + (e >> 1 & 1), k + (e >> 2)); in += q[e] < 0; } if (!in || in == 8) continue;
        V3 s; int n = 0; for (int a = 0; a < 8; ++a) for (int b : {1, 2, 4}) if (!(a & b) && (q[a] < 0) != (q[a | b] < 0)) { double t = q[a] / (q[a] - q[a | b]); V3 p{double(a & 1), double(a >> 1 & 1), double(a >> 2)}; (b == 1 ? p.x : b == 2 ? p.y : p.z) = t; s = s + p; ++n; }
        v[((size_t)k * ny + j) * nx + i] = pts.size(); pts.push_back(lo + V3{(i + s.x / n) * h, (j + s.y / n) * h, (k + s.z / n) * h}); }
  each(pts.size() / 512 + 1, [&](size_t b) { for (size_t i = b * 512; i < std::min(pts.size(), (b + 1) * 512); ++i) pts[i] = onto(pc.f, pts[i], h * .45); });
  for (auto &p : pts) { out.p.push_back(p * 1e-3); out.n.push_back({}); }
  auto quad = [&](int a, int b, int c2, int e, bool flip) { if (a < 0 || b < 0 || c2 < 0 || e < 0) return; int q[4] = {a, b, c2, e}; if (flip) std::swap(q[1], q[3]); auto P = [&](int i) { return pts[q[i]]; }; int s = dot(P(0) - P(2), P(0) - P(2)) <= dot(P(1) - P(3), P(1) - P(3)) ? 0 : 1; for (int t = 0; t < 2; ++t) { Tri T{}; int w[3] = {s, (s + 1 + t) % 4, (s + 2 + t) % 4}; for (int j = 0; j < 3; ++j) T.v[j] = first + q[w[j]]; T.mat = 0; out.t.push_back(T); out.obj.push_back(id); } };
  auto V = [&](int i, int j, int k) { return v[((size_t)k * ny + j) * nx + i]; };
  for (int k = 1; k < nz; ++k) for (int j = 1; j < ny; ++j) for (int i = 1; i < nx; ++i) { bool a = D(i, j, k) < 0; if (a != (D(i + 1, j, k) < 0)) quad(V(i, j - 1, k - 1), V(i, j, k - 1), V(i, j, k), V(i, j - 1, k), !a); if (a != (D(i, j + 1, k) < 0)) quad(V(i - 1, j, k - 1), V(i - 1, j, k), V(i, j, k), V(i, j, k - 1), !a); if (a != (D(i, j, k + 1) < 0)) quad(V(i - 1, j - 1, k), V(i, j - 1, k), V(i, j, k), V(i - 1, j, k), !a); }
  fprintf(stderr, "%-10s %zu triangles\n", pc.name.c_str(), out.t.size() - t0);
}

// the picture: the plain colours in a row, then what is printed on the buttons
static const double kColors[13][3] = {{.86, .86, .875}, {.075, .08, .095}, {.115, .12, .135}, {.05, .052, .06}, {.45, .46, .48}, {.135, .138, .15}, {.10, .104, .115}, {.235, .24, .255}, {.11, .112, .122}, {.8, .8, .82}, {.085, .087, .095}, {.02, .02, .024}, {.25, .95, .45}};
static const int S = 1024, kCell = 240;
static void marks(CGContextRef x, int base, double g, bool left, bool index) {
  for (int i = 0; i < 13; ++i) { CGContextSetRGBFillColor(x, kColors[i][0], kColors[i][1], kColors[i][2], 1); CGContextFillRect(x, CGRectMake(i * 64, S - 64, 64, 64)); }
  const char *text[2] = {left && !index ? "X" : "A", left && !index ? "Y" : "B"};
  for (int c = 0; c < 4; ++c) { CGRect r = CGRectMake(c * 256, S - 64 - 256, 256, 256); CGContextSetRGBFillColor(x, kColors[base][0], kColors[base][1], kColors[base][2], 1); CGContextFillRect(x, r); CGContextSetRGBFillColor(x, g, g, g, 1); CGContextSetRGBStrokeColor(x, g, g, g, 1); double mx = CGRectGetMidX(r), my = CGRectGetMidY(r);
    if (c == 3) CGContextFillRect(x, CGRectMake(mx - 30, my - 7, 60, 14)); else if (c < 2) { CTFontRef f = CTFontCreateWithName(CFSTR("HelveticaNeue-Medium"), 128, 0); NSAttributedString *s = [[NSAttributedString alloc] initWithString:@(text[c]) attributes:@{(id)kCTFontAttributeName : (__bridge id)f, (id)kCTForegroundColorFromContextAttributeName : @YES}]; CTLineRef l = CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)s); CGContextSetTextPosition(x, 0, 0); CGRect b = CTLineGetImageBounds(l, x); CGContextSetTextPosition(x, mx - CGRectGetMidX(b), my - CGRectGetMidY(b)); CTLineDraw(l, x); }
    else if (c == 2) { if (index) { CGContextSetLineWidth(x, 12); CGContextStrokeEllipseInRect(x, CGRectMake(mx - 34, my - 34, 68, 68)); } else if (left) for (int i = -1; i < 2; ++i) CGContextFillRect(x, CGRectMake(mx - 46, my + i * 30 - 6, 92, 12)); else { CGContextSetLineWidth(x, 17); CGPathRef p = CGPathCreateWithRoundedRect(CGRectMake(mx - 52, my - 32, 104, 64), 32, 32, 0); CGContextAddPath(x, p); CGContextStrokePath(x); } } }
}
// a coordinate as the file has it; one that does not fit would wrap around to the other side
static int16_t fits(double v) { if (!(v > -1 && v < 1)) { fprintf(stderr, "a point is outside the file format's range\n"); exit(1); } return (int16_t)std::lround(v * 32767); }
int main(int argc, char **v) { @autoreleasepool {
  std::string name = v[1], mode = v[2]; Model m = make(name); bool index = name == "index";
  if (mode == "mesh") { Mesh out; out.mats = {"all"}; for (size_t i = 0; i < m.pieces.size(); ++i) { out.objs.push_back(m.pieces[i].name); net(m.pieces[i], out, i); } save(out, v[3]); return 0; }
  Mesh in = load(v[3]); std::vector<int> of(in.p.size(), -1); for (size_t i = 0; i < in.t.size(); ++i) for (int k : in.t[i].v) of[k] = in.obj[i];
  size_t n = in.p.size(); std::vector<V3> p(n), nr(n); std::vector<float> ao(n, 1);
  auto all = [&](V3 q) { double d = 1e9; for (auto &c : m.pieces) d = std::min(d, c.f(q)); return d; };
  std::vector<V3> dirs; for (int i = 0; i < 40; ++i) { double z = 1 - (i + .5) / 40, a = i * 2.39996; double s = std::sqrt(1 - z * z); dirs.push_back({s * cos(a), s * sin(a), z}); }
  each(n / 64 + 1, [&](size_t b) { for (size_t i = b * 64; i < std::min(n, (b + 1) * 64); ++i) { const F &f = m.pieces[of[i]].f; p[i] = onto(f, in.p[i] * 1e3, .25); nr[i] = norm(slope(f, p[i], .09)); if (len(nr[i]) < .5) nr[i] = {0, 1, 0};
      V3 z = nr[i], x = norm(cross(std::fabs(z.y) > .8 ? V3{1, 0, 0} : V3{0, 1, 0}, z)), y = cross(z, x); double open = 0, sum = 0;
      for (V3 d : dirs) { V3 w = norm(x * d.x + y * d.y + z * (d.z + .05)); double t = .5, lit = 1; while (t < 26) { double e = all(p[i] + z * .25 + w * t); lit = std::min(lit, std::clamp(e / (t * .25) + .1, 0.0, 1.0)); if (e < .02) { lit = std::min(1.0, t / 26 * .8); break; } t += std::clamp(e * .8, .35, 6.0); } open += lit * (d.z + .1); sum += d.z + .1; }
      ao[i] = std::clamp(.12 + .95 * open / sum, 0.0, 1.0); } });
  for (int hand = 0; hand < 2; ++hand) { bool left = hand == 0; double g = index ? .62 : .88; int base = m.pieces[0].color; for (auto &c : m.pieces) if (c.mark) base = c.color;
    CGColorSpaceRef sp = CGColorSpaceCreateWithName(kCGColorSpaceSRGB); CGContextRef x = CGBitmapContextCreate(0, S, 384, 8, S * 4, sp, kCGImageAlphaNoneSkipLast); CGContextTranslateCTM(x, 0, 384 - S); marks(x, base, g, left, index);
    CGImageRef im = CGBitmapContextCreateImage(x); NSMutableData *jpg = [NSMutableData data]; auto dst = CGImageDestinationCreateWithData((__bridge CFMutableDataRef)jpg, CFSTR("public.jpeg"), 1, 0); CGImageDestinationAddImage(dst, im, (__bridge CFDictionaryRef)@{(id)kCGImageDestinationLossyCompressionQuality : @.93}); CGImageDestinationFinalize(dst);
    struct Vtx { int16_t p[3]; uint16_t part; int8_t n[4]; uint16_t uv[2]; uint8_t c[4]; }; static_assert(sizeof(Vtx) == 20); std::vector<Vtx> out(n); std::vector<UV> uv(n); auto flip = [&](V3 a) { return left ? V3{-a.x, a.y, a.z} : a; };
    for (size_t i = 0; i < n; ++i) { const Piece &c = m.pieces[of[i]]; V3 q = flip(p[i]), w = flip(nr[i]); Vtx &o = out[i]; o = {}; double P[3] = {q.x, q.y, q.z}, W[3] = {w.x, w.y, w.z}; for (int j = 0; j < 3; ++j) o.p[j] = fits(P[j] / 250), o.n[j] = std::lround(W[j] * 127); o.part = c.part;
      double a, b; if (c.mark) { V3 U = flip(c.u), V = flip(c.v); if (left) U = U * -1; V3 d = q - flip(c.c); a = (c.mark - 1) * 256 + 128 + std::clamp(dot(d, U) / c.r, -1.05, 1.05) * 118; b = 64 + 128 - std::clamp(dot(d, V) / c.r, -1.05, 1.05) * 118; } else a = c.color * 64 + 32, b = 32;
      uv[i] = {float(a / S), float(b / 384)}; o.uv[0] = std::lround(uv[i].u * 65535); o.uv[1] = std::lround(uv[i].v * 65535); int s = std::lround(std::pow(ao[i], 1 / 2.2) * 255); o.c[0] = o.c[1] = o.c[2] = s; o.c[3] = 255; }
    std::vector<uint32_t> idx; for (auto &t : in.t) for (int k = 0; k < 3; ++k) idx.push_back(t.v[left ? 2 - k : k]);
    std::vector<uint8_t> raw(n * 20 + idx.size() * 4); memcpy(raw.data(), out.data(), n * 20); memcpy(raw.data() + n * 20, idx.data(), idx.size() * 4); uLongf z = compressBound(raw.size()); std::vector<uint8_t> zip(z); compress2(zip.data(), &z, raw.data(), raw.size(), 9);
    uint32_t h[6] = {0x4352564d, 2, (uint32_t)n, (uint32_t)idx.size(), (uint32_t)z, (uint32_t)jpg.length}; std::string to = std::string(v[4]) + "/" + v[5] + (left ? "-left.mvrc" : "-right.mvrc"); FILE *f = fopen(to.c_str(), "wb"); fwrite(h, 4, 6, f); fwrite(zip.data(), 1, z, f); fwrite(jpg.bytes, 1, jpg.length, f); fclose(f);
    printf("%s: %zu vertices, %zu triangles, %.2f MB\n", to.substr(to.rfind('/') + 1).c_str(), n, idx.size() / 3, (24 + z + jpg.length) / 1e6);
    if (!left && argc > 7) { Mesh s = in; for (size_t i = 0; i < n; ++i) s.p[i] = p[i] * 1e-3, s.n[i] = nr[i]; for (auto &t : s.t) for (int k = 0; k < 3; ++k) t.uv[k] = {uv[t.v[k]].u, 1 - uv[t.v[k]].v}; save(s, v[6]); NSMutableData *png = [NSMutableData data]; auto d2 = CGImageDestinationCreateWithData((__bridge CFMutableDataRef)png, CFSTR("public.png"), 1, 0); CGImageDestinationAddImage(d2, im, 0); CGImageDestinationFinalize(d2); [png writeToFile:@(v[7]) atomically:YES]; } }
  auto say = [](const char *k, V3 a) { printf("%s {%.4ff, %.4ff, %.4ff}\n", k, a.x, a.y, a.z); }; say("in", m.in); say("stick", m.stick * 1e-3); say("trigger", m.trigger * 1e-3);
} }
