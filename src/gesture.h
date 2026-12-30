// Turns the touch panel's samples into map gestures. **No Arduino dependency.**
//
// The panel reports one finger, so there is no pinch: a double tap zooms in, and the two
// buttons zoom both ways.
#pragma once

#include <stdint.h>

struct GestureOut {
  int dx = 0, dy = 0;          // the map follows the finger by this much [px]
  bool tap = false;            // one tap, known only once no second one followed
  bool doubleTap = false;
  bool longPress = false;
  int x = 0, y = 0;            // where, for the three above
};

class Gesture {
 public:
  // Call once per frame, touched or not. Between touches it carries on a fling
  GestureOut update(uint32_t nowMs, bool touched, int x, int y);
  void stop() { vx_ = vy_ = 0; }                       // end a fling
  bool moving() const { return drag_ || vx_ != 0 || vy_ != 0; }

 private:
  static const int SLOP = 12;                          // px before a touch becomes a drag
  static const uint32_t TAP_MS = 300, DOUBLE_MS = 300, LONG_MS = 600;
  bool down_ = false, drag_ = false, long_ = false, second_ = false, pending_ = false;
  uint32_t t0_ = 0, tapT_ = 0, last_ = 0;
  int x0_ = 0, y0_ = 0, lx_ = 0, ly_ = 0, tapX_ = 0, tapY_ = 0;
  struct S { uint32_t t; int x, y; } hist_[8];         // recent samples, for the fling
  int nh_ = 0;
  float vx_ = 0, vy_ = 0, rx_ = 0, ry_ = 0;            // px/ms, and the part of a px left over
};
