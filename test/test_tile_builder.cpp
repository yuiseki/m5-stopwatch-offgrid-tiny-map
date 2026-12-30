// Whole tiles from a small archive made here: which ancestor is used, where things land, and
// what a damaged card does.
#include "../src/tile_builder.h"
#include "../src/vtrender.h"
#include "check.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <map>
#include <string>
#include <vector>
#include <zlib.h>

typedef std::string B;
static void vi(B &b, uint64_t v) { while (v > 127) { b += (char)(v | 128); v >>= 7; } b += (char)v; }
static void field(B &b, int n, const B &v) { vi(b, n << 3 | 2); vi(b, v.size()); b += v; }
static void num(B &b, int n, uint64_t v) { vi(b, n << 3); vi(b, v); }
static uint32_t zz(int v) { return ((uint32_t)v << 1) ^ (uint32_t)(v >> 31); }

// Water over the square [x0,x1) x [y0,y1), and a town with a name
static B tile(int x0, int y0, int x1, int y1, int px, int py, const B &name) {
  B g; vi(g, 1 << 3 | 1); vi(g, zz(x0)); vi(g, zz(y0)); vi(g, 3 << 3 | 2);
  vi(g, zz(x1 - x0)); vi(g, 0); vi(g, 0); vi(g, zz(y1 - y0)); vi(g, zz(x0 - x1)); vi(g, 0); vi(g, 1 << 3 | 7);
  B f; num(f, 3, 3); field(f, 4, g); B w; field(w, 1, "water"); field(w, 2, f); num(w, 5, 4096); num(w, 15, 2);
  B pg; vi(pg, 1 << 3 | 1); vi(pg, zz(px)); vi(pg, zz(py)); B tg; for (int i : {0, 0, 1, 1}) vi(tg, i);
  B pf; field(pf, 2, tg); num(pf, 3, 1); field(pf, 4, pg); B p; field(p, 1, "place"); field(p, 2, pf);
  field(p, 3, "name:en"); field(p, 3, "rank"); B v1, v2; field(v1, 1, name); num(v2, 4, 3); field(p, 4, v1); field(p, 4, v2); num(p, 5, 4096); num(p, 15, 2);
  B t; field(t, 3, w); field(t, 3, p); return t;
}
static B gz(const B &in) {
  z_stream z; memset(&z, 0, sizeof z); deflateInit2(&z, 9, Z_DEFLATED, 31, 8, Z_DEFAULT_STRATEGY);
  B o(in.size() + 200, 0); z.next_in = (Bytef *)in.data(); z.avail_in = in.size(); z.next_out = (Bytef *)&o[0]; z.avail_out = o.size();
  deflate(&z, Z_FINISH); o.resize(z.total_out); deflateEnd(&z); return o;
}
static B archive(const std::map<uint64_t, B> &tiles, int maxZ, bool zip) {
  B dir, data; vi(dir, tiles.size()); uint64_t last = 0;
  for (auto &t : tiles) { vi(dir, t.first - last); last = t.first; }
  for (size_t i = 0; i < tiles.size(); i++) vi(dir, 1);
  std::vector<uint64_t> off; for (auto &t : tiles) { const B b = zip ? gz(t.second) : t.second; off.push_back(data.size()); vi(dir, b.size()); data += b; }
  for (uint64_t o : off) vi(dir, o + 1);
  if (zip) dir = gz(dir);
  B h = "PMTiles"; h += (char)3; auto u = [&](uint64_t v) { for (int i = 0; i < 8; i++) h += (char)(v >> (8 * i)); };
  u(127); u(dir.size()); u(127 + dir.size()); u(0); u(127 + dir.size()); u(0); u(127 + dir.size()); u(data.size()); u(tiles.size()); u(tiles.size()); u(tiles.size());
  h += (char)1; h += (char)(zip ? 2 : 1); h += (char)(zip ? 2 : 1); h += (char)1; h += (char)0; h += (char)maxZ; h.resize(127, 0);
  return h + dir + data;
}

static std::vector<uint16_t> px(65536);
static TileLabels lb;
static bool water(int x, int y) { const uint16_t c = px[y * 256 + x], w = vtRgb(0x9C, 0xC2, 0xE5); return c == (uint16_t)(w << 8 | w >> 8); }

int main() {
  for (bool zip : {false, true}) {
    std::map<uint64_t, B> m;
    m[pmt::zxyToTileId(0, 0, 0)] = tile(0, 0, 2048, 4096, 1024, 1024, "West");          // the west half is water
    m[pmt::zxyToTileId(3, 5, 2)] = tile(2048, 2048, 4096, 4096, 3000, 3000, "Town");    // the south-east quarter
    const B a = archive(m, 3, zip); MemSource s((const uint8_t *)a.data(), a.size());
    TileBuilder b(s, malloc); OK(b.open()); OK(b.header().max_zoom == 3);

    OK(b.build({3, 5, 2}, "en", px.data(), &lb) == TileBuilder::Drawn);
    OK(water(200, 200) && water(130, 130) && !water(120, 200) && !water(200, 120) && !water(5, 5));
    OK(lb.n == 1 && !strcmp(lb.at[0].text, "Town") && lb.at[0].x == 3000 / 16 && lb.at[0].rank == 3);

    // Past the last zoom: the quarter of the same tile, drawn anew
    OK(b.build({4, 11, 5}, "en", px.data(), &lb) == TileBuilder::Drawn);
    OK(water(5, 5) && water(250, 250)); OK(lb.n == 1 && lb.at[0].x == (3000 >> 3) - 256);
    OK(b.build({4, 10, 4}, "en", px.data(), &lb) == TileBuilder::Drawn); OK(!water(128, 128)); OK(lb.n == 0);
    OK(b.build({8, 5 * 32 + 16, 2 * 32 + 16}, "en", px.data(), &lb) == TileBuilder::Drawn); OK(water(9, 9));
    OK(b.build({9, 5 * 64, 2 * 64}, "en", px.data(), &lb) == TileBuilder::Absent);      // six zooms past it

    // Outside the detailed area of a regional archive: from the world tile
    OK(b.build({3, 1, 6}, "en", px.data(), &lb) == TileBuilder::Drawn); OK(water(128, 128));
    OK(b.build({3, 6, 6}, "en", px.data(), &lb) == TileBuilder::Drawn); OK(!water(128, 128));

    // Cut short or damaged anywhere: an answer, never a crash
    for (size_t cut = 0; cut < a.size(); cut += 7) { MemSource t((const uint8_t *)a.data(), cut); TileBuilder d(t, malloc); if (d.open()) d.build({3, 5, 2}, "en", px.data(), &lb); }
    for (size_t i = 0; i < a.size(); i++) { B x = a; x[i] ^= (char)(1 << (i % 8)); MemSource t((const uint8_t *)x.data(), x.size()); TileBuilder d(t, malloc); if (d.open()) { d.build({3, 5, 2}, "en", px.data(), &lb); d.build({0, 0, 0}, "en", px.data(), &lb); } }
  }
  { std::map<uint64_t, B> m; m[0] = tile(0, 0, 9, 9, 1, 1, "x"); B a = archive(m, 0, true); const B good = a;
    a[a.size() - 1] = (char)0x7F; MemSource s((const uint8_t *)a.data(), a.size()); TileBuilder b(s, malloc); OK(b.open());
    OK(b.build({0, 0, 0}, "en", px.data(), &lb) == TileBuilder::Failed); }              // claims to unpack to 2 GB
  return DONE();
}
