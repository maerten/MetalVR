// reduce IN.obj OUT.bin TARGET: quadric edge collapse that keeps texture seams and open edges where they are
#include "mesh.h"
struct Q { double m[10] = {}; Q() {} Q(V3 n, double d, double w) { double a = n.x, b = n.y, c = n.z; double k[10] = {a*a, a*b, a*c, a*d, b*b, b*c, b*d, c*c, c*d, d*d}; for (int i = 0; i < 10; ++i) m[i] = k[i] * w; }
  void add(const Q &o) { for (int i = 0; i < 10; ++i) m[i] += o.m[i]; }
  double at(V3 p) const { double x = p.x, y = p.y, z = p.z; return m[0]*x*x + 2*m[1]*x*y + 2*m[2]*x*z + 2*m[3]*x + m[4]*y*y + 2*m[5]*y*z + 2*m[6]*y + m[7]*z*z + 2*m[8]*z + m[9]; } };
static double det(double a, double b, double c, double d, double e, double f, double g, double h, double i) { return a*(e*i-f*h) - b*(d*i-f*g) + c*(d*h-e*g); }
int main(int, char **v) {
  Mesh m = (std::string(v[1]).ends_with(".bin") ? load(v[1]) : loadObj(v[1])); size_t target = atoi(v[3]); size_t nv = m.p.size();
  fprintf(stderr, "%zu vertices, %zu triangles\n", nv, m.t.size());
  // weld vertices at one place (within one part)
  { std::unordered_map<uint64_t, std::vector<int>> h; h.reserve(nv); std::vector<int> part(nv, -1), to(nv); for (size_t i = 0; i < m.t.size(); ++i) for (int k : m.t[i].v) part[k] = m.obj[i];
    size_t same = 0; for (size_t i = 0; i < nv; ++i) { uint64_t key = 1469598103934665603ull; for (double c : {m.p[i].x, m.p[i].y, m.p[i].z, (double)part[i]}) { uint64_t b; memcpy(&b, &c, 8); key = (key ^ b) * 1099511628211ull; key ^= key >> 29; }
      auto &l = h[key]; int f = -1; for (int o : l) if (part[o] == part[i] && m.p[o].x == m.p[i].x && m.p[o].y == m.p[i].y && m.p[o].z == m.p[i].z) { f = o; break; }
      if (f < 0) { l.push_back(i); f = i; } else ++same; to[i] = f; }
    for (auto &t : m.t) for (int &k : t.v) k = to[k]; fprintf(stderr, "welded %zu\n", same); }
  std::vector<char> dead(m.t.size(), 0), lock(nv, 0); size_t alive = 0;
  for (size_t i = 0; i < m.t.size(); ++i) { auto &t = m.t[i]; if (t.v[0] == t.v[1] || t.v[1] == t.v[2] || t.v[0] == t.v[2]) dead[i] = 1; else ++alive; }
  std::vector<Q> q(nv); m.n.assign(nv, {});
  std::vector<int> start(nv + 1), ref;
  auto refs = [&] { std::fill(start.begin(), start.end(), 0); for (size_t i = 0; i < m.t.size(); ++i) if (!dead[i]) for (int k : m.t[i].v) ++start[k + 1]; for (size_t i = 0; i < nv; ++i) start[i + 1] += start[i];
    ref.resize(start[nv]); std::vector<int> at(start.begin(), start.end() - 1); for (size_t i = 0; i < m.t.size(); ++i) if (!dead[i]) for (int k : m.t[i].v) ref[at[k]++] = i; };
  auto compact = [&] { size_t j = 0; for (size_t i = 0; i < m.t.size(); ++i) if (!dead[i]) { m.t[j] = m.t[i]; m.obj[j] = m.obj[i]; ++j; } m.t.resize(j); m.obj.resize(j); dead.assign(j, 0); };
  compact(); refs();
  for (auto &t : m.t) { V3 a = cross(m.p[t.v[1]] - m.p[t.v[0]], m.p[t.v[2]] - m.p[t.v[0]]); double l = len(a); V3 n = norm(a); Q k(n, -dot(n, m.p[t.v[0]]), l); for (int i : t.v) { q[i].add(k); m.n[i] = m.n[i] + a; } }
  size_t seams = 0, open = 0;
  for (size_t i = 0; i < nv; ++i) { std::map<int, int> c; bool first = true, seam = false; UV u; for (int r = start[i]; r < start[i + 1]; ++r) { auto &t = m.t[ref[r]]; int k = t.v[0] == (int)i ? 0 : t.v[1] == (int)i ? 1 : 2; if (first) u = t.uv[k], first = false; else if (!(u == t.uv[k])) seam = true; ++c[t.v[(k + 1) % 3]]; ++c[t.v[(k + 2) % 3]]; }
    bool o = false; for (auto &x : c) o |= x.second != 2; seams += seam; open += o; lock[i] = seam || o; m.n[i] = norm(m.n[i]); }
  fprintf(stderr, "%zu on texture seams, %zu on open edges\n", seams, open);
  std::vector<size_t> left(m.objs.size()); for (int o : m.obj) ++left[o];
  double thr = 1e-18; size_t before = alive; std::vector<char> moved(nv);
  auto corner = [&](int tri, int vert) { auto &t = m.t[tri]; return t.v[0] == vert ? 0 : t.v[1] == vert ? 1 : 2; };
  for (int pass = 0; pass < 400 && alive > target && thr < (getenv("CAP") ? atof(getenv("CAP")) : 3e-10); ++pass) {
    compact(); refs(); std::fill(moved.begin(), moved.end(), 0); size_t done = 0;
    for (size_t i = 0; i < m.t.size() && alive > target; ++i) { if (dead[i] || left[m.obj[i]] < 1500) continue;
      for (int e = 0; e < 3; ++e) { int a = m.t[i].v[e], b = m.t[i].v[(e + 1) % 3]; if (moved[a] || moved[b] || (lock[a] && lock[b])) continue; if (lock[b]) std::swap(a, b);
        // a stays (and stays put when locked), b goes
        Q s = q[a]; s.add(q[b]); V3 pa = m.p[a], pb = m.p[b], p = pa; double cost;
        if (lock[a]) cost = s.at(pa); else { double D = det(s.m[0], s.m[1], s.m[2], s.m[1], s.m[4], s.m[5], s.m[2], s.m[5], s.m[7]); V3 mid = (pa + pb) * 0.5; bool good = false;
          if (std::fabs(D) > 1e-22) { p = {-det(s.m[3], s.m[1], s.m[2], s.m[6], s.m[4], s.m[5], s.m[8], s.m[5], s.m[7]) / D, det(s.m[0], s.m[3], s.m[2], s.m[1], s.m[6], s.m[5], s.m[2], s.m[8], s.m[7]) / D * -1, -det(s.m[0], s.m[1], s.m[3], s.m[1], s.m[4], s.m[6], s.m[2], s.m[5], s.m[8]) / D}; good = len(p - mid) < 2 * len(pa - pb); }
          if (!good) { p = mid; for (V3 c : {pa, pb}) if (s.at(c) < s.at(p)) p = c; } cost = s.at(p); }
        cost = std::fabs(cost) + 1e-9 * dot(pa - pb, pa - pb) * len(pa - pb); if (cost > thr) continue;
        UV keep; bool have = false, ok = true; int shared = 0;
        for (int r = start[b]; r < start[b + 1] && ok; ++r) { auto &t = m.t[ref[r]]; if (dead[ref[r]]) continue; for (int k = 0; k < 3; ++k) if (t.v[k] == a) { ++shared; if (!have) keep = t.uv[k], have = true; else if (!(keep == t.uv[k])) ok = false; } }
        if (!ok || shared != 2) continue;
        { std::vector<int> na, nb; for (int r = start[a]; r < start[a + 1]; ++r) if (!dead[ref[r]]) for (int k : m.t[ref[r]].v) if (k != a && k != b) na.push_back(k); for (int r = start[b]; r < start[b + 1]; ++r) if (!dead[ref[r]]) for (int k : m.t[ref[r]].v) if (k != a && k != b) nb.push_back(k);
          for (auto *l : {&na, &nb}) { std::sort(l->begin(), l->end()); l->erase(std::unique(l->begin(), l->end()), l->end()); } std::vector<int> c; std::set_intersection(na.begin(), na.end(), nb.begin(), nb.end(), std::back_inserter(c)); if (c.size() != 2) continue;
          // a neighbour moved in this pass has triangles the lists of this pass do not know
          for (auto *l : {&na, &nb}) for (int k : *l) if (moved[k]) ok = false; if (!ok) continue; }
        if (getenv("EDGE")) { static const double E = atof(getenv("EDGE")); for (int w : {a, b}) for (int r = start[w]; r < start[w + 1] && ok; ++r) if (!dead[ref[r]]) for (int k : m.t[ref[r]].v) if (k != a && k != b && len(m.p[k] - p) > E) ok = false; if (!ok) continue; }
        for (int w : {a, b}) for (int r = start[w]; r < start[w + 1] && ok; ++r) { auto &t = m.t[ref[r]]; if (dead[ref[r]]) continue; int k = corner(ref[r], w), o1 = t.v[(k + 1) % 3], o2 = t.v[(k + 2) % 3]; if (o1 == a || o1 == b || o2 == a || o2 == b) continue;
          V3 d1 = norm(m.p[o1] - p), d2 = norm(m.p[o2] - p); if (std::fabs(dot(d1, d2)) > 0.9995) ok = false; V3 nn = norm(cross(d1, d2)), on = norm(cross(m.p[o1] - m.p[w], m.p[o2] - m.p[w])); if (dot(nn, on) < 0.35) ok = false; }
        if (!ok) continue;
        double f = 0; { V3 d = pb - pa; double l = dot(d, d); if (l > 0) f = std::clamp(dot(p - pa, d) / l, 0.0, 1.0); }
        UV ub; for (int r = start[b]; r < start[b + 1]; ++r) if (!dead[ref[r]]) { ub = m.t[ref[r]].uv[corner(ref[r], b)]; break; }
        UV nu = lock[a] ? keep : UV{float(keep.u + (ub.u - keep.u) * f), float(keep.v + (ub.v - keep.v) * f)};
        for (int r = start[b]; r < start[b + 1]; ++r) { int T = ref[r]; if (dead[T]) continue; auto &t = m.t[T]; if (t.v[0] == a || t.v[1] == a || t.v[2] == a) { dead[T] = 1; --alive; --left[m.obj[T]]; continue; } int k = corner(T, b); t.v[k] = a; t.uv[k] = nu; }
        if (!lock[a]) for (int r = start[a]; r < start[a + 1]; ++r) if (!dead[ref[r]]) m.t[ref[r]].uv[corner(ref[r], a)] = nu;
        m.p[a] = p; m.n[a] = norm(m.n[a] * (1 - f) + m.n[b] * f); q[a] = s; moved[a] = moved[b] = 1; ++done; break; } }
    if (pass % 10 == 0 || alive <= target) fprintf(stderr, "pass %d: %zu triangles, threshold %.2e\n", pass, alive, thr);
    if (alive > before * 0.93) thr *= 2.2; before = alive; (void)done;
  }
  compact(); std::vector<int> to(nv, -1); Mesh o; o.mats = m.mats; o.objs = m.objs; o.obj = m.obj; for (auto &t : m.t) { Tri T = t; for (int &k : T.v) { if (to[k] < 0) { to[k] = o.p.size(); o.p.push_back(m.p[k]); o.n.push_back(m.n[k]); } k = to[k]; } o.t.push_back(T); }
  save(o, v[2]); std::vector<size_t> c(o.objs.size()); for (int x : o.obj) ++c[x]; for (size_t i = 0; i < c.size(); ++i) fprintf(stderr, "  %s: %zu\n", o.objs[i].substr(0, 24).c_str(), c[i]);
}
