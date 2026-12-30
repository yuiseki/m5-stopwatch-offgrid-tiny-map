// Where the map comes from on the device: the microSD card of a Base, or the flash.
#pragma once

#include <SD.h>
#include <esp_partition.h>
#include <stdio.h>
#include <string.h>

#include "byte_source.h"
#include "chunk_map.h"

// **A reader that presents one or more chunk files as a single contiguous byte stream.**
// A single file (the Taito ward extract, or vtcache's pbf) is used as-is; a split planet
// is treated as the sum of `<path>.000`, `.001`, ... The mapping is chunk_map.planRead (tested).
// Global offsets are 64-bit; each chunk is under 2GiB, so a 32-bit seek within a chunk is enough.
struct ChunkedReader {
  char base[64] = {0};
  bool single = false;
  uint64_t total = 0;
  int nChunks = 0;
  File cur; int curIdx = -1; size_t curPos = 0;   // current file position within the chunk

  bool open(const char *path) {
    close();
    snprintf(base, sizeof(base), "%s", path);
    total = 0; nChunks = 0;
    if (SD.exists(path)) {                       // single file
      File f = SD.open(path, FILE_READ);
      if (!f) return false;
      total = (uint64_t)f.size(); f.close();
      single = true; nChunks = 1;
      return true;
    }
    single = false;                              // split: .000 .001 ...
    for (int i = 0;; i++) {
      char p[80]; snprintf(p, sizeof(p), "%s.%03d", base, i);
      if (!SD.exists(p)) break;
      File f = SD.open(p, FILE_READ);
      if (!f) break;
      total += (uint64_t)f.size(); f.close();
      nChunks = i + 1;
    }
    return nChunks > 0;
  }
  void close() { if (cur) cur.close(); curIdx = -1; }

  bool ensureChunk(int idx) {
    if (curIdx == idx && cur) return true;
    if (cur) cur.close();
    char p[80];
    if (single) snprintf(p, sizeof(p), "%s", base);
    else        snprintf(p, sizeof(p), "%s.%03d", base, idx);
    cur = SD.open(p, FILE_READ);
    curIdx = cur ? idx : -1;
    curPos = 0;                                  // right after opening, we're at the start
    return (bool)cur;
  }

  uint64_t size() const { return total; }

  // Reads n bytes starting at global off. Reads one segment per boundary (planRead maxOut=1).
  // **Sequential reads never issue a seek** (FAT walks the cluster chain every time you seek
  // a 2GiB file, which becomes fatally slow at deep offsets). We only seek when the position has drifted.
  size_t read64(uint64_t off, uint8_t *dst, uint32_t n) {
    size_t done = 0;
    while (n > 0 && off < total) {
      chunkmap::Seg s;
      if (chunkmap::planRead(off, n, total, &s, 1) != 1) break;
      if (!ensureChunk(single ? 0 : s.idx)) break;
      if ((size_t)s.local != curPos) {           // only seek when the position has drifted
        if (!cur.seek(s.local)) break;
        curPos = s.local;
      }
      const int got = cur.read(dst + done, s.len);
      if (got <= 0) break;
      done += (size_t)got; off += (uint64_t)got; n -= (uint32_t)got;
      curPos += (size_t)got;                      // position advances by what we read
      if ((uint32_t)got < s.len) break;          // short read -> abort
    }
    return done;
  }
};

struct SdSource : ByteSource {
  ChunkedReader ch;
  bool open(const char *path) { return ch.open(path); }
  void close() { ch.close(); }
  uint64_t size() const override { return ch.size(); }
  size_t read(uint64_t off, uint8_t *dst, size_t n) override { return ch.read64(off, dst, (uint32_t)n); }
};

// The `map` partition, seen through the cache as plain memory
struct FlashSource : ByteSource {
  const uint8_t *p = nullptr; size_t n = 0;
  bool open() {
    if (p) return true;
    const esp_partition_t *part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x40, "map");
    if (!part) return false;
    char magic[7];
    if (esp_partition_read(part, 0, magic, 7) != ESP_OK || memcmp(magic, "PMTiles", 7)) return false;   // empty
    esp_partition_mmap_handle_t h; const void *v = nullptr;
    if (esp_partition_mmap(part, 0, part->size, ESP_PARTITION_MMAP_DATA, &v, &h) != ESP_OK) return false;
    p = (const uint8_t *)v; n = part->size;
    return true;
  }
  uint64_t size() const override { return n; }
  size_t read(uint64_t off, uint8_t *dst, size_t len) override {
    if (off >= n) return 0;
    if (len > n - off) len = n - (size_t)off;
    memcpy(dst, p + off, len);
    return len;
  }
};
