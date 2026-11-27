#include "alarms.h"
#include "hw.h"
#include "ui.h"
#include "store.h"

using namespace hw;
using ui::W; using ui::H;

namespace alarms {

static const char* PATH = DIR_ROOT "/alarms.txt";
static std::vector<Alarm> items;
static bool loaded = false;
static time_t lastChecked = 0;
struct Snooze { time_t when; String label; };
static std::vector<Snooze> snoozes;

std::vector<Alarm>& list() { if (!loaded) load(); return items; }

static String two(int v) { char b[4]; snprintf(b, sizeof(b), "%02d", v); return String(b); }

void load() {
  loaded = true;
  items.clear();
  std::vector<String> lines;
  store::readLines(PATH, lines);
  for (auto& l : lines) {
    if (!l.length() || l[0] == '#') continue;
    String f[5];
    int start = 0;
    for (int i = 0; i < 5; i++) {
      int bar = i < 4 ? l.indexOf('|', start) : -1;
      f[i] = bar < 0 ? l.substring(start) : l.substring(start, bar);
      start = bar < 0 ? l.length() : bar + 1;
    }
    Alarm a;
    a.on = f[0] == "on";
    a.hour = constrain(f[1].substring(0, 2).toInt(), 0, 23);
    a.minute = constrain(f[1].substring(3, 5).toInt(), 0, 59);
    if (f[2] == "once") a.days = 0;
    else { a.days = 0; for (int d = 0; d < 7 && d < (int)f[2].length(); d++) if (f[2][d] != '-') a.days |= 1 << d; }
    a.date = f[3];
    a.label = f[4].length() ? f[4] : String("Alarm");
    items.push_back(a);
  }
}

void save() {
  String s = "# on|HH:MM|days (Sun..Sat, '-' = off) or once|YYYY-MM-DD|label\n";
  const char* L = "SMTWTFS";
  for (auto& a : items) {
    String d;
    if (a.days == 0) d = "once";
    else for (int i = 0; i < 7; i++) d += (a.days & (1 << i)) ? L[i] : '-';
    String lab = a.label; lab.replace("|", "/"); lab.replace("\n", " ");
    s += String(a.on ? "on" : "off") + "|" + two(a.hour) + ":" + two(a.minute) + "|" + d + "|" + a.date + "|" + lab + "\n";
  }
  store::writeText(PATH, s);
}

time_t nextFire(const Alarm& a, time_t after) {
  if (!a.on) return 0;
  if (a.days == 0) {
    if (a.date.length() < 10) return 0;
    DateTime d;
    d.year = a.date.substring(0, 4).toInt(); d.month = a.date.substring(5, 7).toInt(); d.day = a.date.substring(8, 10).toInt();
    d.hour = a.hour; d.minute = a.minute; d.second = 0;
    time_t t = fromLocal(d);
    return t > after ? t : 0;
  }
  DateTime base = toLocal(after);
  for (int k = 0; k < 8; k++) {
    DateTime d = base;
    d.hour = a.hour; d.minute = a.minute; d.second = 0;
    time_t t = fromLocal(d) + (time_t)k * 86400;
    // re-normalise for DST changes
    DateTime chk = toLocal(t);
    if (chk.hour != a.hour) { d = chk; d.hour = a.hour; d.minute = a.minute; t = fromLocal(d); chk = toLocal(t); }
    if (t > after && (a.days & (1 << chk.wday))) return t;
  }
  return 0;
}

time_t nextAny(time_t after, String* label) {
  time_t best = 0;
  for (auto& a : list()) {
    time_t t = nextFire(a, after);
    if (t && (!best || t < best)) { best = t; if (label) *label = a.label; }
  }
  for (auto& s : snoozes) if (s.when > after && (!best || s.when < best)) { best = s.when; if (label) *label = s.label + " (snoozed)"; }
  return best;
}

void addOnce(time_t when, const String& label) {
  DateTime d = toLocal(when);
  Alarm a;
  a.on = true; a.days = 0;
  a.hour = d.hour; a.minute = d.minute;
  a.date = String(d.year) + "-" + two(d.month) + "-" + two(d.day);
  a.label = label;
  list().push_back(a);
  save();
}

String describe(const Alarm& a) {
  String s = two(a.hour) + ":" + two(a.minute) + "  ";
  if (a.days == 0) s += a.date.substring(5);
  else if (a.days == 0x7F) s += "Daily";
  else if (a.days == 0x3E) s += "Mon-Fri";
  else if (a.days == 0x41) s += "Weekends";
  else { const char* n[] = {"Su", "Mo", "Tu", "We", "Th", "Fr", "Sa"}; for (int i = 0; i < 7; i++) if (a.days & (1 << i)) s += n[i]; }
  s += "  " + a.label;
  if (!a.on) s += "  (off)";
  return s;
}

// ------------------------------------------------------------------ ringing
static void ring(const String& label, time_t when) {
  holdOrientation(true);
  void* snap = saveScreen();
  DateTime d = toLocal(when);
  ui::clear();
  display.fillRect(0, 0, W, 60, TFT_BLACK);
  ui::textCentered("ALARM", W / 2, 12, 4, true);
  ui::textCentered(two(d.hour) + ":" + two(d.minute), W / 2, 90, 10);
  ui::textCentered(ui::fit(label, W - 40, 4), W / 2, 260, 4);
  ui::textCentered("OK or tap: stop        UP / DOWN: snooze 9 min", W / 2, 400, 2);
  show(R_FULL);
  flushInput();
  bool snooze = false;
  uint32_t t0 = millis();
  bool done = false;
  while (!done && millis() - t0 < 5UL * 60 * 1000) {
    for (int i = 0; i < 3 && !done; i++) {
      toneOn(2400);
      uint32_t b = millis();
      while (millis() - b < 120) { Event e; if (poll(e)) { if (e.type == EV_PRESS || e.type == EV_TAP || e.type == EV_LONG) { done = true; snooze = e.btn == BTN_UP || e.btn == BTN_DOWN; } } delay(2); }
      toneOff();
      b = millis();
      while (!done && millis() - b < 100) { Event e; if (poll(e)) { if (e.type == EV_PRESS || e.type == EV_TAP || e.type == EV_LONG) { done = true; snooze = e.btn == BTN_UP || e.btn == BTN_DOWN; } } delay(2); }
    }
    uint32_t b = millis();
    while (!done && millis() - b < 700) { Event e; if (poll(e)) { if (e.type == EV_PRESS || e.type == EV_TAP || e.type == EV_LONG) { done = true; snooze = e.btn == BTN_UP || e.btn == BTN_DOWN; } } delay(5); }
  }
  toneOff();
  if (snooze) snoozes.push_back({epochNow() + 9 * 60, label});
  flushInput();
  restoreScreen(snap);
  holdOrientation(false);
}

void begin() { load(); lastChecked = epochNow(); }

void tick() {
  if (!rtcOk()) return;
  time_t now = epochNow();
  if (!lastChecked || now < lastChecked || now - lastChecked > 6 * 3600) { lastChecked = now; return; }
  if (sdMounted()) return;  // e.g. recording: ring once the SD card is free
  for (size_t i = 0; i < snoozes.size(); i++) {
    if (snoozes[i].when > lastChecked && snoozes[i].when <= now) {
      Snooze s = snoozes[i];
      snoozes.erase(snoozes.begin() + i);
      lastChecked = now;
      ring(s.label, s.when);
      return;
    }
  }
  for (auto& a : list()) {
    time_t t = nextFire(a, lastChecked);
    if (t && t <= now) {
      lastChecked = now;
      String label = a.label;
      if (a.days == 0) { a.on = false; save(); }
      ring(label, t);
      return;
    }
  }
  lastChecked = now;
}

}  // namespace alarms

// ------------------------------------------------------------------ app
using namespace alarms;

static int pickRepeat(uint8_t& days) {
  int r = ui::menu("Repeat", {"Once", "Every day", "Weekdays (Mon-Fri)", "Weekends", "Pick days..."});
  if (r < 0) return -1;
  const uint8_t presets[] = {0, 0x7F, 0x3E, 0x41};
  if (r < 4) { days = presets[r]; return r; }
  uint8_t m = days ? days : 0x3E;
  const char* names[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
  int sel = 1;
  for (;;) {
    std::vector<String> it;
    for (int i = 0; i < 7; i++) it.push_back(String((m & (1 << i)) ? "[x] " : "[ ] ") + names[i]);
    it.push_back("Done");
    sel = ui::menu("Pick days", it, sel);
    if (sel < 0 || sel == 7) break;
    m ^= 1 << sel;
  }
  if (!m) m = 0x7F;
  days = m;
  return 4;
}

static void setOnceDate(Alarm& a) {
  // the next time this clock time comes round
  time_t now = epochNow();
  DateTime d = toLocal(now);
  d.hour = a.hour; d.minute = a.minute; d.second = 0;
  time_t t = fromLocal(d);
  if (t <= now) t += 86400;
  DateTime n = toLocal(t);
  char b[12];
  snprintf(b, sizeof(b), "%04u-%02u-%02u", n.year, n.month, n.day);
  a.date = b;
}

static bool editTime(Alarm& a) {
  int h = a.hour, m = a.minute;
  if (!ui::pickNumber("Alarm hour (24 h)", h, 0, 23, 1, "hour")) return false;
  if (!ui::pickNumber("Alarm minute", m, 0, 59, 1, "minute")) return false;
  a.hour = h; a.minute = m;
  if (a.days == 0) setOnceDate(a);
  return true;
}

void appAlarms() {
  if (!sdPresent()) { ui::message("Alarms", "Alarms are saved on the microSD card. Insert a card first."); return; }
  if (!rtcOk()) ui::message("Alarms", "The clock is not set yet. Set it in Settings (or connect WiFi) so alarms ring on time.", 3000);
  int sel = 0;
  for (;;) {
    auto& L = list();
    std::vector<String> it = {"+ New alarm"};
    for (auto& a : L) it.push_back(describe(a));
    String nl;
    time_t nx = nextAny(epochNow(), &nl);
    String title = "Alarms";
    if (nx) { DateTime d = toLocal(nx); title += "  (next " + two(d.hour) + ":" + two(d.minute) + ")"; }
    sel = ui::menu(title.c_str(), it, sel);
    if (sel < 0) return;
    if (sel == 0) {
      Alarm a;
      DateTime n = now();
      a.hour = n.hour; a.minute = (n.minute / 5) * 5;
      if (!editTime(a)) continue;
      if (pickRepeat(a.days) < 0) continue;
      if (a.days == 0) setOnceDate(a);
      ui::editText("Alarm label", a.label, 40);
      if (!a.label.length()) a.label = "Alarm";
      L.push_back(a);
      save();
      sel = L.size();
      continue;
    }
    Alarm& a = L[sel - 1];
    int act = ui::menu(describe(a).c_str(), {a.on ? "Turn off" : "Turn on", "Change time", "Change repeat", "Change label", "Delete"});
    if (act == 0) { a.on = !a.on; if (a.on && a.days == 0) setOnceDate(a); }
    else if (act == 1) editTime(a);
    else if (act == 2) { pickRepeat(a.days); if (a.days == 0) setOnceDate(a); }
    else if (act == 3) ui::editText("Alarm label", a.label, 40);
    else if (act == 4) { if (ui::confirm("Delete alarm?", describe(a))) { L.erase(L.begin() + sel - 1); sel = 0; } }
    if (act >= 0) save();
  }
}
