#include "gesture.h"

#include <math.h>
#include <stdlib.h>

GestureOut Gesture::update(uint32_t now, bool touched, int x, int y) {
  GestureOut o;
  const uint32_t dt = now - last_;
  last_ = now;

  if (touched && !down_) {                             // finger down
    down_ = true; drag_ = long_ = false;
    const bool wasFling = vx_ != 0 || vy_ != 0;
    stop(); rx_ = ry_ = 0;
    second_ = pending_ && now - tapT_ <= DOUBLE_MS && abs(x - tapX_) < 48 && abs(y - tapY_) < 48;
    if (pending_ && !second_) { o.tap = true; o.x = tapX_; o.y = tapY_; }
    pending_ = false;
    long_ = wasFling;                                  // a touch that stops a fling does nothing else
    t0_ = now; x0_ = lx_ = x; y0_ = ly_ = y;
    nh_ = 0;
  }
  if (touched) {
    if (!drag_ && (abs(x - x0_) > SLOP || abs(y - y0_) > SLOP)) { drag_ = true; lx_ = x; ly_ = y; }
    if (drag_) { o.dx = x - lx_; o.dy = y - ly_; lx_ = x; ly_ = y; }
    else if (!long_ && now - t0_ >= LONG_MS) { long_ = true; o.longPress = true; o.x = x0_; o.y = y0_; }
    if (nh_ == 8) { for (int i = 1; i < 8; i++) hist_[i - 1] = hist_[i]; nh_--; }
    hist_[nh_++] = {now, x, y};
    return o;
  }
  if (down_) {                                         // finger up
    down_ = false;
    if (drag_) {
      drag_ = false;
      // The speed over the last 100 ms. A finger that rested before lifting has none
      int k = nh_ - 1;
      while (k > 0 && now - hist_[k - 1].t <= 100) k--;
      const uint32_t span = nh_ ? hist_[nh_ - 1].t - hist_[k].t : 0;
      if (nh_ && now - hist_[nh_ - 1].t <= 60 && span >= 15) {
        vx_ = (float)(hist_[nh_ - 1].x - hist_[k].x) / span;
        vy_ = (float)(hist_[nh_ - 1].y - hist_[k].y) / span;
        const float v = sqrtf(vx_ * vx_ + vy_ * vy_);
        if (v < 0.15f) stop();
        else if (v > 3.0f) { vx_ *= 3.0f / v; vy_ *= 3.0f / v; }
      }
    } else if (!long_ && now - t0_ < TAP_MS) {
      if (second_) { o.doubleTap = true; o.x = x0_; o.y = y0_; }
      else { pending_ = true; tapT_ = now; tapX_ = x0_; tapY_ = y0_; }
    }
    return o;
  }
  if (pending_ && now - tapT_ > DOUBLE_MS) { pending_ = false; o.tap = true; o.x = tapX_; o.y = tapY_; }
  if (vx_ != 0 || vy_ != 0) {                          // fling: slows down by e every 325 ms
    const float T = 325.0f, k = expf(-(float)dt / T);
    rx_ += vx_ * T * (1 - k); ry_ += vy_ * T * (1 - k);
    vx_ *= k; vy_ *= k;
    o.dx = (int)rx_; o.dy = (int)ry_;
    rx_ -= o.dx; ry_ -= o.dy;
    if (vx_ * vx_ + vy_ * vy_ < 0.02f * 0.02f) stop();
  }
  return o;
}
