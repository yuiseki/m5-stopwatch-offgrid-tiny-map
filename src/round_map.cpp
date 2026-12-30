#include "round_map.h"

#include <math.h>
#include <string.h>

void roundSpan(int y, int w, int h, int *x0, int *x1) {
  const int d = w < h ? w : h;
  const double r = d / 2.0, dy = y + 0.5 - h / 2.0, q = r * r - dy * dy;
  if (q <= 0) { *x0 = *x1 = w / 2; return; }
  const double half = sqrt(q);
  *x0 = (int)ceil(w / 2.0 - half - 0.5 + 1e-9);
  *x1 = (int)floor(w / 2.0 + half + 0.5 - 1e-9);
  if (*x0 < 0) *x0 = 0;
  if (*x1 > w) *x1 = w;
  if (*x1 < *x0) *x1 = *x0;
}

bool roundHolds(int x0, int y0, int x1, int y1, int w, int h) {
  if (x0 < 0 || y0 < 0 || x1 > w || y1 > h) return false;
  for (int i = 0; i < 2; i++) {              // a circle is convex: its corners decide
    const int y = i ? y1 - 1 : y0;
    int a, b; roundSpan(y, w, h, &a, &b);
    if (x0 < a || x1 > b) return false;
  }
  return true;
}

void Camera::center(double lat, double lon) { geoLatLonToWorld(lat, lon, GEO_ZREF, &wx, &wy); pan(0, 0); }
void Camera::latLon(double *lat, double *lon) const { geoWorldToLatLon(wx, wy, GEO_ZREF, lat, lon); }

void Camera::pan(int dx, int dy) {
  const int32_t size = geoWorldSizeRef();
  wx = geoWrapX(wx - geoStepRef(dx, z), size);
  // The screen may not leave the world at the top and bottom
  const int32_t half = geoStepRef(h / 2, z);
  wy = geoClampY(wy - geoStepRef(dy, z), size, half < size / 2 ? half : size / 2);
}

bool Camera::zoomAt(int sx, int sy, int nz) {
  if (nz < ZMIN) nz = ZMIN;
  if (nz > ZMAX) nz = ZMAX;
  if (nz == z) return false;
  const int ox = sx - w / 2, oy = sy - h / 2;
  wx += geoStepRef(ox, z) - geoStepRef(ox, nz);
  wy += geoStepRef(oy, z) - geoStepRef(oy, nz);
  z = nz;
  pan(0, 0);
  return true;
}

static int floorDiv(int32_t a, int b) { return (int)(a >= 0 ? a / b : -((-a + b - 1) / b)); }

int visibleTiles(const Camera &c, Placed *out, int cap) {
  const int32_t l = c.left(), t = c.top();
  const int nt = 1 << c.z;
  int n = 0;
  long dist[64];
  if (cap > 64) cap = 64;
  for (int ty = floorDiv(t, 256); ty <= floorDiv(t + c.h - 1, 256); ty++) {
    if (ty < 0 || ty >= nt) continue;
    for (int tx = floorDiv(l, 256); tx <= floorDiv(l + c.w - 1, 256); tx++) {
      const int sx = tx * 256 - l, sy = ty * 256 - t;
      // The point of the tile nearest to the centre of the circle
      const long nx = c.w / 2 < sx ? sx : c.w / 2 > sx + 255 ? sx + 255 : c.w / 2;
      const long ny = c.h / 2 < sy ? sy : c.h / 2 > sy + 255 ? sy + 255 : c.h / 2;
      const long r = (c.w < c.h ? c.w : c.h) / 2 + 1;
      if ((nx - c.w / 2) * (nx - c.w / 2) + (ny - c.h / 2) * (ny - c.h / 2) > r * r) continue;
      const long mx = sx + 128 - c.w / 2, my = sy + 128 - c.h / 2, d = mx * mx + my * my;
      if (n == cap) return n;
      int i = n++;
      while (i > 0 && dist[i - 1] > d) { dist[i] = dist[i - 1]; out[i] = out[i - 1]; i--; }
      dist[i] = d;
      out[i] = {{c.z, ((tx % nt) + nt) % nt, ty}, sx, sy};
    }
  }
  return n;
}

void TileLabels::add(const Label &l) {       // sorted by rank; the least important falls off
  if (n == MAX && at[n - 1].rank <= l.rank) return;
  int i = n < MAX ? n++ : n - 1;
  while (i > 0 && at[i - 1].rank > l.rank) { at[i] = at[i - 1]; i--; }
  at[i] = l;
}

Slot *TileCache::find(const TileKey &k) {
  for (int i = 0; i < n_; i++)
    if (s_[i].ready && s_[i].key == k) { s_[i].used = ++clock_; return &s_[i]; }
  return nullptr;
}

Slot *TileCache::claim(const Placed *want, int nWant) {
  const Placed *missing = nullptr;
  for (int i = 0; i < nWant && !missing; i++) if (!find(want[i].key)) missing = &want[i];
  if (!missing) return nullptr;
  Slot *old = nullptr;
  for (int i = 0; i < n_; i++) {
    if (!s_[i].ready) { old = &s_[i]; break; }
    bool wanted = false;
    for (int k = 0; k < nWant; k++) wanted |= s_[i].key == want[k].key;
    if (!wanted && (!old || s_[i].used < old->used)) old = &s_[i];
  }
  if (!old) return nullptr;
  old->ready = false;
  old->key = missing->key;
  return old;
}

void TileCache::done(Slot *s, bool ok) { s->ready = ok; s->used = ++clock_; }
void TileCache::clear() { for (int i = 0; i < n_; i++) s_[i].ready = false; }
int TileCache::ready() const { int k = 0; for (int i = 0; i < n_; i++) k += s_[i].ready; return k; }

// roundSpan() for every row, worked out once: compose() needs each row several times a frame
static const int ROWS = 480;
static int16_t sA[ROWS], sB[ROWS];
static void spans(int w, int h) {
  static int forW = 0, forH = 0;
  if (forW == w && forH == h) return;
  for (int y = 0; y < h && y < ROWS; y++) { int a, b; roundSpan(y, w, h, &a, &b); sA[y] = (int16_t)a; sB[y] = (int16_t)b; }
  forW = w; forH = h;
}

// Copies the part [u, u+side) x [v, v+side) of a tile onto the square of `size` px at (sx, sy)
static void blit(uint16_t *fb, const Camera &c, const uint16_t *px, int u, int v, int side, int sx, int sy, int size) {
  const int y0 = sy < 0 ? 0 : sy, y1 = sy + size > c.h ? c.h : sy + size;
  for (int y = y0; y < y1; y++) {
    int a = sA[y], b = sB[y];
    if (a < sx) a = sx;
    if (b > sx + size) b = sx + size;
    if (a >= b) continue;
    uint16_t *d = fb + (long)y * c.w;
    const uint16_t *s = px + (v + (y - sy) * side / size) * 256 + u;
    if (side == size) memcpy(d + a, s + (a - sx), (size_t)(b - a) * 2);
    else for (int x = a; x < b; x++) d[x] = s[(x - sx) * side / size];
  }
}

static void fill(uint16_t *fb, const Camera &c, int sx, int sy, uint16_t color) {
  for (int y = sy < 0 ? 0 : sy; y < sy + 256 && y < c.h; y++) {
    int a = sA[y], b = sB[y];
    if (a < sx) a = sx;
    if (b > sx + 256) b = sx + 256;
    for (int x = a; x < b; x++) fb[(long)y * c.w + x] = color;
  }
}

int compose(uint16_t *fb, const Camera &c, TileCache &cache, uint16_t background) {
  if (c.h > ROWS) return 0;
  spans(c.w, c.h);
  Placed vis[16];
  const int n = visibleTiles(c, vis, 16);
  int waiting = 0;
  // Above and below the world, which only zoom 1 can show
  const int32_t top = c.top(), size = geoWorldSize(c.z);
  for (int y = 0; y < c.h; y++) if (top + y < 0 || top + y >= size) {
    int a = sA[y], b = sB[y];
    for (int x = a; x < b; x++) fb[(long)y * c.w + x] = background;
  }
  for (int i = 0; i < n; i++) {
    const Placed &p = vis[i];
    if (Slot *s = cache.find(p.key)) { blit(fb, c, s->px, 0, 0, 256, p.sx, p.sy, 256); continue; }
    waiting++;
    Slot *up = nullptr;
    int d = 1;
    for (; d <= 6 && p.key.z - d >= 0 && !up; d++) up = cache.find({p.key.z - d, p.key.x >> d, p.key.y >> d});
    if (up) {
      d--;
      const int side = 256 >> d, m = (1 << d) - 1;
      blit(fb, c, up->px, (p.key.x & m) * side, (p.key.y & m) * side, side, p.sx, p.sy, 256);
    } else {
      fill(fb, c, p.sx, p.sy, background);
    }
    if (p.key.z < Camera::ZMAX) for (int k = 0; k < 4; k++)          // sharper than an ancestor
      if (Slot *s = cache.find({p.key.z + 1, p.key.x * 2 + (k & 1), p.key.y * 2 + (k >> 1)}))
        blit(fb, c, s->px, 0, 0, 256, p.sx + (k & 1) * 128, p.sy + (k >> 1) * 128, 128);
  }
  return waiting;
}

int placeLabels(const Camera &c, TileCache &cache, int lineH, int (*width)(const char *), ScreenLabel *out, int cap) {
  Placed vis[16];
  const int n = visibleTiles(c, vis, 16);
  Slot *s[16];
  int next[16] = {0}, got = 0;
  for (int i = 0; i < n; i++) s[i] = cache.find(vis[i].key);
  while (got < cap) {                        // merge the tiles' sorted lists
    int best = -1;
    for (int i = 0; i < n; i++)
      if (s[i] && next[i] < s[i]->labels->n &&
          (best < 0 || s[i]->labels->at[next[i]].rank < s[best]->labels->at[next[best]].rank)) best = i;
    if (best < 0) break;
    const Label &l = s[best]->labels->at[next[best]++];
    const int x = vis[best].sx + l.x, y = vis[best].sy + l.y;
    if (x < 0 || y < 0 || x >= c.w || y >= c.h) continue;            // before measuring, which is slow
    const int w = width(l.text), hw = w / 2 + 2, hh = lineH / 2 + 1;
    if (!roundHolds(x - hw, y - hh, x + hw, y + hh, c.w, c.h)) continue;
    bool hit = false;
    for (int k = 0; k < got && !hit; k++) {
      const int dx = out[k].x - x, dy = out[k].y - y;
      hit = (dx < 0 ? -dx : dx) < hw + out[k].w / 2 + 2 && (dy < 0 ? -dy : dy) < 2 * hh;
    }
    if (!hit) out[got++] = {l.text, x, y, w};
  }
  return got;
}
