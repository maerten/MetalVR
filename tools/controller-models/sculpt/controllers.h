// The controllers, the right one of each, in SteamVR's frame for its Touch models: +x right, +y up off the palm's back,
// +z toward the wrist, mm
#pragma once
#include "solid.h"
struct Key { double x, z; double r; double up; }; // a button on the face: where, and how far it stands out
struct Touch {
  std::vector<Section> handle; double dome;
  V3 face, normal;                 // a point on the face and the way it looks
  std::vector<Section> head;       // below the face: depth, centre across and up the face, radii
  Outline plate{{{0, 0}, {1, 0}, {0, 1}}};
  V3 front, tip, rear; double trigX, trigW; // the trigger's three points seen from the side (z, y) and its width
  V3 gripTop, gripLow; double gripR, gripOut, gripIn;
  Key a, b, home, stick;
  int shell, plateColor, key, finger;
  double blend = 9;
  bool rim = false;                // the head follows the plate's outline (not round)
  double lip = 1.3;
  std::function<F(F)> trim;        // what is taken off the head before the ring joins it
};
inline V3 onFace(const Touch &t, double x, double z) { V3 n = norm(t.normal); double y = t.face.y - (n.x * (x - t.face.x) + n.z * (z - t.face.z)) / n.y; return {x, y, z}; }

inline Model touch(const Touch &t, F ring = {}, double merge = 5, std::vector<V3> rests = {}) {
  Model m; V3 n = norm(t.normal); Frame face = frame(t.face, n, {0, 0, -1}); // x right, y up the face
  Frame down = face; down.z = n * -1; // the same across, with z into it
  F handle = loft({{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}}, t.handle, t.dome);
  F head = loft(down, t.head, 0, 1);
  if (t.rim) { Outline o = t.plate; head = common(head, [=](V3 p) { V3 q = face.in(p); return o(q.x, q.y) - t.lip + .12 * std::min(q.z, 0.0) * 0; }, 5); }
  F shell = join(handle, head, t.blend);
  if (t.trim) shell = t.trim(shell);
  shell = common(shell, below(t.face, n), 2.2);
  // the trigger: a blade from under the face, hollowed in front, that ends in a lip
  double ax = t.front.x, ay = t.front.y; auto put = [&](double u, double v) { return P2{ax + (t.tip.x - ax) * u + (t.rear.x - ax) * v, ay + (t.tip.y - ay) * u + (t.rear.y - ay) * v}; };
  auto co = [&](double z, double y) { // from the Quest 3's blade to this one's three points
    const double fz = 31.5, fy = -25.5, tz = 53.2, ty = -40.7, rz = 61.6, ry = -30.2; double a = tz - fz, b = rz - fz, c = ty - fy, d = ry - fy, det = a * d - b * c, u = ((z - fz) * d - (y - fy) * b) / det, v = ((y - fy) * a - (z - fz) * c) / det; return put(u, v); };
  std::vector<P2> blade; for (P2 q : {P2{31.5, -24.6}, P2{37.5, -26.9}, P2{44.6, -30.3}, P2{49.4, -35.2}, P2{52.2, -40.2}, P2{54.2, -40.2}, P2{57.6, -35.4}, P2{61.8, -29.8}, P2{62.5, -22}, P2{56, -15}, P2{46, -13.5}, P2{37, -16.5}, P2{32, -21.5}}) blade.push_back(co(q.x, q.y));
  Outline side(blade); double zc = (t.front.x + t.rear.x) / 2, zl = std::fabs(t.rear.x - t.front.x) / 2 + 1.2;
  double top = t.front.y + 3, deep = top - t.tip.y + .5; // seen from the front it ends round
  auto tongue = [=](V3 p, double by) { double u = std::fabs(p.x - t.trigX) / (t.trigW + by + .5), v = std::max(top - p.y, 0.0) / (deep + by), g = std::pow(std::pow(u, 2.0) + std::pow(v, 2.0), .5), l = std::hypot(p.x - t.trigX, std::max(top - p.y, 0.0)); return g > .2 ? l * (1 - 1 / g) : -t.trigW * (1 - g); };
  F trigger = [=](V3 p) { double u = std::fabs(p.x - t.trigX) / t.trigW, v = std::fabs(p.z - zc) / zl, g = std::pow(std::pow(u, 2.1) + std::pow(p.z < zc ? v : v * .55, 2.1), 1 / 2.1), l = std::hypot(p.x - t.trigX, p.z - zc), d = g > .2 ? l * (1 - 1 / g) : -t.trigW * (1 - g); d = smax(d, tongue(p, 0), 2); return std::max(smax(side(p.z, p.y), d, 3.2), dot(p - t.face, n) + 7.6); };
  F well = [=](V3 p) { double u = std::fabs(p.x - t.trigX) / (t.trigW + .7), v = std::fabs(p.z - zc) / (zl + .7), g = std::pow(std::pow(u, 2.1) + std::pow(p.z < zc ? v : v * .55, 2.1), 1 / 2.1), l = std::hypot(p.x - t.trigX, p.z - zc), d = g > .2 ? l * (1 - 1 / g) : -t.trigW * (1 - g); double s = side(p.z, p.y) - .7; V3 q = p; q.y += 7; return std::max(smax(std::min(s, side(q.z, q.y) - .7), d, 3), dot(p - t.face, n) + 7); };
  shell = cut(shell, well, .8);
  // the grip: a pill on the palm's side, standing out further toward the wrist
  V3 ga = t.gripTop, gb = t.gripLow; F pill = [=](V3 p) { double ex = gb.x - ga.x, ey = gb.y - ga.y, h = std::clamp(((p.z - ga.x) * ex + (p.y - ga.y) * ey) / (ex * ex + ey * ey), 0.0, 1.0); return std::hypot(p.z - ga.x - ex * h, p.y - ga.y - ey * h) - t.gripR; };
  double gz = (ga.x + gb.x) / 2; F out = [=](V3 p) { double f = (p.z - gz) / (t.gripR * 1.4); return (t.gripOut + 2.6 - 2.6 * f + 1.2 * f * f - p.x) * .9; };
  F grip = common(common(pill, out, 2.6), [=](V3 p) { return p.x - t.gripIn; }, 0);
  shell = cut(shell, common(grow(pill, .55), [=](V3 p) { return p.x - t.gripIn - 1; }), .6);
  // the face plate
  F plate = slab(face, t.plate, -1.6, .22, .22); // it laps over the rim's edge, so the line between them is the plate's own
  shell = cut(shell, [=](V3 p) { V3 q = face.in(p); return std::max(t.plate(q.x, q.y) + .5, -1.4 - q.z); }, 0);
  auto spot = [&](const Key &k) { return Frame{onFace(t, k.x, k.z), face.x, face.y, face.z}; };
  auto key = [&](const char *name, int part, const Key &k, int mark) { Frame f = spot(k); double up = k.up + .22; plate = cut(plate, disc(f, k.r + .35, -9, 9, 0), .25); shell = cut(shell, disc(f, k.r + .35, -4.5, 9, 0));
    Outline o({{0, -4, true}, {k.r, -4, true}, {k.r, up - .75}, {k.r - .22, up - .25}, {k.r - .8, up}, {k.r * .5, up + .28}, {0, up + .36, true}}, 6); m.pieces.push_back({name, part, turned(f, o), t.key, .28, mark, f.o, f.x, f.y, k.r}); };
  key("a", 1, t.a, kA); key("b", 2, t.b, kB); key("home", 3, t.home, kHome);
  Frame s = spot(t.stick); double r = t.stick.r, w = r + 1.1, H = t.stick.up + .2;
  plate = cut(plate, disc(s, w, -9, 9, 0), .5); shell = cut(shell, disc(s, w + .1, -7, 9, 0));
  m.pieces.push_back({"well", 0, cut(disc(s, w + .6, -7.2, -.5, .1), disc(s, w - .1, -6.2, 5, 0)), kGap, .5});
  m.pieces.push_back({"stick", 4, turned(s, Outline({{0, -5, true}, {w - 1.2, -5, true}, {w - 1.1, -2.6}, {w - 2.6, -.4}, {4.2, 1.2}, {3.4, 2.6}, {3.35, H - 4.6}, {4.6, H - 3.9}, {r - .5, H - 3.2}, {r, H - 2.2}, {r - .15, H - .9}, {r - .8, H - .1}, {r - 1.7, H - .05}, {r - 2.5, H - .75}, {r * .4, H - 1.2}, {0, H - 1.3, true}}, 6)), kRubber, .3});
  if (ring) shell = cut(join(shell, ring, merge), well, .8); // over the finished face
  for (V3 q : rests) { Frame f{onFace(t, q.x, q.z), face.x, face.y, face.z}; plate = cut(plate, disc(f, q.y + .2, -.75, 9, 0), .2); m.pieces.push_back({"rest", 0, disc(f, q.y, -1.2, -.02, .2), kDark, .3}); }
  m.pieces.push_back({"plate", 0, plate, t.plateColor, .34});
  m.pieces.push_back({"shell", 0, shell, t.shell, .6});
  m.pieces.push_back({"trigger", 5, trigger, t.finger, .45});
  m.pieces.push_back({"grip", 6, grip, t.finger, .45});
  m.in = n * -1; m.stick = s.out(0, 0, -3.5); m.trigger = {0, t.front.y + 1, t.front.x + 6};
  return m;
}
inline Outline oval(double cx, double cy, double rx, double ry, double n = 2) { std::vector<P2> q; for (int i = 0; i < 32; ++i) { double a = i * M_PI / 16, c = cos(a), s = sin(a), k = std::pow(std::pow(std::fabs(c), n) + std::pow(std::fabs(s), n), -1 / n); q.push_back({cx + rx * c * k, cy + ry * s * k}); } return Outline(q, 4); }

inline Touch quest3Shape() {
  Touch t; t.normal = {-.008, .817, -.577}; t.face = {-7.7, 1.78, 47.5};
  t.handle = {{62, 4.4, -1.5, 15.2, 18.6, 6}, {76, 5.6, -1.4, 15.2, 19.2, 8}, {91, 6.3, -1.9, 15.2, 20.5, 11}, {105, 6.5, -2.5, 15.2, 21, 14}, {119, 7, -2.9, 15.2, 21, 14}, {133, 7, -3.3, 14.6, 20.6, 15}, {146.9, 6.6, -3.5, 14, 20, 16}}; t.dome = 27;
  t.head = {{-3, 0, 0, 33.5, 31.1}, {0, 0, 0, 33.6, 31.2}, {3, 0, -.2, 33.2, 31.1}, {8, .2, -1, 31.4, 30.4}, {14, 0, -1.6, 28.2, 28}, {21, -1, -2.8, 23.8, 21}, {28, -2.6, -2.6, 19.4, 14.4}, {35, -4, -1.9, 15.8, 9.4}};
  t.plate = oval(0, 0, 32.2, 29.8);
  t.front = {31.5, -25.5}; t.tip = {53.2, -40.9}; t.rear = {61.6, -30.2}; t.trigX = -12.6; t.trigW = 15.4;
  t.gripTop = {91, 2.2}; t.gripLow = {84.5, -11.5}; t.gripR = 6.9; t.gripOut = -16; t.gripIn = -3;
  t.a = {-6.2, 55.4, 5, 1.7}; t.b = {-16.4, 44.7, 5, 1.7}; t.home = {10.1, 57, 4.5, .25}; t.stick = {5.2, 41.4, 6.9, 9.6};
  t.shell = kWhite; t.plateColor = kFace; t.key = kButton; t.finger = kWhite; return t;
}
inline Touch questProShape() {
  Touch t = quest3Shape(); t.normal = {.018, .849, -.528}; t.face = {-9, 2.55, 47.4}; t.plate = oval(0, 0, 32.4, 30);
  t.gripTop = {91.5, 1}; t.gripLow = {85, -12.5};
  t.a = {-5.9, 56.5, 5, 1.5}; t.b = {-16.3, 45.4, 5, 1.5}; t.home = {10.4, 58.2, 4.5, .25}; t.stick = {4.1, 43, 6.9, 9.6};
  t.shell = kBlack; t.plateColor = kBlackFace; t.key = kButton; t.finger = kBlack; return t;
}

inline Touch quest2Shape() {
  Touch t = quest3Shape(); t.normal = {-.105, .796, -.596}; t.face = {-13, -5, 50.7};
  t.handle = {{66, -1, -4, 15, 18.6, 0}, {78, 1.2, -4, 15.2, 19.4, 2}, {91, 2.9, -4.2, 15.5, 20.8, 4}, {105, 3.3, -4.8, 15.3, 21.5, 6}, {119, 3.8, -5.1, 14.9, 21.7, 4}, {133, 3.7, -5.6, 14.6, 21.4, 3}, {150, 3.2, -6, 14.2, 20.6, 0}}; t.dome = 27;
  t.head = {{-3, 0, 0, 32.6, 32.9}, {0, 0, 0, 32.7, 33}, {3, 0, -.2, 32.4, 32.8}, {8, .2, -1, 30.6, 31}, {14, .4, -1.8, 27.2, 27.6}, {21, 0, -3.2, 22.4, 20.6}, {28, -.8, -3.4, 17.6, 14.4}, {34, -1.4, -3.4, 14.2, 9.6}};
  t.plate = oval(0, 0, 31.2, 31.5);
  t.front = {38.3, -28.6}; t.tip = {57.3, -43.9}; t.rear = {62, -33.6}; t.trigX = -11.5; t.trigW = 13;
  t.gripTop = {91.5, -3.7}; t.gripLow = {85.5, -15.8}; t.gripR = 6.8; t.gripOut = -18.8; t.gripIn = -5;
  t.a = {-12.45, 62.75, 5, 1.7}; t.b = {-20.5, 53.25, 5, 1.7}; t.home = {5.05, 65, 4.5, .25}; t.stick = {.65, 50.1, 6.8, 9.4}; return t;
}
inline Touch riftSShape() {
  Touch t = quest3Shape(); t.normal = {0, .85, -.527}; t.face = {2.5, -4.6, 55};
  t.handle = {{66, 4, -7.5, 14.4, 17.6, 0}, {78, 4.4, -6.8, 14.8, 18.8, 0}, {91, 4.4, -6.5, 15, 20.2, 1}, {105, 3.4, -6.4, 14.5, 20.6, 2}, {119, 2.9, -6.1, 13.8, 20.4, 1}, {130, 2.4, -5.8, 13, 19.8, 0}, {141.3, 1.8, -5.7, 12.4, 19, 0}}; t.dome = 25;
  t.rim = true; t.plate = Outline({{0, -28.6}, {6.5, -26.4}, {12, -17}, {18, -4}, {22.6, 8}, {22.4, 18}, {16, 26}, {0, 29.5}, {-16, 26}, {-22.4, 18}, {-22.6, 8}, {-18, -4}, {-12, -17}, {-6.5, -26.4}});
  t.head = {{-3, 0, 0, 34, 36}, {0, 0, 0, 34, 36}, {6, 0, 2, 31, 33}, {12, 0, 4.5, 26.5, 27}, {19, 0, 6.5, 21, 20}, {26, 0, 7, 16.6, 14.6}, {33, 0, 6, 13.2, 10.2}};
  t.front = {37.1, -28}; t.tip = {55.6, -43.9}; t.rear = {60.4, -33.6}; t.trigX = 2.2; t.trigW = 12.8;
  t.gripTop = {90.5, -5.9}; t.gripLow = {85.6, -15.2}; t.gripR = 6.5; t.gripOut = -16; t.gripIn = -4;
  t.a = {-5.3, 58.9, 4.8, 1.8}; t.b = {-9.5, 47.2, 4.8, 1.8}; t.home = {2.6, 74.6, 4.3, .3}; t.stick = {10.8, 45.3, 6.5, 9};
  t.shell = kBlack; t.plateColor = kBlackFace; t.key = kButton; t.finger = kBlack; return t;
}
inline Touch riftShape() {
  Touch t = quest3Shape(); t.normal = {0, .773, -.635}; t.face = {-6.8, -4.6, 52};
  t.handle = {{64, 3.4, -7, 13.6, 17.6, 0}, {78, 5.8, -7.2, 14, 19.2, 0}, {91, 6.8, -7.3, 14.1, 19.5, 0}, {112, 7.2, -7.5, 14.1, 19.5, 0}, {124, 7, -7.6, 14, 19.4, 0}, {138.6, 6.3, -7.6, 13.8, 19.2, 0}}; t.dome = 21;
  t.head = {{-3, 0, 0, 28.5, 28.5}, {0, 0, 0, 28.6, 28.6}, {5, 0, 0, 28.4, 28.4}, {10, .2, .6, 26, 26}, {16, .4, 1, 20.4, 20}, {22, .4, -.6, 16, 14.4}, {28, .4, -2, 13.6, 10}};
  t.plate = oval(0, 0, 27.5, 27.5);
  t.front = {36.2, -22.5}; t.tip = {53.3, -45.9}; t.rear = {60.4, -31.4}; t.trigX = -6.3; t.trigW = 13;
  t.gripTop = {91.6, -3.6}; t.gripLow = {84.2, -14.6}; t.gripR = 6.8; t.gripOut = -13.8; t.gripIn = 0;
  t.a = {-11.1, 58.25, 4.9, 1.8}; t.b = {-17.3, 47.8, 4.9, 1.8}; t.home = {3.7, 63.3, 4.4, .3}; t.stick = {1.5, 47.8, 6.6, 9.2};
  t.shell = kBlack; t.plateColor = kBlackFace; t.key = kButton; t.finger = kBlack; return t;
}
