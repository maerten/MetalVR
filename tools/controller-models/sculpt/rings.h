// The rings, straps and the Valve Index controller
#pragma once
#include "controllers.h"
// a band around an axis: its section as (distance from the axis, along it), moved as `at` says for each angle in degrees
inline Frame axis(V3 o, V3 a, V3 x) { Frame f; f.o = o; f.z = norm(a); f.x = norm(x - f.z * dot(x, f.z)); f.y = cross(f.z, f.x); return f; }
inline double table(const std::vector<P2> &t, double a) { if (a <= t.front().x) return t.front().y; for (size_t i = 0; i + 1 < t.size(); ++i) if (a <= t[i + 1].x) { double s = (a - t[i].x) / (t[i + 1].x - t[i].x); double h = t[i + 1].x - t[i].x, d = (t[i + 1].y - t[i].y) / h, m0 = i ? (t[i + 1].y - t[i - 1].y) / (t[i + 1].x - t[i - 1].x) : d, m1 = i + 2 < t.size() ? (t[i + 2].y - t[i].y) / (t[i + 2].x - t[i].x) : d, s2 = s * s, s3 = s2 * s; return (2 * s3 - 3 * s2 + 1) * t[i].y + (s3 - 2 * s2 + s) * h * m0 + (3 * s2 - 2 * s3) * t[i + 1].y + (s3 - s2) * h * m1; } return t.back().y; }

inline V3 under(const F &f, double x, double z, double y0) { double y = y0; while (f({x, y, z}) > .05 && y < 20) y += .05; return {x, y, z}; }

inline Model index() {
  Model m; V3 n = norm({0, .907, -.417}), c{-4.8, .65, 48.4}; Frame face = frame(c, n, {0, 0, -1}), down = face; down.z = n * -1; Touch t; t.face = c; t.normal = n;
  F handle = loft({{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}}, {{60, -2.4, -13, 15, 16, 0}, {72, 0, -9.6, 15.2, 17, 0}, {84, 1.5, -7, 15.8, 18.4, -10}, {96, 1.7, -5.8, 15.8, 18.2, -10}, {110, 1.5, -6.9, 16, 17.5, -6}, {124, .9, -9.8, 15.6, 17, -4}, {138, .1, -13.8, 14.5, 16.4, -4}, {152, -.7, -18.3, 13.3, 15.4, -3}, {166, -2, -23.6, 12.6, 14.6, 0}, {180, -2.9, -28.4, 11.8, 13.4, 0}, {191, -3.2, -31.6, 10.6, 12, 0}}, 12);
  F head = loft(down, {{-3, 0, 0, 30.2, 30.6}, {0, 0, 0, 30.2, 30.6}, {2.5, 0, 0, 30, 30.4}, {9, 0, .2, 27.2, 27.6}, {17, -.2, 1, 23, 23.4}, {25, -.6, .4, 18.8, 18.2}, {33, -.8, -2, 16.6, 12.4}});
  F shell = common(join(handle, head, 12), below(c, n), 1.6);
  // the trigger fills the mouth of the head
  Outline side({{35.2, -25.4}, {42, -27.6}, {49, -31}, {55, -36.4}, {58.2, -41.6}, {60.6, -41.6}, {64.4, -37}, {68.8, -31.6}, {67.5, -24}, {58, -18}, {46, -17}, {37.5, -20}});
  auto blade = [=](V3 p, double by) { double u = std::fabs(p.x + 5.2) / (17.2 + by), v = std::fabs(p.z - 52) / (17.8 + by), g = std::pow(std::pow(u, 2.05) + std::pow(v, 2.05), 1 / 2.05), l = std::hypot(p.x + 5.2, p.z - 52), d = g > .2 ? l * (1 - 1 / g) : -17 * (1 - g); double w = std::max(-24 - p.y, 0.0) / (19 + by), q = std::pow(std::pow(u * .97, 2.2) + std::pow(w, 2.2), 1 / 2.2), k = std::hypot(p.x + 5.2, std::max(-24 - p.y, 0.0)), e = q > .2 ? k * (1 - 1 / q) : -17 * (1 - q); return smax(d, e, 2); };
  F trigger = [=](V3 p) { return smax(side(p.z, p.y), blade(p, 0), 3.4); }; F well = [=](V3 p) { V3 q = p; q.y += 8; return smax(std::min(side(p.z, p.y), side(q.z, q.y)) - .7, blade(p, .7), 3.4); };
  shell = cut(shell, well, .8);
  // the strap: an arc from over the knuckles to the wrist, the strut that carries it, and where the handle meets it
  Frame a = axis({12, -8, 118}, {0, .907, .42}, {1, 0, 0}); // y points away from the wrist
  Outline band({{-1.7, -14.4}, {3.6, -10.4}, {7, -5}, {7.7, 0}, {7.4, 4.6}, {4, 9.4}, {.6, 13.6}, {-2, 13.6}, {-4.6, 9}, {-6.4, 4}, {-7.1, 0}, {-7.2, -5}, {-6.3, -10}, {-4.8, -14.4}});
  std::vector<P2> R = {{-122, 89}, {-108, 83.4}, {-96, 78}, {-84, 73.4}, {-72, 69.4}, {-60, 66.8}, {-48, 65}, {-36, 64.2}, {-24, 64.2}, {-12, 65.4}, {0, 67.4}, {12, 70.2}, {24, 74.2}, {36, 79.2}, {48, 85.2}, {66, 94}}, H = {{-122, 7.2}, {-108, 5.8}, {-96, 4.6}, {-84, 3.4}, {-72, 2.2}, {-60, 1.2}, {-48, .4}, {-24, -.3}, {0, -.5}, {24, 0}, {36, .8}, {48, 2}, {66, 4.4}};
  F strap = [=](V3 w) { V3 p = a.in(w); double th = atan2(p.y, p.x) * 180 / M_PI; if (th > 150) th -= 360; double k = std::clamp(th, -122.0, 66.0), r = std::hypot(p.x, p.y), d = band(r - table(R, k), p.z - table(H, k)) * .95, e = (std::max(th - 63.5, -119.0 - th)) * M_PI / 180 * r; return smax(d, e, 13); };
  F strut = bar({{{12, -5, 46}, {0, -.42, -.9}, 12, 3}, {{25.5, 1.6, 45.6}, {0, -.42, -.9}, 11.4, 2.5}, {{39, 12.6, 45.6}, {.1, -.4, -.9}, 10.4, 2}, {{56, 23.5, 48.5}, {.25, -.38, -.88}, 11.5, 2}}, 1.6);
  strut = cut(strut, [=](V3 p) { V3 q = face.in(p); return std::max(std::hypot(q.x, q.y) - 28.6, -6 - q.z); }, .5); strut = common(strut, [=](V3 p) { return dot(p - c, n) + .4 - std::max(p.x - 20, 0.0) * 1.5; }, 2);
  // the palm's grip panel, a shade darker, with a gap around it
  F region = [=](V3 p) { double cy = p.z < 110 ? -6.6 : -6.9 - (p.z - 110) * .30; double s = (p.x - 1) * .78 + (p.y - cy) * .62 - 3.2, e = std::max(80 - p.z + (p.y - cy) * .12, p.z - 155 - (p.y - cy) * .2); return smax(s, e, 14); };
  shell = cut(shell, common(grow(region, .55), [=](V3 p) { return -handle(p) - 1.1; }), .5);
  F grip = common(common(grow(handle, .12), region, 1.4), [=](V3 p) { return -handle(p) - 2.4; });
  // the face
  Outline po = oval(0, 0, 27.6, 28); F plate = slab(face, po, -2, -.4, .3); shell = cut(shell, slab(face, Outline(oval(0, 0, 27, 27.4)), -1.9, 5, 0), .2); shell = cut(shell, slab(face, oval(0, 0, 28.2, 28.6), -.75, 5, 0), .9);
  Frame pad{onFace(t, -5.3, 51.25), face.x, face.y, face.z}; { double q = -.06; V3 x = face.x * cos(q) + face.y * sin(q); pad.y = cross(face.z, x); pad.x = x; }
  std::vector<P2> po2; for (int i = 0; i < 24; ++i) { double w = i * M_PI / 12, r = 8.6; po2.push_back({r * cos(w), r * sin(w) + (sin(w) >= 0 ? 5.6 : -5.6)}); } Outline pill(po2, 3);
  plate = cut(plate, slab(pad, pill, -9, 9, 0), .5); shell = cut(shell, common([=](V3 p) { V3 q = pad.in(p); return pill(q.x, q.y); }, [=](V3 p) { return -pad.in(p).z - 3.4; }), 0);
  F dish = [=](V3 p) { V3 q = pad.in(p); double e = pill(q.x, q.y) + .3; return smax(e, std::max(q.z + .9 + .9 * std::clamp(-e / 8.0, 0.0, 1.0), -q.z - 3.2), .6); };
  auto spot = [&](double x, double z) { return Frame{onFace(t, x, z), face.x, face.y, face.z}; };
  auto key = [&](const char *name, int part, double x, double z, double r, double up, int mark) { Frame f = spot(x, z); plate = cut(plate, disc(f, r + .35, -9, 9, 0), .25); shell = cut(shell, disc(f, r + .35, -4.5, 9, 0)); Outline o({{0, -4, true}, {r, -4, true}, {r, up - .8}, {r - .25, up - .25}, {r - .9, up}, {r * .5, up + .3}, {0, up + .4, true}}, 6); m.pieces.push_back({name, part, turned(f, o), kButton, .28, mark, f.o, f.x, f.y, r}); };
  key("a", 1, -19.1, 60.6, 4.4, 1.5, kA); key("b", 2, -21.7, 48.7, 4.4, 1.5, kB); key("system", 7, -10.1, 69.6, 2.9, .6, kSecond);
  Frame s = spot(12.4, 46); double r = 7.2, w = 8.6, up = 8; plate = cut(plate, disc(s, w, -9, 9, 0), .5); shell = cut(shell, disc(s, w + .1, -7, 9, 0));
  m.pieces.push_back({"well", 0, cut(disc(s, w + .6, -7.2, -.8, .1), disc(s, w - .1, -6.2, 5, 0)), kGap, .5});
  m.pieces.push_back({"stick", 4, turned(s, Outline({{0, -5, true}, {7.6, -5, true}, {7.5, -2.6}, {6, -.4}, {4.4, 1}, {3.7, 2}, {3.7, 3.4}, {5, 4}, {r - .4, 4.6}, {r, 5.6}, {r - .15, 7.1}, {r - .8, 7.9}, {r - 1.8, 7.9}, {3, 7.3}, {0, 7.1, true}}, 6)), kRubber, .3});
  Frame l = spot(-9.8, 30.6); plate = cut(plate, disc(l, 1.1, -9, 9, 0)); m.pieces.push_back({"light", 0, disc(l, 1, -1.6, -.55, .1), kGreen, .25});
  shell = cut(join(shell, join(strut, strap, 5), 5), common(grow(region, .55), [=](V3 p) { return std::fabs(handle(p)) - 1.1; }), .5);
  // the catch that tightens the strap, on the handle's end
  Frame k = frame({-2.9, -14.6, 177}, {0, .96, .28}, {0, 0, -1}); shell = cut(shell, disc(k, 6.8, -5, 9, 0), .6); m.pieces.push_back({"catch", 0, disc(k, 6.2, -6, .9, .8), kIndexDark, .4});
  m.pieces.push_back({"pad", 0, dish, kIndexDark, .45}); m.pieces.push_back({"plate", 0, plate, kIndex, .34}); m.pieces.push_back({"shell", 0, shell, kIndex, .65}); m.pieces.push_back({"trigger", 5, trigger, kIndexDark, .45}); m.pieces.push_back({"grip", 6, grip, kIndex, .5});
  m.in = n * -1; m.stick = s.out(0, 0, -3.5); m.trigger = {-5, -23.8, 49.1}; return m;
}

inline Model make(const std::string &n) {
  if (n == "quest3") return touch(quest3Shape());
  if (n == "questpro") { Model m = touch(questProShape()); F shell; for (auto &p : m.pieces) if (p.name == "shell") shell = p.f; std::vector<Piece> eyes;
    for (V3 q : {V3{7, 0, 30.5}, V3{-35, 0, 37}}) { V3 at = under(shell, q.x, q.z, -60); double e = .2; V3 g = norm({shell({at.x + e, at.y, at.z}) - shell({at.x - e, at.y, at.z}), shell({at.x, at.y + e, at.z}) - shell({at.x, at.y - e, at.z}), shell({at.x, at.y, at.z + e}) - shell({at.x, at.y, at.z - e})}); Frame f = frame(at, g, {0, 1, .01}); for (auto &p : m.pieces) if (p.name == "shell") p.f = cut(p.f, disc(f, 3.7, -3, 4, 0), .4); eyes.push_back({"camera", 0, cut(disc(f, 3.4, -3.2, .35, .3), disc(f, 2.2, -.5, 4, 0), .5), kDark, .3}); eyes.push_back({"lens", 0, disc(f, 2.1, -3, -.4, .2), kGap, .3}); }
    Touch t = questProShape(); V3 n2 = norm(t.normal); Frame face = frame(t.face, n2, {0, 0, -1}); Frame f{onFace(t, -14.5, 28.5), face.x, face.y, face.z}; for (auto &p : m.pieces) if (p.name == "plate") p.f = cut(p.f, disc(f, 2.8, -.7, 4, 0), .3); eyes.push_back({"lens", 0, disc(f, 2.2, -1.5, -.3, .3), kGap, .3});
    for (auto &p : eyes) m.pieces.push_back(p); return m; }
  if (n == "quest2") { Outline s({{42.6, -17.6}, {45.2, -13}, {46.4, -8}, {46.1, -3}, {45, 2}, {43, 7}, {40.6, 10.3}, {38.6, 10}, {39.2, 5}, {40.4, 0}, {41.2, -5}, {41.4, -11}, {41, -16.6}}); Frame a = axis({-14, 21, 38}, {-.17, 0, -.985}, {1, 0, 0}); auto past = [=](double by) -> F { return [=](V3 p) { V3 q = a.in(p); return by - std::hypot(q.x, q.y); }; };
    Touch t = quest2Shape(); t.trim = [=](F f) { return cut(f, common(past(43.8), [](V3 p) { return p.z - 35; }, 10), 8); }; // the head ends inside the ring
    Model m = touch(t, turned(a, s), 6); for (auto &c : m.pieces) if (c.name == "plate") c.f = cut(c.f, past(43), 0); return m; }
  if (n == "rifts") { Outline s({{43.2, -11.4}, {45, -7}, {45.9, -3}, {45.7, 1}, {44.8, 5}, {42.9, 9}, {40.2, 12.9}, {38, 12.6}, {37.9, 9}, {38.4, 5}, {39, 1}, {39.5, -3}, {40.2, -7}, {41.6, -11.2}}); return touch(riftSShape(), turned(axis({2.7, 17, 39}, {0, 0, -1}, {1, 0, 0}), s), 6); }
  if (n == "rift") { Touch t = riftShape(); V3 fn = norm(t.normal); Frame a = axis({10, -33.8, 62.6}, {-.165, -.64, -.77}, {-1, 0, 0}); // x toward the palm's side, y up over the face
    Outline s({{56.7, -12.4}, {56.8, -8}, {56.5, -4}, {55.7, 0}, {54.4, 5}, {52.4, 9}, {49.9, 13}, {47.6, 12.8}, {47.3, 9}, {47.7, 5}, {48.4, 0}, {49.7, -4}, {51.7, -8}, {54.4, -12.6}});
    F ring = [=](V3 w) { V3 p = a.in(w); double th = atan2(p.y, p.x) * 180 / M_PI, r = std::hypot(p.x, p.y), d = s(r + .8, p.z); if (th < -90) th += 360; double off = std::max(38 - th, 0.0), o2 = std::max(th - 128, 0.0); (void)off; (void)o2; double gap = std::min(th - 36, 130 - th) * M_PI / 180 * r; return smax(d, gap, 3); };
    ring = common(ring, [=](V3 p) { return p.x < -5 ? dot(p - t.face, fn) : -5; }, 1);
    F arm = bar({{{46, -11.5, 38.5}, {-.2, -.64, -.74}, 12.6, 3.4}, {{39.5, -5.4, 35.6}, {-.22, -.63, -.74}, 12.6, 3.2}, {{31.5, -4.2, 35.6}, {-.28, -.61, -.74}, 12.4, 3}, {{24, -8, 39.2}, {-.34, -.6, -.72}, 12.2, 3}, {{16.5, -13.6, 43}, {-.36, -.6, -.71}, 12, 3}, {{9, -19, 46}, {-.36, -.6, -.71}, 11, 3}}, 1.6);
    arm = common(arm, [=](V3 p) { return dot(p - t.face, fn) + .5 - std::max(p.x - 17, 0.0) * 1.8; }, 2);
    Frame face = frame(t.face, fn, {0, 0, -1}); F all = join(ring, arm, 4); Outline po = t.plate; all = cut(all, [=](V3 p) { V3 q = face.in(p); return std::max(po(q.x, q.y) - .6, -6 - q.z); }, .4);
    return touch(t, all, 5, {{-24.5, 5.6, 59.8}}); }
  if (n == "index") return index();
  fprintf(stderr, "no model %s\n", n.c_str()); exit(1);
}
