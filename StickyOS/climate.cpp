#include "climate.h"
#include "hw.h"
#include "ui.h"
#include "store.h"
#include "settings.h"
#include <FS.h>
#include <SD.h>

using namespace hw;
using ui::W; using ui::H;

namespace climate {

static const char* PATH = DIR_ROOT "/climate.csv";
static constexpr size_t KEEP = 48 * 6;  // 48 h of 10-minute samples
static std::vector<Sample> hist;
static long lastSlot = -1;

const std::vector<Sample>& history() { return hist; }

bool current(float& t, float& rh) { return readClimate(t, rh); }

String fmtTemp(float c, bool unit) {
  float v = cfg.useF ? c * 9.0f / 5.0f + 32.0f : c;
  return String(v, 1) + (unit ? (cfg.useF ? " F" : " C") : "");
}

void begin() {
  hist.clear();
  if (!sdMount()) return;
  File f = SD.open(PATH, FILE_READ);
  if (f) {
    size_t sz = f.size();
    if (sz > KEEP * 48) { f.seek(sz - KEEP * 48); f.readStringUntil('\n'); }
    while (f.available()) {
      String l = f.readStringUntil('\n');
      int c1 = l.indexOf(','), c2 = l.indexOf(',', c1 + 1), c3 = l.indexOf(',', c2 + 1);
      if (c1 < 0 || c2 < 0 || c3 < 0) continue;
      Sample s;
      s.t = (time_t)l.substring(c1 + 1, c2).toInt();
      s.t10 = (int16_t)(l.substring(c2 + 1, c3).toFloat() * 10);
      s.rh = (uint8_t)l.substring(c3 + 1).toInt();
      if (s.t > 1700000000) hist.push_back(s);
    }
    f.close();
    while (hist.size() > KEEP) hist.erase(hist.begin());
  }
  sdUnmount();
}

void tick() {
  if (!rtcOk()) return;
  time_t now = epochNow();
  long slot = now / 600;
  if (slot == lastSlot) return;
  if (lastSlot == -1 && !hist.empty() && hist.back().t / 600 == slot) { lastSlot = slot; return; }
  float t, rh;
  if (!readClimate(t, rh)) return;
  if (sdMounted()) return;  // try again next second once the card is free
  lastSlot = slot;
  Sample s{now, (int16_t)lroundf(t * 10), (uint8_t)lroundf(rh)};
  hist.push_back(s);
  while (hist.size() > KEEP) hist.erase(hist.begin());
  if (sdPresent()) {
    if (!store::exists(PATH)) store::writeText(PATH, "local_time,unix_time,temp_c,humidity_pct\n");
    store::appendText(PATH, stamp() + "," + String((long)now) + "," + String(t, 1) + "," + String((int)lroundf(rh)) + "\n");
  }
}

}  // namespace climate

// ------------------------------------------------------------------ app
using namespace climate;

static void drawGraph(int x, int y, int w, int h, time_t from, time_t to, bool temp) {
  display.drawRect(x, y, w, h, TFT_BLACK);
  const auto& hs = history();
  float lo = 1e9, hi = -1e9;
  for (auto& s : hs) {
    if (s.t < from) continue;
    float v = temp ? (cfg.useF ? s.t10 / 10.0f * 9 / 5 + 32 : s.t10 / 10.0f) : s.rh;
    lo = min(lo, v); hi = max(hi, v);
  }
  if (lo > hi) { ui::textCentered("No readings yet - one is logged every 10 minutes", x + w / 2, y + h / 2 - 11, 2); return; }
  if (hi - lo < (temp ? 2.0f : 5.0f)) { float m = (hi + lo) / 2; float span = temp ? 1.0f : 2.5f; lo = m - span; hi = m + span; }
  // axis labels
  ui::textRight(String(hi, temp ? 1 : 0), x - 6, y - 4, 2);
  ui::textRight(String(lo, temp ? 1 : 0), x - 6, y + h - 18, 2);
  // hour ticks every 6 h
  for (time_t t = (from / 21600 + 1) * 21600; t < to; t += 21600) {
    int px = x + (int)((t - from) * (w - 1) / (to - from));
    for (int yy = y + 1; yy < y + h - 1; yy += 6) display.drawPixel(px, yy, TFT_BLACK);
    DateTime d = toLocal(t);
    char b[6]; snprintf(b, sizeof(b), "%02u:00", d.hour);
    ui::textCentered(b, px, y + h + 2, 2);
  }
  int px0 = -1, py0 = -1;
  time_t prevT = 0;
  for (auto& s : hs) {
    if (s.t < from) continue;
    float v = temp ? (cfg.useF ? s.t10 / 10.0f * 9 / 5 + 32 : s.t10 / 10.0f) : s.rh;
    int px = x + (int)((s.t - from) * (w - 1) / (to - from));
    int py = y + h - 2 - (int)((v - lo) * (h - 4) / (hi - lo));
    if (px0 >= 0 && s.t - prevT < 1800) { display.drawLine(px0, py0, px, py, TFT_BLACK); display.drawLine(px0, py0 + 1, px, py + 1, TFT_BLACK); }
    else display.fillCircle(px, py, 1, TFT_BLACK);
    px0 = px; py0 = py; prevT = s.t;
  }
}

void appClimate() {
  int hours = 24;
  bool full = true;
  uint32_t lastDraw = 0;
  for (;;) {
    if (full || millis() - lastDraw > 30000) {
      float t = 0, rh = 0;
      bool ok = current(t, rh);
      if (full) { ui::clear(); ui::header("Climate"); ui::footer("UP/DN: 24 h / 48 h   hold OK back"); }
      display.fillRect(0, ui::HEADER + 1, W, H - ui::HEADER - ui::FOOTER - 2, TFT_WHITE);
      if (ok) {
        ui::text(fmtTemp(t), 30, 56, 5);
        ui::text(String((int)lroundf(rh)) + "% RH", 330, 56, 5);
      } else ui::text("Sensor not found", 30, 60, 4);
      // min / max over the window
      time_t to = epochNow(), from = to - hours * 3600;
      float lo = 1e9, hi = -1e9; int rlo = 101, rhi = -1;
      for (auto& s : history()) if (s.t >= from) { lo = min(lo, s.t10 / 10.0f); hi = max(hi, s.t10 / 10.0f); rlo = min(rlo, (int)s.rh); rhi = max(rhi, (int)s.rh); }
      if (rhi >= 0) ui::text(String(hours) + " h: " + fmtTemp(lo, false) + " to " + fmtTemp(hi) + "   " + String(rlo) + " to " + String(rhi) + "% RH", 30, 118, 2);
      ui::text("Temperature", 90, 146, 2);
      drawGraph(90, 168, W - 120, 105, from, to, true);
      ui::text("Humidity", 90, 300, 2);
      drawGraph(90, 322, W - 120, 95, from, to, false);
      if (full) show(R_FAST); else showRegion(0, ui::HEADER, W, H - ui::HEADER - ui::FOOTER);
      full = false;
      lastDraw = millis();
    }
    Event e = wait(1000);
    if ((e.type == EV_LONG && e.btn == BTN_OK) || (e.type == EV_TAP && e.y < ui::HEADER)) { flushInput(); return; }
    if ((e.type == EV_PRESS && (e.btn == BTN_UP || e.btn == BTN_DOWN)) || e.type == EV_TAP) { hours = hours == 24 ? 48 : 24; lastDraw = 0; }
  }
}
