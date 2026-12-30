// From a PMTiles archive to a drawn tile. **No Arduino dependency.**
//
// Past the archive's last zoom, and outside the area a regional archive covers in detail, the
// tile is drawn from its nearest ancestor. That is drawn anew from the vectors, not enlarged,
// so the lines stay sharp.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "pmtiles.h"
#include "round_map.h"

class TileBuilder {
 public:
  // `big` gets the buffers (PSRAM on the device), which free() must accept. They stay until the builder goes
  TileBuilder(ByteSource &src, void *(*big)(size_t)) : src_(src), arc_(src), big_(big) {}
  ~TileBuilder();
  TileBuilder(const TileBuilder &) = delete;
  bool open();
  const pmt::Header &header() const { return arc_.header(); }
  enum Result { Drawn, Absent, Failed };       // Absent: neither the tile nor an ancestor is there
  // px: 256 x 256, byte-swapped RGB565 as M5GFX keeps it
  Result build(const TileKey &k, const char *lang, uint16_t *px, TileLabels *labels);

 private:
  static const int MAX_OVER = 5;               // toPx() in vtrender.cpp holds 16383 px
  bool load(uint64_t off, uint32_t len);       // unpacks into raw_
  bool room(uint8_t **buf, size_t *cap, size_t need);
  ByteSource &src_;
  pmt::Archive arc_;
  void *(*big_)(size_t);
  uint8_t *raw_ = nullptr, *plane_ = nullptr;
  size_t rawCap_ = 0, rawLen_ = 0;
  uint64_t rawOff_ = ~uint64_t{0};             // which tile raw_ holds
};
