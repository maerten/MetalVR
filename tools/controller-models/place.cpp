// place MODEL.bin left|right OUT.bin: a PSVR2 Sense controller at its real size (the ring 137 mm across), in the frame
// SteamVR's Touch models have: the OpenXR grip pose, put in the middle of the handle, is where theirs is
#include "mesh.h"
int main(int, char **v) { Mesh m = load(v[1]); const bool left = !strcmp(v[2], "left"); const double s = .137, a = 32.5 * M_PI / 180, b = 20.6 * M_PI / 180;
  const V3 palm = left ? V3{.106, .42, -.041} : V3{-.083, .42, -.052}, X{1, 0, 0}, Z{0, -cos(a), -sin(a)}, Y = cross(Z, X), o{left ? .007 : -.007, -.00182941, .1019482};
  auto turn = [&](V3 p) { V3 g{dot(p, X), dot(p, Y), dot(p, Z)}; return V3{g.x, g.y * cos(b) - g.z * sin(b), g.y * sin(b) + g.z * cos(b)}; };
  V3 lo{9, 9, 9}, hi{-9, -9, -9}; for (auto &p : m.p) { p = turn(p - palm) * s + o; lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)}; hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)}; } for (auto &n : m.n) n = turn(n);
  std::vector<int> par(m.p.size()); for (size_t i = 0; i < par.size(); ++i) par[i] = i; auto find = [&](int a) { while (par[a] != a) a = par[a] = par[par[a]]; return a; }; for (auto &t : m.t) { par[find(t.v[0])] = find(t.v[1]); par[find(t.v[1])] = find(t.v[2]); } std::map<int, int> c; for (auto &t : m.t) ++c[find(t.v[0])]; for (auto &[r, n] : c) printf("piece %d triangles at %.4f %.4f %.4f\n", n, m.p[r].x, m.p[r].y, m.p[r].z);
  V3 f = turn({0, 0, 1}); printf("%.4f %.4f %.4f .. %.4f %.4f %.4f; mesh +z is %.3f %.3f %.3f\n", lo.x, lo.y, lo.z, hi.x, hi.y, hi.z, f.x, f.y, f.z); save(m, v[3]); }
