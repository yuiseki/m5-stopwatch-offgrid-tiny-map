// The base link against a model of the PY32 firmware 0x01 (protocol.c), on a wire that echoes.
#include "../src/base_link.h"
#include "check.h"

#include <deque>
#include <string.h>
#include <vector>

struct Py32 : base::Port {
  std::deque<uint8_t> line;            // what the host will read
  uint8_t frame[4]; int n = 0;         // the chip's receive buffer: no timeout, as in the firmware
  uint8_t out = 0; bool card = true, present = true, stuck = false;
  int drop = 0;                        // lose this many of the next host bytes
  int corrupt = 0;                     // damage this many replies
  std::vector<uint8_t> cmds;           // commands carried out

  void reply(uint8_t c, uint8_t r) {
    uint8_t f[4] = {0x5A, c, r, (uint8_t)(c + r)};
    if (corrupt) { corrupt--; f[3] ^= 0x10; }
    for (uint8_t b : f) line.push_back(b);
  }
  void run() {
    const uint8_t c = frame[1], d = frame[2];
    n = 0;
    if ((uint8_t)(c + d) != frame[3]) return;
    cmds.push_back(c);
    switch (c) {
      case 0x01: case 0x02: case 0x03: case 0x04: {
        if (d > 1) return reply(c, 1);
        const uint8_t bit = (uint8_t)(1 << (c - 1));
        if (!stuck) out = (uint8_t)(d ? out | bit : out & ~bit);
        return reply(c, 0);
      }
      case 0x07: return reply(c, d ? 1 : card);
      case 0x08: return reply(c, d ? 1 : out);
      case 0xFF: return reply(c, d ? 1 : 0x01);
      default: return reply(c, 2);
    }
  }
  void write(const uint8_t *p, size_t len) override {
    for (size_t i = 0; i < len; i++) {
      line.push_back(p[i]);            // one wire: the host hears itself
      if (!present) continue;
      if (drop) { drop--; continue; }
      if (n == 0 && p[i] != 0xA5) continue;
      frame[n++] = p[i];
      if (n == 4) run();
    }
  }
  int read(uint32_t) override {
    if (line.empty()) return -1;
    const int b = line.front(); line.pop_front(); return b;
  }
  void discardInput() override { line.clear(); }
};

int main() {
  uint8_t f[4], r = 9;
  base::buildRequest(0xFF, 0, f);
  OK(!memcmp(f, "\xA5\xFF\x00\xFF", 4));           // the examples in the protocol document
  base::buildRequest(0x07, 0, f);
  OK(!memcmp(f, "\xA5\x07\x00\x07", 4));

  { Py32 p; OK(base::transact(p, base::CMD_VERSION, 0, &r) && r == 1); OK(p.cmds.size() == 1); }
  { Py32 p; uint8_t v = 0; p.out = base::OUT_CAMERA | base::OUT_RADIO;
    OK(base::bringUpCard(p, &v) == base::Card::Ready);
    OK(v == 1);
    OK(p.out == (base::OUT_CAMERA | base::OUT_RADIO | base::OUT_TF)); }   // the others are left alone
  { Py32 p; p.card = false; OK(base::bringUpCard(p) == base::Card::Empty); }
  { Py32 p; p.stuck = true; OK(base::bringUpCard(p) == base::Card::NoPower); }
  { Py32 p; p.present = false; OK(base::bringUpCard(p) == base::Card::NoBase); }   // only our echo comes back

  // Any part of a request lost, or left over from before a reset of the host: the next one gets through
  for (int k = 1; k <= 3; k++) {
    Py32 p; p.drop = k;
    OK(base::transact(p, base::CMD_TF_POWER, 1, &r) && r == 0 && p.out == base::OUT_TF);
  }
  for (int k = 1; k <= 3; k++) for (uint8_t cmd : {0x01, 0x04, 0x07, 0xFE, 0xFF}) {
    Py32 p; const uint8_t part[3] = {0xA5, cmd, 0}; memcpy(p.frame, part, 3); p.n = k;
    OK(base::transact(p, base::CMD_VERSION, 0, &r) && r == 1);
    OK(p.out == 0);
    for (uint8_t c : p.cmds) OK(c != 0xFE);          // never into the bootloader by accident
  }
  { Py32 p; p.corrupt = 1; OK(base::transact(p, base::CMD_OUTPUTS, 0, &r) && r == 0); }
  { Py32 p; p.corrupt = 9; r = 77; OK(!base::transact(p, base::CMD_OUTPUTS, 0, &r) && r == 77); }
  { struct Noise : base::Port { int reads = 0; void write(const uint8_t *, size_t) override {}
      int read(uint32_t t) override { return t == 5 ? -1 : (reads++, 0x5A); } void discardInput() override {} } p;
    OK(!base::transact(p, base::CMD_VERSION, 0, &r)); OK(p.reads < 300); }
  return DONE();
}
