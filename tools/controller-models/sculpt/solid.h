// Solids as distances in mm, positive outside: what the controllers are made of
#pragma once
#include "../mesh.h"
#include <functional>
#include <initializer_list>
using F = std::function<double(V3)>;
struct P2 { double x, y; bool corner = false; };

inline double smin(double a, double b, double k) { if (k <= 0) return std::min(a, b); double h = std::max(k - std::fabs(a - b), 0.0) / k; return std::min(a, b) - h * h * k * .25; }
inline double smax(double a, double b, double k) { return -smin(-a, -b, k); }
inline F join(F a, F b, double k = 0) { return [=](V3 p) { return smin(a(p), b(p), k); }; }
inline F common(F a, F b, double k = 0) { return [=](V3 p) { return smax(a(p), b(p), k); }; }
inline F cut(F a, F b, double k = 0) { return [=](V3 p) { return smax(a(p), -b(p), k); }; }
inline F grow(F a, double d) { return [=](V3 p) { return a(p) - d; }; }
inline F below(V3 c, V3 n) { n = norm(n); return [=](V3 p) { return dot(p - c, n); }; }

// a closed outline through the points, smooth but at the corners
struct Outline {
  std::vector<P2> q;
  Outline(std::vector<P2> c, int steps = 8) {
    int n = c.size();
    for (int i = 0; i < n; ++i) { P2 a = c[i], b = c[(i + 1) % n], z = c[(i + n - 1) % n], d = c[(i + 2) % n];
      P2 ta = a.corner ? P2{b.x - a.x, b.y - a.y} : P2{(b.x - z.x) / 2, (b.y - z.y) / 2}, tb = b.corner ? P2{b.x - a.x, b.y - a.y} : P2{(d.x - a.x) / 2, (d.y - a.y) / 2};
      for (int s = 0; s < steps; ++s) { double t = double(s) / steps, t2 = t * t, t3 = t2 * t, h0 = 2 * t3 - 3 * t2 + 1, h1 = t3 - 2 * t2 + t, h2 = -2 * t3 + 3 * t2, h3 = t3 - t2; q.push_back({h0 * a.x + h1 * ta.x + h2 * b.x + h3 * tb.x, h0 * a.y + h1 * ta.y + h2 * b.y + h3 * tb.y}); } }
  }
  double operator()(double x, double y) const {
    double d = 1e18; bool in = false; int n = q.size();
    for (int i = 0, j = n - 1; i < n; j = i++) { double ex = q[j].x - q[i].x, ey = q[j].y - q[i].y, wx = x - q[i].x, wy = y - q[i].y, l = ex * ex + ey * ey, t = l > 0 ? std::clamp((wx * ex + wy * ey) / l, 0.0, 1.0) : 0, bx = wx - ex * t, by = wy - ey * t; d = std::min(d, bx * bx + by * by);
      if ((q[i].y > y) != (q[j].y > y) && x < ex * (y - q[i].y) / ey + q[i].x) in = !in; }
    return in ? -std::sqrt(d) : std::sqrt(d);
  }
};

// an axis and the two directions across it
struct Frame { V3 o, x, y, z; V3 in(V3 p) const { p = p - o; return {dot(p, x), dot(p, y), dot(p, z)}; } V3 out(double a, double b, double c) const { return o + x * a + y * b + z * c; } };
inline Frame frame(V3 o, V3 z, V3 up) { Frame f; f.o = o; f.z = norm(z); f.x = norm(cross(up, f.z)); f.y = cross(f.z, f.x); return f; }

// the solid through sections across z: centre, radii, turn in degrees, squareness (2 is an ellipse). With `dome` the far
// end is drawn in over that length; the ends are rounded by `edge`
struct Section { double z, cx, cy, rx, ry, turn = 0, n = 2; };
inline F loft(Frame f, std::vector<Section> s, double dome = 0, double edge = 1) {
  return [=](V3 w) {
    V3 p = f.in(w); double z0 = s.front().z, z1 = s.back().z, z = std::clamp(p.z, z0, z1); size_t i = 0; while (i + 2 < s.size() && z > s[i + 1].z) ++i;
    const Section &a = s[i], &b = s[i + 1]; double h = b.z - a.z, t = (z - a.z) / h;
    auto at = [&](auto g) { double va = g(a), vb = g(b), sl = (vb - va) / h, ma = i ? (vb - g(s[i - 1])) / (b.z - s[i - 1].z) : sl, mb = i + 2 < s.size() ? (g(s[i + 2]) - va) / (s[i + 2].z - a.z) : sl;
      double t2 = t * t, t3 = t2 * t; return (2 * t3 - 3 * t2 + 1) * va + (t3 - 2 * t2 + t) * h * ma + (3 * t2 - 2 * t3) * vb + (t3 - t2) * h * mb; };
    double cx = at([](const Section &q) { return q.cx; }), cy = at([](const Section &q) { return q.cy; }), rx = at([](const Section &q) { return q.rx; }), ry = at([](const Section &q) { return q.ry; }), tu = at([](const Section &q) { return q.turn; }) * M_PI / 180, n = at([](const Section &q) { return q.n; });
    double k = 1; if (dome > 0 && z > z1 - dome) { double e = (z - z1 + dome) / dome; k = std::pow(std::max(1 - std::pow(e, 2.25), 1e-4), 1 / 2.25); }
    double x = p.x - cx, y = p.y - cy, c = cos(tu), q = sin(tu), u = (x * c - y * q) / (rx * k), v = (x * q + y * c) / (ry * k);
    double g = std::pow(std::pow(std::fabs(u), n) + std::pow(std::fabs(v), n), 1 / n), l = std::hypot(x, y), mr = std::min(rx, ry) * k, d = g > .2 ? l * (1 - 1 / g) : -mr * (1 - g);
    d = std::max(d, -mr); double ax = std::max(z0 - p.z, p.z - z1);
    return dome > 0 && p.z > (z0 + z1) / 2 ? (p.z > z1 ? std::hypot(std::max(d, 0.0), p.z - z1) : d) : smax(d, ax, edge * 2);
  };
}
// turned about z, from the outline in (distance from it, along it)
inline F turned(Frame f, Outline o) { return [=](V3 w) { V3 p = f.in(w); return o(std::hypot(p.x, p.y), p.z); }; }
inline F disc(Frame f, double r, double z0, double z1, double edge) { return [=](V3 w) { V3 p = f.in(w); double a = std::hypot(p.x, p.y) - r, b = std::max(z0 - p.z, p.z - z1); return smax(a, b, edge * 2); }; }
// the outline in the frame's x and y, between two heights
inline F slab(Frame f, Outline o, double z0, double z1, double edge) { return [=](V3 w) { V3 p = f.in(w); return smax(o(p.x, p.y), std::max(z0 - p.z, p.z - z1), edge * 2); }; }
// a bar along a path: at each point its place, the direction of its width, and half its width and thickness
struct Stop { V3 p, w; double hw, ht; };
inline F bar(std::vector<Stop> s, double round) {
  std::vector<Stop> q; int n = s.size(); for (int i = 0; i + 1 < n; ++i) for (int k = 0; k < 10; ++k) { double t = k / 10., t2 = t * t, t3 = t2 * t, h0 = 2 * t3 - 3 * t2 + 1, h1 = t3 - 2 * t2 + t, h2 = -2 * t3 + 3 * t2, h3 = t3 - t2; const Stop &a = s[i], &b = s[i + 1], &z = s[std::max(i - 1, 0)], &d = s[std::min(i + 2, n - 1)];
      auto m = [&](auto g) { return g(a) * h0 + (g(b) - g(z)) * (h1 * .5) + g(b) * h2 + (g(d) - g(a)) * (h3 * .5); }; q.push_back({m([](const Stop &e) { return e.p; }), norm(m([](const Stop &e) { return e.w; })), m([](const Stop &e) { return e.hw; }), m([](const Stop &e) { return e.ht; })}); } q.push_back(s.back());
  return [=](V3 p) { double best = 1e18; int bi = 0; double bt = 0; for (size_t i = 0; i + 1 < q.size(); ++i) { V3 e = q[i + 1].p - q[i].p; double t = std::clamp(dot(p - q[i].p, e) / dot(e, e), 0.0, 1.0); V3 d = p - q[i].p - e * t; double l = dot(d, d); if (l < best) best = l, bi = i, bt = t; }
    const Stop &a = q[bi], &b = q[bi + 1]; V3 c = a.p + (b.p - a.p) * bt, tg = norm(b.p - a.p), w = a.w + (b.w - a.w) * bt; w = norm(w - tg * dot(w, tg)); V3 h = cross(tg, w), d = p - c; double hw = a.hw + (b.hw - a.hw) * bt - round, ht = a.ht + (b.ht - a.ht) * bt - round;
    double x = std::fabs(dot(d, w)) - hw, y = std::fabs(dot(d, h)) - ht, z = std::fabs(dot(d, tg)); return std::sqrt(std::pow(std::max(x, 0.0), 2) + std::pow(std::max(y, 0.0), 2) + z * z) + std::min(std::max(x, y), 0.0) - round; };
}

// what one controller is made of. part: 0 body, 1 A/X, 2 B/Y, 3 menu or home, 4 stick, 5 trigger, 6 grip, 7 a second one
struct Piece { std::string name; int part; F f; int color; double cell = .6; int mark = 0; V3 c, u, v; double r = 1; }; // mark: what is printed on it, in a square of half size r about c
enum { kWhite, kFace, kButton, kDark, kGrey, kBlack, kBlackFace, kIndex, kIndexDark, kLight, kRubber, kGap, kGreen };
enum { kNone, kA, kB, kHome, kSecond };
struct Model { std::vector<Piece> pieces; V3 stick, trigger, in, hinge{1, 0, 0}; };
