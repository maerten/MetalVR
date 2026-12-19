#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <map>
#include <string>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <unordered_map>
#include <vector>
struct V3 { double x = 0, y = 0, z = 0; };
inline V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V3 operator*(V3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
inline double dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline double len(V3 a) { return std::sqrt(dot(a, a)); }
inline V3 norm(V3 a) { double l = len(a); return l > 1e-30 ? a * (1 / l) : V3{0, 0, 0}; }
struct UV { float u = 0, v = 0; bool operator==(const UV &o) const { return u == o.u && v == o.v; } };
struct Tri { int v[3]; UV uv[3]; int mat; };
struct Mesh { std::vector<V3> p, n; std::vector<Tri> t; std::vector<std::string> mats, objs; std::vector<int> obj; };
inline Mesh loadObj(const char *path) {
  int fd = open(path, O_RDONLY); struct stat st; fstat(fd, &st);
  char *d = (char *)mmap(0, st.st_size, PROT_READ, MAP_PRIVATE, fd, 0), *e = d + st.st_size, *s = d;
  Mesh m; std::vector<UV> vt; std::vector<V3> vn; int mat = -1, obj = -1;
  while (s < e) {
    char *nl = (char *)memchr(s, '\n', e - s); if (!nl) nl = e;
    if (s[0] == 'v' && s[1] == ' ') { char *q = s + 2; V3 a; a.x = strtod(q, &q); a.y = strtod(q, &q); a.z = strtod(q, &q); m.p.push_back(a); }
    else if (s[0] == 'v' && s[1] == 't') { char *q = s + 3; UV a; a.u = strtof(q, &q); a.v = strtof(q, &q); vt.push_back(a); }
    else if (s[0] == 'v' && s[1] == 'n') { char *q = s + 3; V3 a; a.x = strtod(q, &q); a.y = strtod(q, &q); a.z = strtod(q, &q); vn.push_back(a); }
    else if (s[0] == 'f') {
      char *q = s + 1; int v[16], t[16], c = 0;
      while (q < nl && c < 16) { while (q < nl && (*q == ' ' || *q == '\r')) ++q; if (q >= nl) break;
        v[c] = strtol(q, &q, 10); t[c] = 0; if (*q == '/') { ++q; if (*q != '/') t[c] = strtol(q, &q, 10); if (*q == '/') { ++q; strtol(q, &q, 10); } } ++c; }
      for (int i = 2; i < c; ++i) { Tri T; int k[3] = {0, i - 1, i}; for (int j = 0; j < 3; ++j) { T.v[j] = v[k[j]] - 1; T.uv[j] = t[k[j]] ? vt[t[k[j]] - 1] : UV{}; } T.mat = mat; m.t.push_back(T); m.obj.push_back(obj); }
    } else if (!strncmp(s, "usemtl ", 7)) { std::string n(s + 7, nl); while (!n.empty() && n.back() == '\r') n.pop_back(); auto it = std::find(m.mats.begin(), m.mats.end(), n); mat = it - m.mats.begin(); if (it == m.mats.end()) m.mats.push_back(n); }
    else if (s[0] == 'o' && s[1] == ' ') { m.objs.push_back(std::string(s + 2, nl)); obj = m.objs.size() - 1; }
    s = nl + 1;
  }
  munmap(d, st.st_size); close(fd); return m;
}
inline void save(const Mesh &m, const char *path) {
  FILE *f = fopen(path, "wb"); uint32_t c[4] = {(uint32_t)m.p.size(), (uint32_t)m.t.size(), (uint32_t)m.mats.size(), (uint32_t)m.objs.size()}; fwrite(c, 4, 4, f);
  fwrite(m.p.data(), sizeof(V3), c[0], f); fwrite(m.n.data(), sizeof(V3), c[0], f); fwrite(m.t.data(), sizeof(Tri), c[1], f); fwrite(m.obj.data(), 4, c[1], f);
  for (auto &list : {m.mats, m.objs}) for (auto &s : list) { uint32_t l = s.size(); fwrite(&l, 4, 1, f); fwrite(s.data(), 1, l, f); }
  fclose(f);
}
inline Mesh load(const char *path) {
  FILE *f = fopen(path, "rb"); Mesh m; uint32_t c[4]; fread(c, 4, 4, f); m.p.resize(c[0]); m.n.resize(c[0]); m.t.resize(c[1]); m.obj.resize(c[1]);
  fread(m.p.data(), sizeof(V3), c[0], f); fread(m.n.data(), sizeof(V3), c[0], f); fread(m.t.data(), sizeof(Tri), c[1], f); fread(m.obj.data(), 4, c[1], f);
  for (uint32_t i = 0; i < c[2] + c[3]; ++i) { uint32_t l; fread(&l, 4, 1, f); std::string s(l, 0); fread(s.data(), 1, l, f); (i < c[2] ? m.mats : m.objs).push_back(s); }
  fclose(f); return m;
}
