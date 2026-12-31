// An offline map of the world on the M5Stack StopWatch: round screen, touch, no network.
//
// Core 1 (loop) reads the finger and draws frames. Core 0 (loaderTask) finds the map, on the
// microSD card of a Base or in the flash, and draws tiles. They share the camera and the tile
// cache under one lock. The loader holds it only to pick a tile and to hand it over.
#include <M5Unified.h>
#include <Preferences.h>
#include <SPI.h>
#include <Wire.h>
#include <esp_rom_crc.h>

#include "b64.h"
#include "base_link.h"
#include "base_uart.h"
#include "gesture.h"
#include "inflate.h"
#include "map_source.h"
#include "place_lang.h"
#include "round_map.h"
#include "tile_builder.h"
#include "vtrender.h"

#define APP_VER_STR "0.1.0"

// The slot of the BS and BSCN Bases. On the BSCN, the NFC chip shares these wires
static const int TF_SCK = 3, TF_MOSI = 4, TF_MISO = 5, TF_CS = 6, NFC_CS = 9;
static const uint8_t PM1_ADDR = 0x6E, PM1_PWR_CFG = 0x06, PM1_DCDC_EN = 0x02, PM1_SYS_CMD = 0x0C;    // 3V3_L2, which feeds the Base

static const int SLOTS = 32;                     // 4 MB of tiles
static Slot gSlots[SLOTS];
static TileCache gCache(gSlots, SLOTS);
static Camera gCam;
static char gLang[4] = "en";
static SemaphoreHandle_t gLock;
static volatile bool gDirty = true;
static volatile uint32_t gProbeMs = 0, gFirstMs = 0, gFullMs = 0;   // for `panel`: the start, step by step
static volatile uint32_t gTiles = 0, gTileMs = 0, gFailed = 0, gLoaderStack = 0;
static const char *volatile gSource = "none";    // "card", "flash" or "none"
static const char *volatile gBase = "?";

static M5Canvas gFrame(&M5.Display);
static bool gCanvas = false;

struct Lock { Lock() { xSemaphoreTake(gLock, portMAX_DELAY); } ~Lock() { xSemaphoreGive(gLock); } };
static void *big(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM); }

// ---- the panel's supply -----------------------------------------------------
// A reset of the ESP32 leaves the panel powered, in whatever state it was, and the short reset
// pulse of M5GFX does not always bring it back: the screen stays black while the map runs. So
// the panel is switched off for a moment before M5.begin() switches it on. M5IOE1 (0x4F)
// register 0x05 holds the output levels: bit 7 is the supply, bit 4 the panel's reset.
static int gPanelWas = -1;                       // the register as found. -1: no answer
static void panelOff() {
  Wire.begin(47, 48, 100000);
  for (int i = 0; i < 3 && gPanelWas < 0; i++) {
    if (i) delay(5);
    Wire.beginTransmission(0x4F); Wire.write(0x05);
    if (Wire.endTransmission(true) == 0 && Wire.requestFrom(0x4F, 1) == 1) gPanelWas = Wire.read();
  }
  if (gPanelWas > 0 && gPanelWas != 0xFF && (gPanelWas & 0x80)) {   // 0xFF: only just powered
    Wire.beginTransmission(0x4F); Wire.write(0x05); Wire.write((uint8_t)(gPanelWas & ~0x90)); Wire.endTransmission();
    delay(200);
  }
  Wire.end();
}

// The panel raises TE (G38) once per refresh. No pulses: it is not showing anything
static int panelRefreshes(uint32_t ms) {
  int n = 0; bool was = digitalRead(38);
  for (const uint32_t t0 = millis(); millis() - t0 < ms;) { const bool v = digitalRead(38); n += v && !was; was = v; }
  return n;
}

#ifdef BOOT_LOG
// Opening the USB port of a board that has just been plugged in or switched on resets it, so a
// start cannot be watched from outside. It is written down instead; `bootlog` reads it back.
static uint32_t gBootNo = 0;
static void bootNote(const char *step) {
  Preferences p; p.begin("boot", false);
  if (!gBootNo) { gBootNo = p.getUInt("n", 0) + 1; p.putUInt("n", gBootNo); }
  char k[8]; snprintf(k, sizeof(k), "b%u", (unsigned)(gBootNo % 24));
  String v = step[0] == '#' ? String("#") + gBootNo + " reason=" + (int)esp_reset_reason() : p.getString(k, "");
  if (step[0] != '#') v += String(" ") + step + "=" + millis();
  p.putString(k, v); p.end();
}
#else
static void bootNote(const char *) {}
#endif

// ---- core 0 ---------------------------------------------------------------
static BaseUart gUart;
static SPIClass gSpi(HSPI);
static SdSource gSd;
static FlashSource gFlash;

static bool openCard() {
  uint8_t ver = 0;
  const base::Card c = base::bringUpCard(gUart, &ver);
  switch (c) {
    case base::Card::NoBase:  gBase = "none"; return false;
    case base::Card::NoPower: gBase = "no card power"; return false;
    case base::Card::Empty:   gBase = "no card"; return false;
    case base::Card::Ready:   gBase = "card"; break;
  }
  delay(50);                                     // the card's own start
  pinMode(NFC_CS, OUTPUT); digitalWrite(NFC_CS, HIGH);
  gSpi.begin(TF_SCK, TF_MISO, TF_MOSI, TF_CS);
  if (!SD.begin(TF_CS, gSpi, 20000000)) { gBase = "card not readable"; SD.end(); return false; }
  if (!gSd.open("/map.pmtiles")) { gBase = "no map on card"; SD.end(); return false; }
  return true;
}

// Where to start: the middle of a regional map, or the whole world
static void firstView(ByteSource &src) {
  uint8_t b[16];
  if (src.read(102, b, 16) != 16) return;
  int32_t v[4]; memcpy(v, b, 16);                // west, south, east, north, in 1e-7 degrees
  Lock l;
  const bool world = (int64_t)v[2] - v[0] > 1800000000LL;
  gCam.z = world ? 2 : 13;
  gCam.center(world ? 20 : (v[1] / 2 + v[3] / 2) * 1e-7, world ? 0 : (v[0] / 2 + v[2] / 2) * 1e-7);
  gCache.clear();
  gDirty = true;
}

static void loaderTask(void *) {
  static TileBuilder sd(gSd, big), flash(gFlash, big);
  TileBuilder *b = nullptr;
  bool card = false;
  uint32_t lastTry = 0;
  int failsInARow = 0;
  for (;;) {
    if (!card && (!lastTry || millis() - lastTry > 5000)) {      // a Base may be put on at any time
      if (openCard() && sd.open()) { card = true; b = &sd; gSource = "card"; failsInARow = 0; firstView(gSd); }
      else if (!b && gFlash.open() && flash.open()) { b = &flash; gSource = "flash"; firstView(gFlash); }
      lastTry = millis();
      if (!gProbeMs) gProbeMs = millis();
    }
    Slot *s = nullptr; char lang[4];
    if (b) {
      Lock l;
      Placed want[16];
      s = gCache.claim(want, visibleTiles(gCam, want, 16));
      memcpy(lang, gLang, sizeof(lang));
    }
    gLoaderStack = uxTaskGetStackHighWaterMark(nullptr);
    if (!s) { if (b && !gFullMs) gFullMs = millis(); vTaskDelay(pdMS_TO_TICKS(10)); continue; }
    const uint32_t t0 = millis();
    const TileBuilder::Result r = b->build(s->key, lang, s->px, s->labels);
    if (r != TileBuilder::Drawn) {
      const uint16_t bg = VtRender::background();
      for (int i = 0; i < 65536; i++) s->px[i] = (uint16_t)(bg << 8 | bg >> 8);
    }
    if (r == TileBuilder::Failed) { gFailed = gFailed + 1; failsInARow++; } else failsInARow = 0;
    gTileMs = millis() - t0; gTiles = gTiles + 1;
    if (!gFirstMs) gFirstMs = millis();
    {
      Lock l;
      gCache.done(s, !strcmp(lang, gLang));      // the language changed meanwhile: draw it again
      gDirty = true;
    }
    if (card && failsInARow >= 4) {              // the card or the Base was taken off
      gSd.close(); SD.end();
      card = false; b = nullptr; gSource = "none"; lastTry = 0;
    }
    vTaskDelay(1);
  }
}

// ---- core 1 ---------------------------------------------------------------
static Gesture gGesture;
static bool gInfo = false;                       // a tap shows the position and the attribution
static uint32_t gSplashAt = 0;                   // the title is on the screen since then. 0: no longer
static int gWaiting = 0;                         // tiles the last frame had to do without
static uint32_t gLastInput = 0;
static int gBright = 2;                          // 2 full, 1 dimmed, 0 off
static uint32_t gFrames = 0, gComposeMs = 0, gLabelMs = 0, gPushMs = 0;

// Black text with a white edge. The text is drawn once, into a small mask in internal RAM, and
// the edge is made from the mask: drawing the text nine times took most of the frame
static M5Canvas gMask;
static int textW(const char *s) { return gMask.textWidth(s); }
static const int MASK_W = 320, MASK_H = 26;
static void halo(const char *s, int cx, int cy) {
  int w = gMask.textWidth(s) + 4;
  if (w > MASK_W) w = MASK_W;
  gMask.fillRect(0, 0, w, MASK_H, 0);
  gMask.drawString(s, w / 2, MASK_H / 2);
  const uint8_t *m = (const uint8_t *)gMask.getBuffer();
  uint16_t *fb = (uint16_t *)gFrame.getBuffer();
  const int W = gFrame.width(), H = gFrame.height(), x0 = cx - w / 2, y0 = cy - MASK_H / 2;
  for (int y = 1; y < MASK_H - 1; y++) {
    if (y0 + y < 0 || y0 + y >= H) continue;
    const uint8_t *r = m + y * MASK_W;
    uint16_t *d = fb + (y0 + y) * W + x0;
    // l, c, n: whether the columns x-1, x and x+1 are set in one of the rows y-1 to y+1
    uint8_t l = 0, c = r[-MASK_W] | r[0] | r[MASK_W];
    for (int x = 0; x < w - 1; x++) {
      const uint8_t n = r[x + 1 - MASK_W] | r[x + 1] | r[x + 1 + MASK_W];
      if ((l | c | n) && x0 + x >= 0 && x0 + x < W) d[x] = r[x] ? 0x0000 : 0xFFFF;
      l = c; c = n;
    }
  }
}

// The title and the attribution. OpenStreetMap accepts a splash screen where space is short.
// It is up while the first tiles are drawn, so it costs no time
static void drawSplash() {
  const int cx = gCam.w / 2, cy = gCam.h / 2;
  gFrame.fillSprite(TFT_BLACK);
  gFrame.setTextDatum(textdatum_t::middle_center);
  const auto line = [&](const char *t, int y, const lgfx::IFont *f, uint16_t c) { gFrame.setTextColor(c); gFrame.drawString(t, cx, y, f); };
  line("Offgrid Tiny Map", cy - 74, &fonts::lgfxJapanGothic_36, TFT_WHITE);
  line("version " APP_VER_STR, cy - 38, &fonts::lgfxJapanGothic_20, TFT_LIGHTGREY);
  gFrame.fillRect(cx - 60, cy - 10, 120, 2, TFT_DARKGREY);
  line("© OpenStreetMap contributors", cy + 24, &fonts::lgfxJapanGothic_24, TFT_WHITE);
  line("openstreetmap.org/copyright", cy + 54, &fonts::lgfxJapanGothic_20, TFT_LIGHTGREY);
  line("© OpenMapTiles", cy + 90, &fonts::lgfxJapanGothic_20, TFT_WHITE);
  gFrame.pushSprite(0, 0);
}

static void drawFrame() {
  const uint32_t t0 = millis();
  Lock l;                                        // the loader waits, at most for one frame
  const uint16_t bg = VtRender::background();
  gWaiting = compose((uint16_t *)gFrame.getBuffer(), gCam, gCache, (uint16_t)(bg << 8 | bg >> 8));
  const uint32_t t1 = millis();
  gMask.setFont(&fonts::lgfxJapanGothic_20);
  ScreenLabel lab[24];
  const int n = placeLabels(gCam, gCache, 20, textW, lab, 24);
  for (int i = 0; i < n; i++) halo(lab[i].text, lab[i].x, lab[i].y);
  const int cx = gCam.w / 2, cy = gCam.h / 2;
  if (gInfo) {
    char s[64]; double la, lo; gCam.latLon(&la, &lo);
    gFrame.drawFastHLine(cx - 8, cy, 17, TFT_RED); gFrame.drawFastVLine(cx, cy - 8, 17, TFT_RED);
    gMask.setFont(&fonts::lgfxJapanGothic_16);
    snprintf(s, sizeof(s), "z%d  %.4f, %.4f", gCam.z, la, lo); halo(s, cx, gCam.h - 62);
    halo("© OpenMapTiles", cx, gCam.h - 42); halo("© OpenStreetMap", cx, gCam.h - 24);
  }
  if (!strcmp(gSource, "none")) {
    gMask.setFont(&fonts::lgfxJapanGothic_20);
    halo("No map", cx, cy - 14);
    halo(gBase, cx, cy + 14);
  }
  const uint32_t t2 = millis();
  gFrame.pushSprite(0, 0);
  gComposeMs = t1 - t0; gLabelMs = t2 - t1; gPushMs = millis() - t2; gFrames++;
}

static void bright(int level) {
  if (level == gBright) return;
  gBright = level;
  M5.Display.setBrightness(level == 2 ? 160 : level == 1 ? 24 : 0);
}

static void zoomBy(int d, int x, int y) {
  gGesture.stop();
  Lock l;
  if (gCam.zoomAt(x, y, gCam.z + d)) gDirty = true;
}

// A finger for the tests: `drag` and `dtap` put samples here, and they go the same way as real ones
static struct { int n = 0, i = 0; struct { bool down; int16_t x, y; } at[64]; } gFake;

static void touch() {
  int x = 0, y = 0; bool down = false;
  if (gFake.i < gFake.n) { down = gFake.at[gFake.i].down; x = gFake.at[gFake.i].x; y = gFake.at[gFake.i].y; gFake.i++; }
  else if (M5.Touch.getCount()) { const auto &t = M5.Touch.getDetail(0); down = t.isPressed(); x = t.x; y = t.y; }
  static bool swallow = false;                   // the touch that wakes the screen does nothing else
  if (down) { if (!gBright) swallow = true; gLastInput = millis(); }
  if (swallow) { if (!down) swallow = false; down = false; }
  const GestureOut g = gGesture.update(millis(), down, x, y);
  if (g.dx || g.dy) { Lock l; gCam.pan(g.dx, g.dy); gDirty = true; }
  if (g.doubleTap) zoomBy(1, g.x, g.y);
  if (g.tap) { gInfo = !gInfo; gDirty = true; }
}

static void screenshot() {
  const int w = gFrame.width(), h = gFrame.height(), nb = w * h * 2;
  const uint8_t *p = (const uint8_t *)gFrame.getBuffer();
  char pre[96]; snprintf(pre, sizeof(pre), "w=%d|h=%d|fmt=rgb565be|pack=spi_be|nbytes=%d|", w, h, nb);
  uint32_t crc = esp_rom_crc32_le(0, (const uint8_t *)pre, strlen(pre)); crc = esp_rom_crc32_le(crc, p, nb);
  Serial.printf("ESPREC1 w=%d h=%d fmt=rgb565be pack=spi_be nbytes=%d crc=%08x\n", w, h, nb, (unsigned)crc);
  static const char *const A = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  char line[130];
  for (int i = 0; i < nb; i += 96) {
    int k = 0;
    for (int j = i; j < i + 96 && j < nb; j += 3) {
      const int left = nb - j;
      const uint32_t v = p[j] << 16 | (left > 1 ? p[j + 1] << 8 : 0) | (left > 2 ? p[j + 2] : 0);
      line[k++] = A[v >> 18]; line[k++] = A[v >> 12 & 63];
      line[k++] = left > 1 ? A[v >> 6 & 63] : '='; line[k++] = left > 2 ? A[v & 63] : '=';
    }
    line[k++] = '\n';
    for (int o = 0; o < k;) { const size_t s = Serial.write((const uint8_t *)line + o, k - o); o += s; if (!s) delay(1); }
  }
  Serial.println("ESPREC1_END");
}

static void command(const char *c) {
  double la, lo; int a, b, d, e, ms;
  if (sscanf(c, "center %lf %lf", &la, &lo) == 2) { Lock l; gCam.center(la, lo); gDirty = true; Serial.println("ok center"); }
  else if (sscanf(c, "zoom %d", &a) == 1) { zoomBy(a - gCam.z, gCam.w / 2, gCam.h / 2); Serial.printf("ok zoom %d\n", gCam.z); }
  else if (sscanf(c, "drag %d %d %d %d %d", &a, &b, &d, &e, &ms) == 5) {
    int n = ms / 25; if (n < 2) n = 2; if (n > 60) n = 60;
    for (int i = 0; i <= n; i++) gFake.at[i] = {true, (int16_t)(a + (d - a) * i / n), (int16_t)(b + (e - b) * i / n)};
    gFake.at[n + 1] = {false, 0, 0}; gFake.n = n + 2; gFake.i = 0; Serial.println("ok drag");
  } else if (sscanf(c, "dtap %d %d", &a, &b) == 2) {
    const bool s[6] = {true, true, false, true, true, false};
    for (int i = 0; i < 6; i++) gFake.at[i] = {s[i], (int16_t)a, (int16_t)b};
    gFake.n = 6; gFake.i = 0; Serial.println("ok dtap");
  } else if (!strncmp(c, "lang ", 5) && langOk(c + 5)) {
    { Lock l; strlcpy(gLang, c + 5, sizeof(gLang)); gCache.clear(); gDirty = true; }
    Preferences p; p.begin("map", false); p.putString("lang", gLang); p.end(); Serial.printf("ok lang %s\n", gLang);
  } else if (!strcmp(c, "esprec shot") || !strcmp(c, "shot")) screenshot();
#ifdef BOOT_LOG
  else if (!strcmp(c, "bootlog")) {
    Preferences p; p.begin("boot", true); const uint32_t n = p.getUInt("n", 0);
    for (uint32_t i = n > 23 ? n - 23 : 1; i <= n; i++) { char k[8]; snprintf(k, sizeof(k), "b%u", (unsigned)(i % 24)); Serial.println(p.getString(k, "-")); }
    p.end(); Serial.println("ok bootlog");
  }
#endif
  else if (sscanf(c, "pan %d %d", &a, &b) == 2) { Lock l; gCam.pan(a, b); gDirty = true; Serial.println("ok pan"); }
  else if (!strcmp(c, "splash")) { drawSplash(); Serial.println("ok splash"); }       // until the next frame
  else if (!strcmp(c, "waiting")) Serial.printf("ok waiting %d\n", gDirty ? 99 : gWaiting);
  else if (!strcmp(c, "panel"))
    Serial.printf("ok panel refreshes=%d/200ms was=%02x reset=%d wake=%02x probe=%lu first=%lu full=%lu ms\n", panelRefreshes(200), gPanelWas & 0xFF,
                  (int)esp_reset_reason(), M5.In_I2C.readRegister8(PM1_ADDR, 0x05, 100000),
                  (unsigned long)gProbeMs, (unsigned long)gFirstMs, (unsigned long)gFullMs);
  else if (!strcmp(c, "reboot")) {                // by the power chip, as its button does
    Serial.println("ok reboot"); Serial.flush(); delay(50);
    M5.In_I2C.writeRegister8(PM1_ADDR, PM1_SYS_CMD, 0xA2, 100000);
  } else if (!strcmp(c, "stat")) {
    Lock l;
    Serial.printf("ok stat ver=%s up=%lu source=%s base=%s heard=%d z=%d ready=%d tiles=%lu last=%lums failed=%lu "
                  "frames=%lu compose=%lu labels=%lu push=%lu heap=%u psram=%u stack=%u/%u bat=%d\n",
                  APP_VER_STR, (unsigned long)(millis() / 1000), gSource, gBase, gUart.echoed, gCam.z, gCache.ready(),
                  (unsigned long)gTiles, (unsigned long)gTileMs, (unsigned long)gFailed, (unsigned long)gFrames,
                  (unsigned long)gComposeMs, (unsigned long)gLabelMs, (unsigned long)gPushMs, (unsigned)ESP.getFreeHeap(),
                  (unsigned)ESP.getFreePsram(), (unsigned)uxTaskGetStackHighWaterMark(nullptr), (unsigned)gLoaderStack,
                  (int)M5.Power.getBatteryLevel());
  } else Serial.println("err ?");
}

static void serialPoll() {
  static char line[80]; static size_t n = 0;
  while (Serial.available()) {
    const char ch = (char)Serial.read();
    if (ch == '\n' || ch == '\r') { line[n] = 0; if (n) { gLastInput = millis(); command(line); } n = 0; }
    else if (n + 1 < sizeof(line)) line[n++] = ch;
  }
}

void setup() {
  bootNote("#");
  panelOff();
  auto cfg = M5.config();
  M5.begin(cfg);
  M5.Display.setBrightness(160);
  gCam.w = M5.Display.width(); gCam.h = M5.Display.height();
  gCam.center(20, 0);
  gFrame.setPsram(true); gFrame.setColorDepth(16);
  gCanvas = gFrame.createSprite(gCam.w, gCam.h) != nullptr;
  if (gCanvas) drawSplash();
  gSplashAt = millis();
  bootNote("splash");
  Serial.begin(115200);
  Serial.setTxTimeoutMs(20);                     // nobody listening must not stop the map
  M5.In_I2C.bitOn(PM1_ADDR, PM1_PWR_CFG, PM1_DCDC_EN, 100000);
  gLock = xSemaphoreCreateMutex();
  { Preferences p; if (p.begin("map", true)) { const String s = p.getString("lang", "en"); if (langOk(s.c_str())) strlcpy(gLang, s.c_str(), sizeof(gLang)); p.end(); } }
  gMask.setPsram(false); gMask.setColorDepth(8);
  const bool mask = gMask.createSprite(MASK_W, MASK_H) != nullptr;
  gMask.setTextDatum(textdatum_t::middle_center); gMask.setTextColor(TFT_WHITE);
  bool ok = gCanvas && mask && inf::reserveWindow() && gUart.begin();
  for (Slot &s : gSlots) {
    s.px = (uint16_t *)big(256 * 256 * 2);
    s.labels = (TileLabels *)big(sizeof(TileLabels));
    ok = ok && s.px && s.labels;
  }
  if (!ok) { M5.Display.print("out of memory"); Serial.println("[boot] out of memory"); for (;;) delay(1000); }
  Serial.printf("[boot] splash %lu, ready %lu ms, %s board=%d display %dx%d psram free %u\n", (unsigned long)gSplashAt, (unsigned long)millis(), APP_VER_STR, (int)M5.getBoard(), gCam.w, gCam.h, (unsigned)ESP.getFreePsram());
  xTaskCreatePinnedToCore(loaderTask, "loader", 20480, nullptr, 1, nullptr, 0);
}

void loop() {
  M5.update();
  serialPoll();
  touch();
  if (M5.BtnA.wasPressed() || M5.BtnB.wasPressed()) {
    if (gBright) zoomBy(M5.BtnB.wasPressed() ? 1 : -1, gCam.w / 2, gCam.h / 2);        // yellow out, blue in
    gLastInput = millis();
  }
#ifdef BOOT_LOG
  static bool noted = false;
  if (!noted && gFullMs && !gDirty) {
    noted = true; char t[40]; snprintf(t, sizeof(t), "was=%02x te=%d full", gPanelWas & 0xFF, panelRefreshes(200)); bootNote(t);
  }
#endif
  if (gSplashAt) {                               // until the first view is complete, and long enough to read
    const uint32_t t = millis() - gSplashAt;
    if (t < 2500 || (t < 8000 && !gFullMs && strcmp(gSource, "none"))) { gLastInput = millis(); delay(5); return; }
    gSplashAt = 0; gDirty = true;
  }
  const uint32_t idle = millis() - gLastInput;   // an AMOLED should not show one picture for hours
  bright(idle > 180000 ? 0 : idle > 60000 ? 1 : 2);
  if (gDirty && gBright) { gDirty = false; drawFrame(); }
  else delay(5);
}
