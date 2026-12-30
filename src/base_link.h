// The one-wire UART link to the PY32L020 on a StopWatch Base. **No Arduino dependency.**
//
// The BS and BSCN Bases switch the power of their microSD slot through this chip, and it
// is off at power-up, so a card cannot be read before this link has said so.
//
// Protocol, from M5StopWatch-BSCN-Base-Internal-FW (firmware 0x01):
//   115200 8N1, half duplex on one open-drain wire
//   request  A5 CMD DATA (CMD+DATA)&FF
//   reply    5A CMD RESULT (CMD+RESULT)&FF, 1 to 2 ms after the request
// The chip does not answer a request whose checksum is wrong, and it has no timeout between
// bytes: half a request stays in its buffer and swallows the start of the next one.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace base {

enum Cmd : uint8_t {
  CMD_CAMERA_POWER = 0x01,
  CMD_TF_POWER = 0x04,
  CMD_CARD_DETECT = 0x07,    // result: 0 absent, 1 inserted
  CMD_OUTPUTS = 0x08,        // result: the output mask below
  CMD_VERSION = 0xFF,        // result: the firmware version
};
// Bits of CMD_OUTPUTS. Never use command 05 (set all four) here: it would also change the
// supplies that belong to somebody else.
enum Out : uint8_t { OUT_CAMERA = 1, OUT_RF_SWITCH = 2, OUT_RADIO = 4, OUT_TF = 8 };

// The wire. The device's UART and the tests implement it.
struct Port {
  virtual ~Port() {}
  virtual void write(const uint8_t *p, size_t n) = 0;    // returns once the line is released
  virtual int read(uint32_t timeoutMs) = 0;              // one byte, or -1
  virtual void discardInput() = 0;
};

void buildRequest(uint8_t cmd, uint8_t data, uint8_t out[4]);

// Sends one request and waits for its reply. The echo of our own bytes, which arrive on the
// same wire, and noise are skipped. Tries again after clearing a half-received request.
// **Only for commands that may safely run twice**, as all of the above do.
bool transact(Port &port, uint8_t cmd, uint8_t data, uint8_t *result, int tries = 3);

enum class Card : uint8_t { NoBase, NoPower, Empty, Ready };
// Finds the base, switches the slot on and looks for a card
Card bringUpCard(Port &port, uint8_t *version = nullptr);

}  // namespace base
