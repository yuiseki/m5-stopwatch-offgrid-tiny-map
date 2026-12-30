#include "base_link.h"

namespace base {

static const uint32_t REPLY_MS = 20;       // the reply takes 1 to 2 ms to start, 0.35 ms to arrive
static const int MAX_NOISE = 64;           // bytes read before giving up on a chattering line

void buildRequest(uint8_t cmd, uint8_t data, uint8_t out[4]) {
  out[0] = 0xA5;
  out[1] = cmd;
  out[2] = data;
  out[3] = (uint8_t)(cmd + data);
}

static bool readReply(Port &port, uint8_t cmd, uint8_t *result) {
  uint8_t w[4] = {0, 0, 0, 0};             // the last four bytes seen
  for (int i = 0; i < MAX_NOISE; i++) {
    const int b = port.read(REPLY_MS);
    if (b < 0) return false;
    w[0] = w[1]; w[1] = w[2]; w[2] = w[3]; w[3] = (uint8_t)b;
    if (i >= 3 && w[0] == 0x5A && w[1] == cmd && w[3] == (uint8_t)(w[1] + w[2])) {
      *result = w[2];
      return true;
    }
  }
  return false;
}

bool transact(Port &port, uint8_t cmd, uint8_t data, uint8_t *result, int tries) {
  uint8_t req[4];
  buildRequest(cmd, data, req);
  for (int t = 0; t < tries; t++) {
    port.discardInput();
    if (t > 0) {
      // Fill up whatever half request the chip may hold. It ignores zeros outside a
      // frame, and a frame padded with them has a wrong checksum or an unknown command.
      const uint8_t zeros[3] = {0, 0, 0};
      port.write(zeros, sizeof(zeros));
      while (port.read(5) >= 0) {}
    }
    port.write(req, sizeof(req));
    if (readReply(port, cmd, result)) return true;
  }
  return false;
}

Card bringUpCard(Port &port, uint8_t *version) {
  uint8_t r = 0;
  if (!transact(port, CMD_VERSION, 0, &r)) return Card::NoBase;
  if (version) *version = r;
  if (!transact(port, CMD_TF_POWER, 1, &r) || r != 0) return Card::NoPower;
  if (!transact(port, CMD_OUTPUTS, 0, &r) || !(r & OUT_TF)) return Card::NoPower;
  if (!transact(port, CMD_CARD_DETECT, 0, &r) || r != 1) return Card::Empty;
  return Card::Ready;
}

}  // namespace base
