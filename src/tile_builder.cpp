#include "tile_builder.h"

#include <stdlib.h>
#include <string.h>

#include "inflate.h"
#include "place_lang.h"
#include "utf8.h"
#include "vtile.h"
#include "vtrender.h"

static const char *const kOrder[] = {"landcover", "landuse", "park", "water",
                                     "waterway", "building", "transportation", "boundary"};
static const size_t RAW_MAX = 3u << 20;        // the largest tile accepted, unpacked

namespace {

struct RangeIn : inf::Input {
  ByteSource &s; uint64_t pos, end;
  uint8_t buf[1024]; size_t n = 0, i = 0;
  RangeIn(ByteSource &src, uint64_t off, uint32_t len) : s(src), pos(off), end(off + len) {}
  int get() override {
    if (i >= n) {
      if (pos >= end) return -1;
      n = s.read(pos, buf, end - pos < sizeof(buf) ? (size_t)(end - pos) : sizeof(buf));
      i = 0; pos += n;
      if (!n) return -1;
    }
    return buf[i++];
  }
};

struct PlaceSink : vtile::Sink {
  const char *lang; TileLabels *out; int over, ox, oy;                // the sub-square drawn
  Label cur; bool has = false;
  bool wantLayer(const char *name) override { return !strcmp(name, "place"); }
  bool wantTags() override { return true; }
  void feature(vtile::GeomType, const vtile::Tags &tags) override {
    has = placeName(tags, lang, cur.text, sizeof(cur.text));
    if (!has) return;
    utf8TrimTail(cur.text);
    const long r = tags.num("rank", 100);
    cur.rank = (int16_t)(r < 0 ? 0 : r > 999 ? 999 : r);
  }
  void part(const vtile::Pt *p, int n, vtile::GeomType t, bool) override {
    if (!has || t != vtile::GeomType::Point || n < 1) return;
    has = false;
    // A label in the margin belongs to the neighbour, which draws it
    if (p[0].x < 0 || p[0].x > 4095 || p[0].y < 0 || p[0].y > 4095) return;
    const int x = (int)((((long)p[0].x << over) >> 4)) - ox, y = (int)((((long)p[0].y << over) >> 4)) - oy;
    if (x < 0 || x > 255 || y < 0 || y > 255) return;
    cur.x = (int16_t)x; cur.y = (int16_t)y;
    out->add(cur);
  }
};

}  // namespace

TileBuilder::~TileBuilder() { free(raw_); free(plane_); }

bool TileBuilder::open() {
  if (!arc_.open()) return false;
  if (header().tile_type != 1) return false;   // 1: vector tiles
  if (!plane_) plane_ = (uint8_t *)big_(256 * 256);
  return plane_ != nullptr;
}

bool TileBuilder::room(uint8_t **buf, size_t *cap, size_t need) {
  if (need <= *cap) return true;
  free(*buf);
  *cap = 0;
  need = (need + 0xFFFF) & ~(size_t)0xFFFF;    // in steps, so that it soon stops growing
  *buf = (uint8_t *)big_(need);
  if (*buf) *cap = need;
  return *buf != nullptr;
}

bool TileBuilder::load(uint64_t off, uint32_t len) {
  if (off == rawOff_) return true;             // the tiles drawn from one ancestor come in a row
  rawOff_ = ~uint64_t{0};
  if (header().tile_comp == pmt::Comp::None) {
    if (len > RAW_MAX || !room(&raw_, &rawCap_, len) || src_.read(off, raw_, len) != len) return false;
    rawLen_ = len;
  } else {
    uint8_t t[4];                              // gzip ends with the size of what it holds
    if (len < 18 || src_.read(off + len - 4, t, 4) != 4) return false;
    const uint32_t size = t[0] | (uint32_t)t[1] << 8 | (uint32_t)t[2] << 16 | (uint32_t)t[3] << 24;
    if (size > RAW_MAX || !room(&raw_, &rawCap_, size)) return false;
    RangeIn in(src_, off, len);
    inf::MemOutput out(raw_, size);
    if (inf::gunzip(in, out) != (long)size) return false;
    rawLen_ = size;
  }
  rawOff_ = off;
  return true;
}

TileBuilder::Result TileBuilder::build(const TileKey &k, const char *lang, uint16_t *px, TileLabels *labels) {
  labels->n = 0;
  int over = k.z > header().max_zoom ? k.z - header().max_zoom : 0;
  uint64_t off = 0; uint32_t len = 0;
  for (;; over++) {
    if (over > MAX_OVER || over > k.z) return Absent;
    if (arc_.locate((uint8_t)(k.z - over), (uint32_t)(k.x >> over), (uint32_t)(k.y >> over), off, len)) break;
    if (pmt::lastWasLowMemory()) return Failed;
  }
  if (!load(off, len)) return Failed;
  MemSource mem(raw_, rawLen_);
  const int m = (1 << over) - 1, ox = (k.x & m) * 256, oy = (k.y & m) * 256;
  VtRender r(px, 256, 256);
  r.setSwap(true);
  r.setZoom(k.z - over);
  r.setOverzoom(over);
  r.setView(-ox, -oy, 256 << over);
  const uint16_t bg = VtRender::background();
  r.clear((uint16_t)(bg << 8 | bg >> 8));
  memset(plane_, 0, 256 * 256);
  r.setPriorityPlane(plane_);
  r.renderLayers(mem, kOrder, sizeof(kOrder) / sizeof(kOrder[0]));
  PlaceSink ps;
  ps.lang = lang; ps.out = labels; ps.over = over; ps.ox = ox; ps.oy = oy;
  vtile::walk(mem, ps);
  return Drawn;
}
