#include "hw.h"
#include "pins.h"
#include "gt911_config.h"
#include "settings.h"
#include <Wire.h>
#include <SPI.h>
#include <FS.h>
#include <SD.h>
#include "driver/gpio.h"
#include "esp_sleep.h"
#include "bus/Bus_SPI.h"
#include "board/boards/reTerminal_ePaper_Boards.h"
#include "panel/configs/Seeed_Panel_Configs.h"
#include "driver/epaper/Driver_SSD2677.h"
#include "panel/Panel_EPaper.h"

Seeed_GFX display(Seeed_Product::reTerminal_Sticky);

namespace hw {

// =====================================================================
// Buttons: an interrupt timestamps every edge so presses are never lost
// while the e-ink is busy refreshing. Debounce happens in process().
// =====================================================================
static DRAM_ATTR const uint8_t BTN_PINS[3] = {PIN_BTN_OK, PIN_BTN_UP, PIN_BTN_DOWN};

struct RawEdge { uint8_t btn; uint8_t down; uint32_t t; };
static constexpr uint8_t RAWN = 64;
static volatile RawEdge rawQ[RAWN];
static volatile uint8_t rawHead = 0, rawTail = 0;
static volatile uint32_t lastAnyEdge[3] = {0, 0, 0};

static void IRAM_ATTR btnIsr(void* arg) {
  uint8_t b = (uint8_t)(uintptr_t)arg;
  uint32_t t = millis();
  uint8_t down = gpio_get_level((gpio_num_t)BTN_PINS[b]) == 0;
  lastAnyEdge[b] = t;
  uint8_t n = (rawHead + 1) % RAWN;
  if (n == rawTail) return;  // queue full; resync will repair state
  rawQ[rawHead].btn = b;
  rawQ[rawHead].down = down;
  rawQ[rawHead].t = t;
  rawHead = n;
}

struct BtnState { bool down; uint32_t downAt; uint32_t upAt; bool longFired; uint32_t lastRep; };
static BtnState bs[3];

static constexpr uint8_t EVN = 32;
static Event evq[EVN];
static uint8_t evHead = 0, evTail = 0;
static uint32_t lastActivity = 0;
static bool awakeLock = false;

static void pushEv(const Event& e) {
  uint8_t n = (evHead + 1) % EVN;
  if (n == evTail) return;
  evq[evHead] = e;
  evHead = n;
}
static bool evEmpty() { return evHead == evTail; }

static void handleEdge(uint8_t b, bool down, uint32_t t) {
  BtnState& s = bs[b];
  if (down == s.down) return;
  if (down) {
    if (t - s.upAt < 25) return;  // release bounce
    s.down = true; s.downAt = t; s.longFired = false;
    Event e; e.type = EV_KEYDOWN; e.btn = b; e.t = t; pushEv(e);
  } else {
    if (t - s.downAt < 25) return;  // press bounce
    s.down = false; s.upAt = t;
    Event e; e.type = EV_KEYUP; e.btn = b; e.t = t; e.dur = t - s.downAt; pushEv(e);
    if (!s.longFired) {
      Event p; p.btn = b; p.t = s.downAt; p.dur = t - s.downAt;
      p.type = (p.dur >= LONG_MS) ? EV_LONG : EV_PRESS;
      pushEv(p);
    }
  }
  lastActivity = millis();
}

// ---------------- touch (best effort, chip is undocumented) ----------------
enum TouchChip : uint8_t { T_NONE, T_FTCST, T_GT911 };
static TouchChip tChip = T_NONE;
static uint8_t tAddr = 0;
static const char* tName = "none";
static bool tDown = false;
static uint32_t tStart = 0, tLastPoll = 0;
static int16_t tX = 0, tY = 0;

static bool i2cProbe(TwoWire& w, uint8_t a) {
  w.beginTransmission(a);
  return w.endTransmission() == 0;
}
static bool i2cReadReg(TwoWire& w, uint8_t a, uint8_t reg, uint8_t* buf, int n) {
  w.beginTransmission(a);
  w.write(reg);
  if (w.endTransmission(false) != 0) return false;
  if (w.requestFrom((int)a, n) != n) return false;
  for (int i = 0; i < n; i++) buf[i] = w.read();
  return true;
}
static bool i2cReadReg16(TwoWire& w, uint8_t a, uint16_t reg, uint8_t* buf, int n) {
  w.beginTransmission(a);
  w.write(reg >> 8); w.write(reg & 0xFF);
  if (w.endTransmission(false) != 0) return false;
  if (w.requestFrom((int)a, n) != n) return false;
  for (int i = 0; i < n; i++) buf[i] = w.read();
  return true;
}

// Goodix GT911 reset: the INT level at the moment RST is released selects the
// I2C address (LOW = 0x5D, HIGH = 0x14). Mirrors Seeed_GFX2's Touch_GT911.
// Same timing as Seeed's official ESP-IDF GT911 driver (OSHW-reTerminal-Sticky):
// the 60 ms INT-low pulse after reset is what starts the chip's firmware.
static void gt911Reset(bool primary) {
  pinMode(PIN_TP_RST, OUTPUT);
  pinMode(PIN_TP_INT, OUTPUT);
  digitalWrite(PIN_TP_RST, LOW);
  digitalWrite(PIN_TP_INT, primary ? LOW : HIGH);
  delay(20);
  digitalWrite(PIN_TP_RST, HIGH);
  delay(10);
  digitalWrite(PIN_TP_INT, LOW);
  delay(60);
  pinMode(PIN_TP_INT, INPUT);
  delay(50);
}

static bool flipped = false;
static void touchBegin() {
  pinMode(PIN_TP_EN, OUTPUT); digitalWrite(PIN_TP_EN, HIGH);
  delay(20);
  gt911Reset(false);  // keep the 0x14 address this board's chip came up on
  Wire1.begin(PIN_TP_SDA, PIN_TP_SCL, 100000);
  // FocalTech FT6x36/FT5x06 (0x38) and Hynitron CST8xx (0x15) share a register layout.
  if (i2cProbe(Wire1, 0x38)) { tChip = T_FTCST; tAddr = 0x38; tName = "FT-type @0x38"; return; }
  if (i2cProbe(Wire1, 0x15)) { tChip = T_FTCST; tAddr = 0x15; tName = "CST-type @0x15"; return; }
  if (i2cProbe(Wire1, 0x5D)) { tChip = T_GT911; tAddr = 0x5D; tName = "GT911 @0x5D"; return; }
  if (i2cProbe(Wire1, 0x14)) { tChip = T_GT911; tAddr = 0x14; tName = "GT911 @0x14"; return; }
  gt911Reset(true);
  if (i2cProbe(Wire1, 0x5D)) { tChip = T_GT911; tAddr = 0x5D; tName = "GT911 @0x5D"; return; }
  for (uint8_t a = 0x08; a < 0x78; a++) {
    if (i2cProbe(Wire1, a)) {
      static char buf[32];
      snprintf(buf, sizeof(buf), "unknown chip @0x%02X", a);
      tName = buf;
      break;
    }
  }
}

static bool i2cWriteReg16(TwoWire& w, uint8_t a, uint16_t reg, const uint8_t* buf, int n) {
  w.beginTransmission(a);
  w.write(reg >> 8); w.write(reg & 0xFF);
  w.write(buf, n);
  return w.endTransmission() == 0;
}

// The Sticky's GT911 has no stored config, so write Seeed's (from the factory
// firmware) unless the chip already holds it. Same steps as Seeed's
// GT911::applyConfig: clear status, write the block, set config_fresh, then
// wait for the chip to clear 0x8100 to show it accepted the config.
static bool gt911EnsureConfig() {
  uint8_t cur[5] = {0};
  i2cReadReg16(Wire1, tAddr, 0x8047, cur, 5);
  LOG.printf("[touch] stored config: ver=%02X res=%ux%u\n", cur[0], cur[1] | (cur[2] << 8), cur[3] | (cur[4] << 8));
  if (cur[0] != 0 && (cur[1] | cur[2]) && (cur[3] | cur[4])) return true;  // chip has a usable config
  for (int attempt = 0; attempt < 3; attempt++) {
    const uint8_t zero = 0;
    i2cWriteReg16(Wire1, tAddr, 0x814E, &zero, 1);
    bool ok = true;
    // 186 bytes: 0x8047..0x80FE config, 0x80FF checksum, 0x8100 config_fresh.
    // Write in chunks (the Wire buffer is 128 bytes); config_fresh goes last.
    for (int off = 0; off < 185 && ok; off += 48) {
      int n = min(48, 185 - off);
      ok = i2cWriteReg16(Wire1, tAddr, 0x8047 + off, GT911_STICKY_CONFIG + off, n);
    }
    if (ok) ok = i2cWriteReg16(Wire1, tAddr, 0x8100, GT911_STICKY_CONFIG + 185, 1);
    for (int i = 0; ok && i < 25; i++) {
      delay(20);
      uint8_t fresh = 1;
      bool r = i2cReadReg16(Wire1, tAddr, 0x8100, &fresh, 1);
      if (r && fresh == 0) {
        LOG.printf("[touch] GT911 config written (attempt %d)\n", attempt + 1);
        delay(50);
        return true;
      }
    }
    delay(60);
  }
  return false;
}

bool touchRawRead(int16_t& x, int16_t& y) {
  uint8_t b[5];
  if (tChip == T_FTCST) {
    if (!i2cReadReg(Wire1, tAddr, 0x02, b, 5)) return false;
    uint8_t n = b[0] & 0x0F;
    if (n == 0 || n > 5) return false;
    x = ((b[1] & 0x0F) << 8) | b[2];
    y = ((b[3] & 0x0F) << 8) | b[4];
    return true;
  }
  if (tChip == T_GT911) {
    uint8_t st;
    if (!i2cReadReg16(Wire1, tAddr, 0x814E, &st, 1)) return false;
    bool got = false;
    if ((st & 0x80) && (st & 0x0F)) {
      uint8_t p[4];
      if (i2cReadReg16(Wire1, tAddr, 0x8150, p, 4)) {
        x = p[0] | (p[1] << 8);
        y = p[2] | (p[3] << 8);
        got = true;
      }
    }
    if (st & 0x80) {  // clear status
      Wire1.beginTransmission(tAddr);
      Wire1.write(0x81); Wire1.write(0x4E); Wire1.write(0x00);
      Wire1.endTransmission();
    }
    return got;
  }
  return false;
}

static int16_t lastRX = 0, lastRY = 0;
void touchLastRaw(int16_t& x, int16_t& y) { x = lastRX; y = lastRY; }

static bool touchMapped(int16_t& x, int16_t& y) {
  int16_t rx, ry;
  if (!touchRawRead(rx, ry)) return false;
  lastRX = rx; lastRY = ry;
  if (tChip == T_GT911) {  // GT911 reports portrait axes, rotated 180 vs. the panel (measured)
    int16_t t = rx;
    rx = display.width() - 1 - ry;
    ry = display.height() - 1 - t;
  }
  if (cfg.touchSwap) { int16_t t = rx; rx = ry; ry = t; }
  if (cfg.touchFlipX) rx = display.width() - 1 - rx;
  if (cfg.touchFlipY) ry = display.height() - 1 - ry;
  if (flipped) { rx = display.width() - 1 - rx; ry = display.height() - 1 - ry; }
  x = constrain(rx, 0, display.width() - 1);
  y = constrain(ry, 0, display.height() - 1);
  return true;
}

bool touchAvailable() { return tChip != T_NONE; }
const char* touchName() { return tName; }

static void pollTouch(uint32_t now) {
  if (tChip == T_NONE || now - tLastPoll < 20) return;
  tLastPoll = now;
  int16_t x, y;
  bool on = touchMapped(x, y);
  if (on) {
    tX = x; tY = y;
    if (!tDown) {
      tDown = true; tStart = now;
      Event e; e.type = EV_KEYDOWN; e.btn = BTN_TOUCH; e.t = now; e.x = x; e.y = y; pushEv(e);
      lastActivity = now;
    }
  } else if (tDown) {
    tDown = false;
    Event e; e.type = EV_KEYUP; e.btn = BTN_TOUCH; e.t = now; e.dur = now - tStart; e.x = tX; e.y = tY; pushEv(e);
    if (now - tStart < 800) {
      Event t; t.type = EV_TAP; t.btn = BTN_TOUCH; t.t = tStart; t.x = tX; t.y = tY; pushEv(t);
    }
    lastActivity = now;
  }
}

static void pollOrientation(uint32_t now);
static void serviceRtcWrite();

static void process() {
  uint32_t now = millis();
  while (rawTail != rawHead) {
    uint8_t b = rawQ[rawTail].btn, d = rawQ[rawTail].down;
    uint32_t t = rawQ[rawTail].t;
    rawTail = (rawTail + 1) % RAWN;
    handleEdge(b, d, t);
  }
  for (uint8_t b = 0; b < 3; b++) {
    bool lv = gpio_get_level((gpio_num_t)BTN_PINS[b]) == 0;
    if (lv != bs[b].down && now - lastAnyEdge[b] > 40) handleEdge(b, lv, now);
    BtnState& s = bs[b];
    if (s.down) {
      if (!s.longFired && now - s.downAt >= LONG_MS) {
        s.longFired = true; s.lastRep = now;
        Event e; e.type = EV_LONG; e.btn = b; e.t = s.downAt; e.dur = now - s.downAt; pushEv(e);
      } else if (s.longFired && now - s.lastRep >= 160 && evEmpty()) {
        s.lastRep = now;
        Event e; e.type = EV_REPEAT; e.btn = b; e.t = now; pushEv(e);
      }
      lastActivity = now;
    }
  }
  pollTouch(now);
  pollOrientation(now);
  serviceRtcWrite();
}

bool poll(Event& e) {
  process();
  if (evEmpty()) return false;
  e = evq[evTail];
  evTail = (evTail + 1) % EVN;
  return true;
}

static void (*tickHook)() = nullptr;
static void (*sleepHook)() = nullptr;
static uint32_t lastTick = 0;
static bool inTick = false;
void setTickHook(void (*fn)()) { tickHook = fn; }
void setSleepHook(void (*fn)()) { sleepHook = fn; }

void runTick() {
  if (!tickHook || inTick) return;
  uint32_t ms = millis();
  if (ms - lastTick < 1000) return;
  lastTick = ms;
  inTick = true;
  tickHook();
  inTick = false;
}

Event wait(uint32_t timeoutMs) {
  uint32_t start = millis();
  Event e;
  for (;;) {
    if (poll(e)) return e;
    if (timeoutMs && millis() - start >= timeoutMs) return Event();
    runTick();
    if (!awakeLock && cfg.sleepMin > 0 &&
        millis() - lastActivity > (uint32_t)cfg.sleepMin * 60000UL) {
      if (sleepHook) sleepHook(); else sleepNow();
      lastActivity = millis();
    }
    delay(5);
  }
}

void flushInput() {
  Event e;
  while (poll(e)) {}
}

bool isDown(uint8_t b) { return b < 3 ? bs[b].down : tDown; }
void keepAwake(bool on) { awakeLock = on; lastActivity = millis(); }

// ---------------- sidetone task (core 0) ----------------
static volatile bool sidetoneEnabled = false;
static void sidetoneTask(void*) {
  bool on = false;
  for (;;) {
    if (sidetoneEnabled) {
      bool d = gpio_get_level((gpio_num_t)PIN_BTN_OK) == 0;
      if (d != on) { on = d; if (on) toneOn(cfg.toneHz); else toneOff(); }
    } else if (on) {
      on = false; toneOff();
    }
    vTaskDelay(1);
  }
}
void sidetone(bool on) { sidetoneEnabled = on; if (!on) toneOff(); }

// =====================================================================
// Buzzer
// =====================================================================
static bool buzReady = false;
void toneOn(uint16_t f) {
  if (cfg.volume == 0) return;
  if (!buzReady) { ledcAttach(PIN_BUZZER, 2000, 10); buzReady = true; }
  ledcChangeFrequency(PIN_BUZZER, f, 10);
  uint32_t duty = map(cfg.volume, 1, 10, 25, 512);  // 50% duty = loudest
  ledcWrite(PIN_BUZZER, duty);
}
void toneOff() { if (buzReady) ledcWrite(PIN_BUZZER, 0); }
void beep(uint16_t f, uint16_t ms) { toneOn(f); delay(ms); toneOff(); }
void click() { beep(2400, 8); }

// =====================================================================
// Display refresh with ghosting control
// =====================================================================
static int partials = 0;
static int ghostLimit = 40;
void setGhostLimit(int n) { ghostLimit = n; }

// Not every Sticky panel controller has a fast waveform (SSD1677 does not),
// so fall back to a full-screen partial refresh, then to a full refresh.
static bool fastOk = true;
void show(Refresh r) {
  if (r == R_FULL || partials >= ghostLimit) { display.refresh(); partials = 0; return; }
  if (fastOk && display.refreshFast().ok()) { partials++; return; }
  fastOk = false;
  if (display.refreshPartial(0, 0, display.width(), display.height()).ok()) { partials++; return; }
  display.refresh(); partials = 0;
}

void showRegion(int x, int y, int w, int h) {
  if (partials >= ghostLimit) { display.refresh(); partials = 0; return; }
  int x0 = max(0, x) & ~7;
  int x1 = min((int)display.width(), x + w);
  x1 = min((int)display.width(), (x1 + 7) & ~7);
  int y0 = max(0, y);
  int y1 = min((int)display.height(), y + h);
  if (x1 <= x0 || y1 <= y0) return;
  if (display.refreshPartial(x0, y0, x1 - x0, y1 - y0).ok()) partials++;
  else { display.refresh(); partials = 0; }
}

// =====================================================================
// Auto-flip 180 degrees using the LSM6DS3TR-C accelerometer (I2C 0x6A).
// =====================================================================
#define IMU_ADDR 0x6A
// Which accelerometer axis points "down" when the Sticky is held the normal
// way up (buttons on top), and its sign. Set from calibration logs.
// Landscape uses the accelerometer's X axis. Measured on this unit while held so
// the text reads correctly: gravity on -X = right way up, +X = upside down.
static int8_t imuAxis = 0, imuSign = -1;
static bool imuOk = false;
static uint8_t baseRot = 0;
static uint32_t imuLast = 0, imuLogLast = 0;
static int8_t want = 0, wantCount = 0;
bool imuLog = false;
static bool autoFlip = true;
static bool orientationHeld = false;

static void imuBegin() {
  uint8_t who = 0;
  if (!i2cReadReg(Wire, IMU_ADDR, 0x0F, &who, 1) || (who != 0x6A && who != 0x69)) return;
  Wire.beginTransmission(IMU_ADDR); Wire.write(0x10); Wire.write(0x40); Wire.endTransmission();  // CTRL1_XL: 104 Hz, +-2 g
  imuOk = true;
}

static bool imuRead(int16_t a[3]) {
  uint8_t b[6];
  if (!i2cReadReg(Wire, IMU_ADDR, 0x28, b, 6)) return false;
  for (int i = 0; i < 3; i++) a[i] = (int16_t)(b[2 * i] | (b[2 * i + 1] << 8));
  return true;
}

static uint8_t rev8(uint8_t v) {
  v = (v & 0xF0) >> 4 | (v & 0x0F) << 4;
  v = (v & 0xCC) >> 2 | (v & 0x33) << 2;
  v = (v & 0xAA) >> 1 | (v & 0x55) << 1;
  return v;
}

// Rotate the 1-bpp framebuffer 180 degrees in place (reverse bytes + bits),
// switch the drawing rotation, and redraw, so the current screen just turns over.
static void applyFlip(bool f) {
  Panel_EPaper& p = static_cast<Panel_EPaper&>(display.panel());
  uint8_t* fb = p.frameBuffer();
  size_t n = p.frameBufferSize();
  // Rotate only the visible W x H area, pixel by pixel, so any row padding in
  // the buffer cannot shift the picture. Physical layout: 1 bpp, MSB first.
  const int W = 800, H = 480;
  size_t stride = n / H;
  uint8_t* tmp = (fb && n && stride * 8 >= (size_t)W) ? (uint8_t*)ps_malloc(n) : nullptr;
  if (tmp) {
    memcpy(tmp, fb, n);
    for (int y = 0; y < H; y++) {
      const uint8_t* src = tmp + (size_t)y * stride;
      uint8_t* dst = fb + (size_t)(H - 1 - y) * stride;
      for (int x = 0; x < W; x++) {
        int dx = W - 1 - x;
        uint8_t bit = (src[x >> 3] >> (7 - (x & 7))) & 1;
        if (bit) dst[dx >> 3] |= (0x80 >> (dx & 7));
        else dst[dx >> 3] &= ~(0x80 >> (dx & 7));
      }
    }
    free(tmp);
  }
  flipped = f;
  LOG.printf("[imu] screen %s (buffer %u bytes, stride %u)\n", f ? "flipped upside down" : "back to normal",
             (unsigned)n, (unsigned)stride);
  display.setRotation(f ? (baseRot + 2) & 3 : baseRot);
  display.refresh();
  partials = 0;
}

bool isFlipped() { return flipped; }

static void pollOrientation(uint32_t now) {
  if (!imuOk || now - imuLast < 250) return;
  imuLast = now;
  int16_t a[3];
  if (!imuRead(a)) return;
  if (imuLog && now - imuLogLast > 1000) { imuLogLast = now; LOG.printf("[imu] x=%d y=%d z=%d\n", a[0], a[1], a[2]); }
  int32_t g = (int32_t)a[imuAxis] * imuSign;   // 1 g ~= 16400 at +-2 g
  int8_t w = g > 9000 ? 1 : (g < -9000 ? -1 : 0);  // 1 = normal, -1 = upside down, 0 = flat / unsure
  if (w == 0 || w != want) { want = w; wantCount = 0; return; }
  if (++wantCount < 3) return;                     // ~0.75 s of steady orientation
  bool f = want < 0;
  if (autoFlip && !orientationHeld && f != flipped && !sdMounted()) applyFlip(f);
}

// =====================================================================
// SD card (shares SPI with the panel; mount only while in use)
// =====================================================================
static SPIClass* sdSpi = nullptr;
static int sdDepth = 0;

bool sdPresent() { return digitalRead(PIN_SD_DET) == LOW; }
bool sdMounted() { return sdDepth > 0; }

bool sdMount() {
  if (sdDepth > 0) { sdDepth++; return true; }
  if (!sdSpi || !sdPresent()) return false;
  static const uint32_t freqs[] = {4000000, 2000000, 1000000};
  for (uint32_t f : freqs) {
    if (SD.begin(PIN_SD_CS, *sdSpi, f)) { sdDepth = 1; return true; }
    SD.end();
    delay(20);
  }
  return false;
}

void sdUnmount() {
  if (sdDepth == 0) return;
  if (--sdDepth == 0) {
    SD.end();
    digitalWrite(PIN_SD_CS, HIGH);
  }
}

// =====================================================================
// Clock. The PCF8563 RTC holds UTC. At boot it sets the ESP32 system clock,
// which keeps running through light sleep; the screen shows local time via the
// POSIX time zone in settings. WiFi time sync updates the system clock and the
// RTC is rewritten from it.
// =====================================================================
static bool rtcPresent = false;
static bool clockValid = false;
static volatile bool rtcWritePending = false;

static uint8_t bcd2bin(uint8_t v) { return (v & 0x0F) + 10 * (v >> 4); }
static uint8_t bin2bcd(uint8_t v) { return ((v / 10) << 4) | (v % 10); }

// Days since 1970-01-01 for a civil date (Howard Hinnant's algorithm).
static int64_t daysFromCivil(int y, unsigned m, unsigned d) {
  y -= m <= 2;
  const int64_t era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = (unsigned)(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + (int64_t)doe - 719468;
}

static bool rtcReadUtc(time_t& t) {
  uint8_t b[7];
  if (!rtcPresent || !i2cReadReg(Wire, I2C_ADDR_RTC, 0x02, b, 7)) return false;
  if (b[0] & 0x80) return false;  // VL: clock integrity lost
  int sec = bcd2bin(b[0] & 0x7F), min = bcd2bin(b[1] & 0x7F), hour = bcd2bin(b[2] & 0x3F);
  int day = bcd2bin(b[3] & 0x3F), mon = bcd2bin(b[5] & 0x1F), year = 2000 + bcd2bin(b[6]);
  if (mon < 1 || mon > 12 || day < 1 || year < 2024) return false;
  t = (time_t)(daysFromCivil(year, mon, day) * 86400 + hour * 3600 + min * 60 + sec);
  return true;
}

static bool rtcWriteUtc(time_t t) {
  if (!rtcPresent) return false;
  struct tm g;
  gmtime_r(&t, &g);
  Wire.beginTransmission(I2C_ADDR_RTC);
  Wire.write(0x02);
  Wire.write(bin2bcd(g.tm_sec));
  Wire.write(bin2bcd(g.tm_min));
  Wire.write(bin2bcd(g.tm_hour));
  Wire.write(bin2bcd(g.tm_mday));
  Wire.write(g.tm_wday);
  Wire.write(bin2bcd(g.tm_mon + 1));
  Wire.write(bin2bcd((g.tm_year + 1900) % 100));
  return Wire.endTransmission() == 0;
}

static void setSystemTime(time_t t) {
  struct timeval tv = {t, 0};
  settimeofday(&tv, nullptr);
  clockValid = true;
}

void setTimezone(const char* tz) {
  setenv("TZ", tz && *tz ? tz : "UTC0", 1);
  tzset();
}

bool rtcOk() {
  if (!clockValid && time(nullptr) > 1700000000) clockValid = true;  // e.g. after NTP
  return clockValid;
}

time_t epochNow() { return time(nullptr); }

DateTime toLocal(time_t t) {
  struct tm l;
  localtime_r(&t, &l);
  DateTime d;
  d.year = l.tm_year + 1900; d.month = l.tm_mon + 1; d.day = l.tm_mday;
  d.hour = l.tm_hour; d.minute = l.tm_min; d.second = l.tm_sec;
  d.wday = l.tm_wday;
  return d;
}

time_t fromLocal(const DateTime& d) {
  struct tm l = {};
  l.tm_year = d.year - 1900; l.tm_mon = d.month - 1; l.tm_mday = d.day;
  l.tm_hour = d.hour; l.tm_min = d.minute; l.tm_sec = d.second;
  l.tm_isdst = -1;
  return mktime(&l);
}

DateTime now() { return toLocal(time(nullptr)); }

bool setNow(const DateTime& d) {
  time_t t = fromLocal(d);
  setSystemTime(t);
  return rtcWriteUtc(t);
}

void requestRtcWrite() { rtcWritePending = true; }

static void serviceRtcWrite() {
  if (!rtcWritePending) return;
  rtcWritePending = false;
  clockValid = true;
  rtcWriteUtc(time(nullptr));
}

String stamp() {
  DateTime d = now();
  char b[20];
  snprintf(b, sizeof(b), "%04u-%02u-%02u %02u:%02u", d.year, d.month, d.day, d.hour, d.minute);
  return String(b);
}

String clockHM() {
  DateTime d = now();
  char b[8];
  snprintf(b, sizeof(b), "%02u:%02u", d.hour, d.minute);
  return String(b);
}

// =====================================================================
// Power
// =====================================================================
static bool fuelPresent = false;
int batteryPercent() {
  if (!fuelPresent) return -1;
  uint8_t b[2];
  if (!i2cReadReg(Wire, I2C_ADDR_FUEL, 0x2C, b, 2)) return -1;  // StateOfCharge()
  int soc = b[0] | (b[1] << 8);
  return (soc >= 0 && soc <= 100) ? soc : -1;
}
bool usbPower() { return digitalRead(PIN_VBUS_DET) == HIGH; }

// SHT40 temperature / humidity (high precision measurement, command 0xFD).
static bool shtPresent = false;
bool readClimate(float& tempC, float& rh) {
  if (!shtPresent) return false;
  Wire.beginTransmission(I2C_ADDR_SHT40);
  Wire.write(0xFD);
  if (Wire.endTransmission() != 0) return false;
  delay(10);
  if (Wire.requestFrom((int)I2C_ADDR_SHT40, 6) != 6) return false;
  uint8_t b[6];
  for (int i = 0; i < 6; i++) b[i] = Wire.read();
  uint16_t rt = (b[0] << 8) | b[1], rr = (b[3] << 8) | b[4];
  tempC = -45.0f + 175.0f * rt / 65535.0f;
  rh = constrain(-6.0f + 125.0f * rr / 65535.0f, 0.0f, 100.0f);
  return true;
}

// Screen snapshots for overlays (sleep face, alarm). Each call returns its own
// PSRAM copy; restoreScreen() puts it back, refreshes and frees it.
void holdOrientation(bool on) { orientationHeld = on; }

void* saveScreen() {
  Panel_EPaper& p = static_cast<Panel_EPaper&>(display.panel());
  size_t n = p.frameBufferSize();
  uint8_t* c = (uint8_t*)ps_malloc(n + 1);
  if (!c) return nullptr;
  c[0] = flipped ? 1 : 0;
  memcpy(c + 1, p.frameBuffer(), n);
  return c;
}

void restoreScreen(void* snap) {
  if (!snap) return;
  uint8_t* c = (uint8_t*)snap;
  Panel_EPaper& p = static_cast<Panel_EPaper&>(display.panel());
  memcpy(p.frameBuffer(), c + 1, p.frameBufferSize());
  bool wasFlipped = c[0];
  free(c);
  if (wasFlipped != flipped) {  // orientation changed meanwhile: turn the copy over
    bool now = flipped;
    flipped = wasFlipped;
    applyFlip(now);
  } else {
    display.refresh();
    partials = 0;
  }
}

// =====================================================================
// Light sleep: RAM is kept, so every app resumes exactly where it was.
// The e-ink keeps showing the last screen at zero power.
// =====================================================================
// Light sleep until a button (or touch, or the timer) wakes us.
// Returns WAKE_TIMER, WAKE_BUTTON or WAKE_TOUCH.
uint8_t lightSleep(uint32_t ms, bool touchWake) {
  toneOff();
  LOG.flush();
  for (uint8_t b = 0; b < 3; b++) {
    detachInterrupt(BTN_PINS[b]);
    gpio_wakeup_enable((gpio_num_t)BTN_PINS[b], GPIO_INTR_LOW_LEVEL);
  }
  // GT911 pulses INT low on a touch; only use it if INT idles high right now.
  bool tw = touchWake && tChip == T_GT911 && digitalRead(PIN_TP_INT) == HIGH;
  if (tw) gpio_wakeup_enable((gpio_num_t)PIN_TP_INT, GPIO_INTR_LOW_LEVEL);
  esp_sleep_enable_gpio_wakeup();
  if (ms) esp_sleep_enable_timer_wakeup((uint64_t)ms * 1000ULL);
  gpio_hold_en((gpio_num_t)PIN_PWR_HOLD);
  gpio_hold_en((gpio_num_t)PIN_PWR_LOCK);
  esp_light_sleep_start();
  gpio_hold_dis((gpio_num_t)PIN_PWR_HOLD);
  gpio_hold_dis((gpio_num_t)PIN_PWR_LOCK);
  esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_TIMER);
  uint8_t why = WAKE_TIMER;
  if (esp_sleep_get_wakeup_causes() & (1UL << ESP_SLEEP_WAKEUP_GPIO)) {
    why = (tw && digitalRead(PIN_TP_INT) == LOW && digitalRead(PIN_BTN_OK) && digitalRead(PIN_BTN_UP) &&
           digitalRead(PIN_BTN_DOWN)) ? WAKE_TOUCH : WAKE_BUTTON;
  }
  if (tw) gpio_wakeup_disable((gpio_num_t)PIN_TP_INT);
  for (uint8_t b = 0; b < 3; b++) {
    gpio_wakeup_disable((gpio_num_t)BTN_PINS[b]);
    attachInterruptArg(BTN_PINS[b], btnIsr, (void*)(uintptr_t)b, CHANGE);
  }
  if (why != WAKE_TIMER) {
    // Swallow the wake-up press/touch so it does not trigger anything.
    uint32_t t0 = millis();
    while ((digitalRead(PIN_BTN_OK) == LOW || digitalRead(PIN_BTN_UP) == LOW ||
            digitalRead(PIN_BTN_DOWN) == LOW) && millis() - t0 < 3000) delay(5);
    int16_t x, y;
    while (touchRawRead(x, y) && millis() - t0 < 3000) delay(20);
    delay(30);
    rawTail = rawHead;
    for (uint8_t b = 0; b < 3; b++) { bs[b].down = false; bs[b].longFired = false; bs[b].upAt = millis(); }
    tDown = false;
    evTail = evHead;
    lastActivity = millis();
  }
  return why;
}

void sleepNow() { lightSleep(0, true); }

// =====================================================================
void begin() {
  // Keep the board powered.
  pinMode(PIN_PWR_HOLD, OUTPUT); digitalWrite(PIN_PWR_HOLD, HIGH);
  pinMode(PIN_PWR_LOCK, OUTPUT); digitalWrite(PIN_PWR_LOCK, HIGH);
  // Release the holds left on by Power off (deep sleep).
  gpio_hold_dis((gpio_num_t)PIN_PWR_HOLD);
  gpio_hold_dis((gpio_num_t)PIN_PWR_LOCK);
  gpio_deep_sleep_hold_dis();
  pinMode(PIN_CHG_EN, OUTPUT); digitalWrite(PIN_CHG_EN, LOW);  // allow charging
  pinMode(PIN_VBUS_DET, INPUT);

  LOG.begin(115200, SERIAL_8N1, 44, 43);
  delay(50);
#define BOOTLOG(m) do { LOG.println("[boot] " m); LOG.flush(); } while (0)
  BOOTLOG("hw begin");

  // Buttons
  for (uint8_t b = 0; b < 3; b++) {
    pinMode(BTN_PINS[b], INPUT_PULLUP);
    bs[b] = {false, 0, 0, false, 0};
    attachInterruptArg(BTN_PINS[b], btnIsr, (void*)(uintptr_t)b, CHANGE);
  }

  // SD slot power + detect before the panel probe
  pinMode(PIN_SD_EN, OUTPUT); digitalWrite(PIN_SD_EN, HIGH);
  pinMode(PIN_SD_DET, INPUT_PULLUP);
  pinMode(PIN_SD_CS, OUTPUT); digitalWrite(PIN_SD_CS, HIGH);

  BOOTLOG("display begin...");
  // Display
  bool ok = display.begin();
  if (!ok) ok = display.begin<Board_reTerminal_Sticky, Config_reTerminal_Sticky_SSD2677>();
  if (!ok) LOG.printf("display begin failed: %s\n", display.lastResult().message);
  BOOTLOG("display ok");
  display.fillScreen(TFT_WHITE);

  // SD uses the display's SPI host (do not end/begin that bus).
  Bus_SPI& bus = static_cast<Bus_SPI&>(display.panel().driver().bus());
  sdSpi = bus.spiInstance();
  gpio_set_pull_mode(GPIO_NUM_12, GPIO_PULLUP_ONLY);
  gpio_set_pull_mode(GPIO_NUM_13, GPIO_PULLUP_ONLY);
  gpio_set_pull_mode(GPIO_NUM_14, GPIO_PULLUP_ONLY);
  gpio_set_pull_mode(GPIO_NUM_8, GPIO_PULLUP_ONLY);

  BOOTLOG("i2c...");
  // Sensor bus
  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL, 100000);
  rtcPresent = i2cProbe(Wire, I2C_ADDR_RTC);
  fuelPresent = i2cProbe(Wire, I2C_ADDR_FUEL);
  shtPresent = i2cProbe(Wire, I2C_ADDR_SHT40);
  if (rtcPresent) {
    // Make sure the oscillator runs (clear STOP bit in control_status_1).
    Wire.beginTransmission(I2C_ADDR_RTC); Wire.write(0x00); Wire.write(0x00); Wire.endTransmission();
  }
  setTimezone(cfg.tz.c_str());
  time_t rt;
  if (rtcReadUtc(rt)) setSystemTime(rt);
  else { setSystemTime(1767225600); clockValid = false; }  // 2026-01-01 until set

  // The Sticky's board config sets the panel's rotation directly, so
  // display.getRotation() reports 0 even when the panel is really rotated.
  // Read the panel's own value, and sync the GFX layer to it.
  baseRot = display.panel().rotation();
  LOG.printf("[imu] gfx rotation=%u, panel rotation=%u\n", display.getRotation(), baseRot);
  display.setRotation(baseRot);
  imuBegin();
  LOG.printf("[imu] %s  base rotation=%u\n", imuOk ? "LSM6DS3 ok" : "not found", baseRot);
  BOOTLOG("touch...");
  touchBegin();
  if (tChip == T_GT911) {
    bool ok = gt911EnsureConfig();
    uint8_t id[11] = {0};
    i2cReadReg16(Wire1, tAddr, 0x8140, id, 11);
    LOG.printf("[touch] GT911 config %s, res=%ux%u\n", ok ? "ok" : "WRITE FAILED",
               id[6] | (id[7] << 8), id[8] | (id[9] << 8));
  }
  BOOTLOG("hw ready");

  xTaskCreatePinnedToCore(sidetoneTask, "sidetone", 2048, nullptr, 5, nullptr, 0);
  lastActivity = millis();
}

}  // namespace hw
