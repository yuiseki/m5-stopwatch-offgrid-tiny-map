// The map on a round screen: where it looks, which tiles that takes, and how they become a
// picture. **No Arduino dependency.**
//
// Tiles are 256 px squares of RGB565 kept in PSRAM. A frame is put together from the ones
// that are ready, so the map follows the finger while the missing ones are still being drawn:
// their place is taken by an enlarged ancestor, or by the four tiles below.
#pragma once

#include <stdint.h>

#include "geo.h"

struct TileKey {
  int z = -1, x = 0, y = 0;
  bool operator==(const TileKey &o) const { return z == o.z && x == o.x && y == o.y; }
};

// The part of row `y` inside the circle that fills a w x h screen: [x0, x1). Empty: x0 == x1
void roundSpan(int y, int w, int h, int *x0, int *x1);
bool roundHolds(int x0, int y0, int x1, int y1, int w, int h);     // the whole box [x0,x1) x [y0,y1)

struct Camera {
  static const int ZMIN = 1, ZMAX = 18;      // at zoom 1 the world is 512 px and still fills the screen
  int32_t wx = 0, wy = 0;                    // the centre, in zoom 18 world pixels
  int z = 1, w = 466, h = 466;

  void center(double lat, double lon);
  void latLon(double *lat, double *lon) const;
  void pan(int dx, int dy);                  // the map moves by this much, as under a finger
  bool zoomAt(int sx, int sy, int newZ);     // keeps what is at (sx, sy) in place. false: at the limit
  int32_t left() const { return geoToZoom(wx, z) - w / 2; }
  int32_t top() const { return geoToZoom(wy, z) - h / 2; }
};

// A tile on the screen. The same key can appear twice, side by side, at zoom 1
struct Placed { TileKey key; int sx, sy; };
// The tiles that touch the circle, nearest to the centre first
int visibleTiles(const Camera &c, Placed *out, int cap);

struct Label { char text[48]; int16_t rank, x, y; };                // x, y: px in the tile
struct TileLabels { static const int MAX = 24; int n = 0; Label at[MAX]; void add(const Label &l); };

struct Slot { TileKey key; bool ready = false; uint32_t used = 0; uint16_t *px = nullptr; TileLabels *labels = nullptr; };

// The tiles in memory, the least recently used one replaced first
class TileCache {
 public:
  TileCache(Slot *slots, int n) : s_(slots), n_(n) {}
  Slot *find(const TileKey &k);              // ready ones only; counts as a use
  // The first tile of `want` that is not here, and an old slot to draw it into. The slot
  // stops being ready at once. nullptr: nothing to do, or everything here is wanted
  Slot *claim(const Placed *want, int nWant);
  void done(Slot *s, bool ok);
  void clear();
  int ready() const;

 private:
  Slot *s_; int n_; uint32_t clock_ = 0;
};

// Draws the frame. Pixels outside the circle are not written. Returns how many tiles are not
// there in their own resolution yet
int compose(uint16_t *fb, const Camera &c, TileCache &cache, uint16_t background);

struct ScreenLabel { const char *text; int x, y, w; };              // centre, and width
// Picks labels by rank so that none overlap or leave the circle
int placeLabels(const Camera &c, TileCache &cache, int lineH, int (*width)(const char *),
                ScreenLabel *out, int cap);
