#include "../src/round_map.h"
#include "check.h"

#include <math.h>
#include <string.h>
#include <stdlib.h>
#include <vector>

static int width8(const char *s) { return 8 * (int)strlen(s); }

struct Rig {
  std::vector<std::vector<uint16_t>> px; std::vector<TileLabels> lb; std::vector<Slot> s; TileCache c;
  explicit Rig(int n) : px(n, std::vector<uint16_t>(65536)), lb(n), s(n), c(s.data(), n) {
    for (int i = 0; i < n; i++) { s[i].px = px[i].data(); s[i].labels = &lb[i]; } }
  static uint16_t color(const TileKey &k) { return (uint16_t)(k.z << 11 | (k.x & 31) << 6 | (k.y & 31) << 1 | 1); }
  Slot *put(TileKey k) { Placed p{k, 0, 0}; Slot *t = c.claim(&p, 1); if (!t) return c.find(k);
    for (int i = 0; i < 65536; i++) { t->px[i] = color(k); } t->labels->n = 0; c.done(t, true); return t; }
};

int main() {
  // The circle: symmetric, inside the screen, and of the right area
  long area = 0;
  for (int y = 0; y < 466; y++) { int a, b, c, d; roundSpan(y, 466, 466, &a, &b); roundSpan(465 - y, 466, 466, &c, &d);
    OK(a == c && b == d && a + b == 466 && a >= 0); area += b - a; }
  OK(fabs(area - M_PI * 233 * 233) < 400);
  OK(roundHolds(200, 200, 260, 220, 466, 466)); OK(!roundHolds(0, 0, 40, 16, 466, 466)); OK(!roundHolds(420, 220, 470, 236, 466, 466));

  // Zooming keeps the point under the finger, to a pixel, all the way in and out
  Camera c; c.z = 5; c.center(35.681, 139.767);
  { double la, lo; c.latLon(&la, &lo); OK(fabs(la - 35.681) < 1e-4 && fabs(lo - 139.767) < 1e-4); }
  for (int z = 6; z <= 18; z++) {
    const double fx = (double)c.wx + (100 - 233) * (double)(1 << (18 - c.z)), k = 1 << (18 - z);
    OK(c.zoomAt(100, 300, z)); const double gx = (double)c.wx + (100 - 233) * k; OK(fabs(fx - gx) <= k + 1);
  }
  OK(!c.zoomAt(1, 1, 19)); OK(c.z == 18);
  { Camera a; a.z = 9; a.center(35, 139); const Camera b = a; a.pan(37, -52); a.pan(-37, 52); OK(a.wx == b.wx && a.wy == b.wy); }
  { Camera a; a.z = 1; a.center(80, 0); OK(a.top() >= 0); a.pan(0, -5000); OK(a.top() + a.h <= 512 + 1); a.pan(3000, 0); OK(a.wx >= 0 && a.wx < geoWorldSizeRef()); }

  // Every pixel of the circle belongs to a visible tile, wherever the map is
  for (int z : {1, 2, 5, 14, 18}) for (int i = 0; i < 40; i++) {
    Camera a; a.z = z; a.center(-80 + i * 4, -180 + i * 9.3);
    Placed v[16]; const int n = visibleTiles(a, v, 16); OK(n > 0 && n <= 9);
    bool all = true;
    for (int y = 0; y < 466; y += 5) { int x0, x1; roundSpan(y, 466, 466, &x0, &x1);
      if (a.top() + y < 0 || a.top() + y >= geoWorldSize(z)) continue;
      for (int x = x0; x < x1; x += 5) { bool in = false; for (int k = 0; k < n; k++) in |= x >= v[k].sx && x < v[k].sx + 256 && y >= v[k].sy && y < v[k].sy + 256; all &= in; } }
    OK(all);
    for (int k = 0; k < n; k++) OK(v[k].key.x >= 0 && v[k].key.x < (1 << z) && v[k].key.y >= 0 && v[k].key.y < (1 << z));
  }

  // The cache: nearest first, wanted tiles are never thrown out
  { Rig r(12); Camera a; a.z = 10; a.center(35.681, 139.767); Placed v[16]; const int n = visibleTiles(a, v, 16);
    for (int i = 0; i < n; i++) { Slot *s = r.c.claim(v, n); OK(s && s->key == v[i].key); r.c.done(s, true); }
    OK(!r.c.claim(v, n));
    for (int i = 0; i < 30; i++) { a.pan(-200, 0); Placed w[16]; const int m = visibleTiles(a, w, 16); while (Slot *s = r.c.claim(w, m)) r.c.done(s, true);
      for (int k = 0; k < m; k++) OK(r.c.find(w[k].key)); }
    Rig small(2); Slot *p = small.c.claim(v, n); small.c.done(p, true); p = small.c.claim(v, n); small.c.done(p, true); OK(!small.c.claim(v, n)); }   // no thrashing

  // A frame: own tile, enlarged ancestor, the four below, background. Nothing outside the circle
  { Rig r(16); Camera a; a.z = 10; a.center(35.681, 139.767); std::vector<uint16_t> fb(466 * 466, 0xDEAD);
    Placed v[16]; const int n = visibleTiles(a, v, 16); const TileKey k = v[0].key; const long mid = 233L * 466 + 233;
    OK(compose(fb.data(), a, r.c, 0x1111) == n); OK(fb[mid] == 0x1111);
    r.put({7, k.x >> 3, k.y >> 3}); compose(fb.data(), a, r.c, 0x1111); OK(fb[mid] == Rig::color({7, k.x >> 3, k.y >> 3}));
    for (int i = 0; i < 4; i++) r.put({11, k.x * 2 + (i & 1), k.y * 2 + (i >> 1)});
    compose(fb.data(), a, r.c, 0x1111); { const int q = (233 - v[0].sx) / 128 + 2 * ((233 - v[0].sy) / 128); OK(fb[mid] == Rig::color({11, k.x * 2 + (q & 1), k.y * 2 + (q >> 1)})); }
    r.put(k); OK(compose(fb.data(), a, r.c, 0x1111) == n - 1); OK(fb[mid] == Rig::color(k));
    bool clean = true, full = true;
    for (int y = 0; y < 466; y++) { int x0, x1; roundSpan(y, 466, 466, &x0, &x1); for (int x = 0; x < 466; x++) { const bool in = x >= x0 && x < x1; if (in) full &= fb[y * 466L + x] != 0xDEAD; else clean &= fb[y * 466L + x] == 0xDEAD; } }
    OK(clean && full); }
  { // the enlarged ancestor lines up with the tile itself
    Rig r(4); Camera a; a.z = 10; a.center(35.681, 139.767); Placed v[16]; visibleTiles(a, v, 16); const TileKey k = v[0].key;
    Slot *s = r.put({9, k.x >> 1, k.y >> 1}); for (int i = 0; i < 65536; i++) { s->px[i] = (uint16_t)((i % 256) << 8 | i / 256); }
    std::vector<uint16_t> fb(466 * 466); compose(fb.data(), a, r.c, 0); const uint16_t c0 = fb[233L * 466 + 233];
    OK((c0 >> 8) == (k.x & 1) * 128 + (233 - v[0].sx) / 2); OK((c0 & 255) == (k.y & 1) * 128 + (233 - v[0].sy) / 2); }

  // Labels: by rank, no overlap, inside the circle
  { Rig r(9); Camera a; a.z = 10; a.center(35.681, 139.767); Placed v[16]; const int n = visibleTiles(a, v, 16);
    for (int i = 0; i < n; i++) { Slot *s = r.put(v[i].key); for (int j = 0; j < 40; j++) { Label l; snprintf(l.text, sizeof l.text, "P%d-%d", i, j); l.rank = (int16_t)((j * 7 + i) % 40); l.x = (int16_t)(j * 53 % 256); l.y = (int16_t)(j * 97 % 256); s->labels->add(l); }
      OK(s->labels->n == TileLabels::MAX); for (int j = 1; j < TileLabels::MAX; j++) OK(s->labels->at[j - 1].rank <= s->labels->at[j].rank); }
    ScreenLabel o[32]; const int m = placeLabels(a, r.c, 16, width8, o, 32); OK(m > 8);
    for (int i = 0; i < m; i++) { OK(roundHolds(o[i].x - o[i].w / 2, o[i].y - 8, o[i].x + o[i].w / 2, o[i].y + 8, 466, 466));
      for (int j = 0; j < i; j++) OK(abs(o[i].x - o[j].x) >= (o[i].w + o[j].w) / 2 || abs(o[i].y - o[j].y) >= 16); } }
  return DONE();
}
