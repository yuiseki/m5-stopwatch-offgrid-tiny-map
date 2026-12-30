#include "../src/gesture.h"
#include "check.h"

struct Run {
  Gesture g; uint32_t t = 1000; int dx = 0, dy = 0, taps = 0, dbl = 0, lng = 0, x = 0, y = 0;
  void step(bool down, int px, int py, int ms = 20) {
    t += ms; GestureOut o = g.update(t, down, px, py);
    dx += o.dx; dy += o.dy; taps += o.tap; dbl += o.doubleTap; lng += o.longPress;
    if (o.tap || o.doubleTap || o.longPress) { x = o.x; y = o.y; }
  }
  void idle(int ms) { for (int i = 0; i < ms; i += 20) step(false, 0, 0); }
  void tap(int px, int py) { step(true, px, py); step(true, px + 2, py - 1); step(false, 0, 0); }
};

int main() {
  { Run r; r.tap(100, 120); OK(r.taps == 0); r.idle(400); OK(r.taps == 1 && r.dbl == 0 && r.x == 100 && r.y == 120); OK(r.dx == 0 && r.dy == 0); }
  { Run r; r.tap(100, 120); r.idle(100); r.tap(110, 115); r.idle(500); OK(r.dbl == 1 && r.taps == 0 && r.x == 110); }
  { Run r; r.tap(100, 120); r.idle(100); r.tap(300, 300); r.idle(500); OK(r.dbl == 0 && r.taps == 2); }   // two places
  { Run r; for (int i = 0; i < 60; i++) r.step(true, 200, 200); r.step(false, 0, 0); r.idle(500); OK(r.lng == 1 && r.taps == 0); }
  { // a drag that rests before lifting: exactly the finger's way, less the first slop, and no fling
    Run r; for (int i = 0; i <= 10; i++) r.step(true, 200 + i * 10, 200 - i * 5);
    for (int i = 0; i < 10; i++) r.step(true, 300, 150);
    const int dx = r.dx, dy = r.dy; OK(dx == 80 && dy == -40);
    r.step(false, 0, 0); r.idle(1000); OK(r.dx == dx && r.dy == dy && !r.g.moving() && r.taps == 0); }
  { // a flick goes on in its own direction, and ends
    Run r; for (int i = 0; i <= 6; i++) r.step(true, 200 + i * 20, 200);
    const int at = r.dx; r.step(false, 0, 0); OK(r.g.moving()); r.idle(3000);
    OK(r.dx > at + 150 && r.dx < at + 600 && r.dy == 0 && !r.g.moving()); }
  { // the same flick covers the same way at any frame rate
    int way[2];
    for (int k = 0; k < 2; k++) { Run r; for (int i = 0; i <= 6; i++) r.step(true, 200 + i * 20, 200);
      r.step(false, 0, 0); const int at = r.dx; for (int i = 0; i < 3000; i += k ? 60 : 10) r.step(false, 0, 0, k ? 60 : 10); way[k] = r.dx - at; }
    OK(way[0] - way[1] < 15 && way[1] - way[0] < 15); }
  { // touching stops a fling, and that touch is not a tap
    Run r; for (int i = 0; i <= 6; i++) r.step(true, 200 + i * 20, 200);
    r.step(false, 0, 0); r.idle(60); r.tap(200, 200); const int at = r.dx; r.idle(800); OK(r.dx == at && r.taps == 0); }
  { Run r; r.t = 0xFFFFFF00u; r.tap(9, 9); r.idle(600); OK(r.taps == 1); }              // millis() wraps
  return DONE();
}
