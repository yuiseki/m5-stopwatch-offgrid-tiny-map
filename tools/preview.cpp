// Draws the round screen on a computer, from a real archive. tools/preview.sh builds and runs it.
//   preview MAP.pmtiles LAT LON ZOOM OUT.ppm [LANG]      labels are listed, not drawn
#include "../src/round_map.h"
#include "../src/tile_builder.h"
#include "../src/vtrender.h"

#include <chrono>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

struct FileSource : ByteSource {
  FILE *f; uint64_t n;
  explicit FileSource(const char *p) : f(fopen(p, "rb")), n(0) { if (f) { fseeko(f, 0, SEEK_END); n = (uint64_t)ftello(f); } }
  uint64_t size() const override { return n; }
  size_t read(uint64_t off, uint8_t *d, size_t k) override { fseeko(f, (off_t)off, SEEK_SET); return fread(d, 1, k, f); }
};
static int width(const char *s) { int w = 0; for (; *s; s++) if ((*s & 0xC0) != 0x80) w += (*s & 0x80) ? 20 : 10; return w; }

int main(int c, char **v) {
  if (c < 6) { fprintf(stderr, "preview MAP LAT LON ZOOM OUT.ppm [LANG]\n"); return 2; }
  FileSource src(v[1]); if (!src.f) { perror(v[1]); return 1; }
  TileBuilder b(src, malloc); if (!b.open()) { fprintf(stderr, "not a vector PMTiles archive\n"); return 1; }
  static Slot slots[16]; for (Slot &s : slots) { s.px = new uint16_t[65536]; s.labels = new TileLabels; }
  TileCache cache(slots, 16);
  Camera cam; cam.z = atoi(v[4]); cam.center(atof(v[2]), atof(v[3]));
  Placed want[16]; const int n = visibleTiles(cam, want, 16);
  while (Slot *s = cache.claim(want, n)) {
    const auto t = std::chrono::steady_clock::now();
    const int r = b.build(s->key, c > 6 ? v[6] : "en", s->px, s->labels);
    printf("tile %d/%d/%d %s %d labels %.1f ms\n", s->key.z, s->key.x, s->key.y, r == 0 ? "drawn" : r == 1 ? "absent" : "FAILED", s->labels->n,
           std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count());
    if (r) memset(s->px, 0x88, 131072);
    cache.done(s, true);
  }
  std::vector<uint16_t> fb((size_t)cam.w * cam.h);
  compose(fb.data(), cam, cache, 0);
  ScreenLabel l[24]; const int m = placeLabels(cam, cache, 20, width, l, 24);
  for (int i = 0; i < m; i++) printf("label %d %d %s\n", l[i].x, l[i].y, l[i].text);
  FILE *o = fopen(v[5], "wb"); if (!o) { perror(v[5]); return 1; }
  fprintf(o, "P6 %d %d 255\n", cam.w, cam.h);
  for (uint16_t p : fb) { p = (uint16_t)(p << 8 | p >> 8); const uint8_t q[3] = {(uint8_t)((p >> 11) * 255 / 31), (uint8_t)((p >> 5 & 63) * 255 / 63), (uint8_t)((p & 31) * 255 / 31)}; fwrite(q, 1, 3, o); }
  fclose(o);
}
