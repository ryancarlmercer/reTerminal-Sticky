// Multi-stage timer + stopwatch with laps, presets and buzzer alerts.
#include "apps.h"
#include "ui.h"
#include "store.h"
#include "settings.h"

using namespace hw;
using ui::W; using ui::H;

static const char* PRESET_PATH = DIR_ROOT "/timers.txt";
static const char* LAPS_PATH = DIR_ROOT "/laps.txt";

struct Stage { String name; uint32_t secs; };
struct Preset { String name; std::vector<Stage> stages; int repeats = 1; };

static const char* DEFAULT_PRESETS =
    "# Timer presets. One per line:\n"
    "#   Name | Stage:duration, Stage:duration, ... | repeats\n"
    "# Durations: 90  90s  5m  1h30m  2:30\n"
    "Pomodoro | Focus:25m, Break:5m | 4\n"
    "Tea | Steep:3m | 1\n"
    "HIIT 40/20 | Work:40s, Rest:20s | 8\n"
    "Boiled egg | Boil:7m | 1\n"
    "Plank | Hold:1m, Rest:30s | 3\n"
    "Bread rise | Rise:1h, Shape:10m, Proof:45m | 1\n";

static String fmtTime(uint32_t s, bool forceHours = false) {
  char b[16];
  if (s >= 3600 || forceHours) snprintf(b, sizeof(b), "%lu:%02lu:%02lu", (unsigned long)(s / 3600), (unsigned long)(s / 60 % 60), (unsigned long)(s % 60));
  else snprintf(b, sizeof(b), "%02lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
  return String(b);
}

static String fmtMs(uint32_t ms) {
  char b[20];
  uint32_t s = ms / 1000;
  if (s >= 3600) snprintf(b, sizeof(b), "%lu:%02lu:%02lu.%02lu", (unsigned long)(s / 3600), (unsigned long)(s / 60 % 60), (unsigned long)(s % 60), (unsigned long)(ms % 1000 / 10));
  else snprintf(b, sizeof(b), "%02lu:%02lu.%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60), (unsigned long)(ms % 1000 / 10));
  return String(b);
}

static long parseDur(String s) {
  s.trim(); s.toLowerCase();
  long total = 0, num = 0;
  for (unsigned i = 0; i < s.length(); i++) {
    char c = s[i];
    if (isdigit(c)) num = num * 10 + (c - '0');
    else if (c == 'h') { total += num * 3600; num = 0; }
    else if (c == 'm') { total += num * 60; num = 0; }
    else if (c == 's') { total += num; num = 0; }
    else if (c == ':') { total = (total + num) * 60; num = 0; }
  }
  return total + num;
}

static String durToText(uint32_t s) {
  String r;
  if (s >= 3600) { r += String(s / 3600) + "h"; s %= 3600; }
  if (s >= 60) { r += String(s / 60) + "m"; s %= 60; }
  if (s || !r.length()) r += String(s) + "s";
  return r;
}

static bool parsePreset(const String& line, Preset& p) {
  String l = line; l.trim();
  if (!l.length() || l[0] == '#') return false;
  int a = l.indexOf('|');
  if (a < 0) return false;
  int b = l.indexOf('|', a + 1);
  p.name = l.substring(0, a); p.name.trim();
  String st = b > 0 ? l.substring(a + 1, b) : l.substring(a + 1);
  p.repeats = b > 0 ? max(1L, l.substring(b + 1).toInt()) : 1;
  p.stages.clear();
  int start = 0;
  while (start < (int)st.length()) {
    int comma = st.indexOf(',', start);
    if (comma < 0) comma = st.length();
    String part = st.substring(start, comma); part.trim();
    int colon = part.indexOf(':');
    Stage s;
    if (colon > 0 && !isdigit(part[0])) { s.name = part.substring(0, colon); s.name.trim(); s.secs = parseDur(part.substring(colon + 1)); }
    else { s.name = "Stage " + String(p.stages.size() + 1); s.secs = parseDur(part); }
    if (s.secs > 0) p.stages.push_back(s);
    start = comma + 1;
  }
  return p.name.length() && !p.stages.empty();
}

static String presetToLine(const Preset& p) {
  String s = p.name + " | ";
  for (size_t i = 0; i < p.stages.size(); i++) {
    if (i) s += ", ";
    s += p.stages[i].name + ":" + durToText(p.stages[i].secs);
  }
  return s + " | " + String(p.repeats);
}

static void loadPresets(std::vector<Preset>& out, std::vector<String>& rawLines) {
  out.clear();
  if (!store::readLines(PRESET_PATH, rawLines)) {
    store::writeText(PRESET_PATH, DEFAULT_PRESETS);
    store::readLines(PRESET_PATH, rawLines);
    if (rawLines.empty()) {  // no SD: use defaults from memory
      String d = DEFAULT_PRESETS;
      int st = 0;
      while (st < (int)d.length()) { int nl = d.indexOf('\n', st); rawLines.push_back(d.substring(st, nl)); st = nl + 1; }
    }
  }
  for (auto& l : rawLines) { Preset p; if (parsePreset(l, p)) out.push_back(p); }
}

// ------------------------------------------------------------------ alerts
static bool waitAnyKey(uint32_t ms) {
  uint32_t t0 = millis();
  Event e;
  while (millis() - t0 < ms) {
    if (poll(e) && (e.type == EV_PRESS || e.type == EV_LONG || e.type == EV_TAP)) return true;
    delay(5);
  }
  return false;
}

static void alertStage() {
  for (int i = 0; i < 3; i++) { beep(1800, 140); delay(90); }
}

static void alertFinal() {
  uint32_t t0 = millis();
  while (millis() - t0 < 60000) {
    for (int i = 0; i < 4; i++) {
      beep(2200, 120);
      if (waitAnyKey(80)) { flushInput(); return; }
    }
    if (waitAnyKey(700)) { flushInput(); return; }
  }
}

// ------------------------------------------------------------------ run timer
static void runPreset(const Preset& p) {
  const int nStages = p.stages.size();
  uint32_t totalAll = 0;
  for (auto& s : p.stages) totalAll += s.secs;
  totalAll *= p.repeats;

  int stage = 0, round = 0;
  uint32_t stageLen = p.stages[0].secs * 1000UL;
  uint32_t stageStart = millis();
  uint32_t pausedAt = 0;
  bool paused = false;
  int lastShown = -1;
  int lastTick = -1;
  keepAwake(true);
  setGhostLimit(150);

  auto remainingMs = [&]() -> uint32_t {
    uint32_t el = (paused ? pausedAt : millis()) - stageStart;
    return el >= stageLen ? 0 : stageLen - el;
  };

  auto drawFull = [&]() {
    ui::clear(); ui::header(p.name.c_str());
    ui::footer("OK pause   DN skip   UP +1 min   hold OK stop");
  };

  auto drawDynamic = [&]() {
    uint32_t rem = (remainingMs() + 999) / 1000;
    display.fillRect(0, ui::HEADER + 1, W, H - ui::HEADER - ui::FOOTER - 2, TFT_WHITE);
    const Stage& s = p.stages[stage];
    ui::textCentered(ui::fit(s.name, W - 40, 4), W / 2, 54, 4);
    String info = "Stage " + String(stage + 1) + " of " + String(nStages);
    if (p.repeats > 1) info += "    Round " + String(round + 1) + " of " + String(p.repeats);
    ui::textCentered(info, W / 2, 100, 2);
    ui::textCentered(fmtTime(rem), W / 2, 128, 12);
    // progress bar
    int bx = 60, by = 290, bw = W - 120, bh = 24;
    display.drawRect(bx, by, bw, bh, TFT_BLACK);
    uint32_t done = stageLen ? (uint32_t)((uint64_t)(stageLen - remainingMs()) * (bw - 4) / stageLen) : 0;
    display.fillRect(bx + 2, by + 2, done, bh - 4, TFT_BLACK);
    // next
    int ns = stage + 1, nr = round;
    if (ns >= nStages) { ns = 0; nr++; }
    String next = nr >= p.repeats ? String("Next: finish") : "Next: " + p.stages[ns].name + "  " + fmtTime(p.stages[ns].secs);
    ui::textCentered(ui::fit(next, W - 40, 3), W / 2, 326, 3);
    // overall remaining
    uint32_t left = rem;
    for (int r = round, st = stage + 1; r < p.repeats; r++, st = 0)
      for (int k = st; k < nStages; k++) left += p.stages[k].secs;
    ui::textCentered("Total left " + fmtTime(left) + " of " + fmtTime(totalAll), W / 2, 364, 2);
    if (paused) {
      display.fillRoundRect(W / 2 - 110, 396, 220, 44, 8, TFT_BLACK);
      ui::textCentered("PAUSED", W / 2, 403, 3, true);
    }
  };

  drawFull(); drawDynamic(); show(R_FULL);

  for (;;) {
    Event e;
    while (poll(e)) {
      if (e.type == EV_PRESS && e.btn == BTN_OK) {
        if (paused) { stageStart += millis() - pausedAt; paused = false; }
        else { pausedAt = millis(); paused = true; }
        lastShown = -1;
      } else if ((e.type == EV_LONG && e.btn == BTN_OK) || (e.type == EV_TAP && e.y < ui::HEADER)) {
        flushInput();
        bool wasPaused = paused;
        if (!paused) { pausedAt = millis(); paused = true; }
        if (ui::confirm("Stop timer?", "Stop " + p.name + "?")) { keepAwake(false); setGhostLimit(40); return; }
        if (!wasPaused) { stageStart += millis() - pausedAt; paused = false; }
        drawFull(); lastShown = -1;
      } else if (e.type == EV_PRESS && e.btn == BTN_DOWN) {
        stageLen = (paused ? pausedAt : millis()) - stageStart;  // forces stage end
      } else if ((e.type == EV_PRESS || e.type == EV_REPEAT) && e.btn == BTN_UP) {
        stageLen += 60000; lastShown = -1;
      } else if (e.type == EV_TAP) {  // tap anywhere else = pause / resume
        if (paused) { stageStart += millis() - pausedAt; paused = false; }
        else { pausedAt = millis(); paused = true; }
        lastShown = -1;
      }
    }

    uint32_t rem = remainingMs();
    if (rem == 0 && !paused) {
      // stage finished
      stage++;
      if (stage >= nStages) { stage = 0; round++; }
      if (round >= p.repeats) {
        ui::clear(); ui::header(p.name.c_str()); ui::footer("Press any button");
        ui::textCentered("DONE!", W / 2, 150, 10);
        ui::textCentered(p.name + " finished at " + clockHM(), W / 2, 280, 3);
        show(R_FULL);
        alertFinal();
        keepAwake(false); setGhostLimit(40);
        return;
      }
      alertStage();
      stageLen = p.stages[stage].secs * 1000UL;
      stageStart = millis();
      lastShown = -1;
      lastTick = -1;
      continue;
    }

    int secs = (rem + 999) / 1000;
    if (!paused && secs <= 3 && secs >= 1 && secs != lastTick) { lastTick = secs; beep(1200, 50); }
    if (secs != lastShown) {
      lastShown = secs;
      drawDynamic();
      showRegion(0, ui::HEADER, W, H - ui::HEADER - ui::FOOTER);
    }
    runTick();
    delay(10);
  }
}

// ------------------------------------------------------------------ stopwatch
static void runStopwatch() {
  bool running = false;
  uint32_t startT = 0, accum = 0;
  std::vector<uint32_t> laps;  // cumulative times
  int lastShown = -1;
  setGhostLimit(150);

  auto elapsed = [&](uint32_t at) -> uint32_t { return accum + (running ? at - startT : 0); };

  auto draw = [&]() {
    display.fillRect(0, ui::HEADER + 1, W, H - ui::HEADER - ui::FOOTER - 2, TFT_WHITE);
    uint32_t el = elapsed(millis());
    String big = running ? fmtTime(el / 1000, el >= 3600000) : fmtMs(el);
    ui::textCentered(big, W / 2, 56, running ? 11 : 8);
    ui::textCentered(running ? "running" : (el ? "stopped" : "ready"), W / 2, running ? 210 : 140, 2);
    // lap table (most recent first)
    if (!laps.empty()) {
      int y = running ? 240 : 175;
      const int cLap = 90, cLapT = 330, cTot = 600;
      ui::text("Lap", cLap - 30, y, 2); ui::text("Lap time", cLapT - 60, y, 2); ui::text("Total", cTot - 30, y, 2);
      y += 26;
      display.drawFastHLine(50, y - 3, W - 100, TFT_BLACK);
      uint32_t best = UINT32_MAX; int bestIdx = -1;
      for (size_t i = 0; i < laps.size(); i++) { uint32_t lt = laps[i] - (i ? laps[i - 1] : 0); if (lt < best) { best = lt; bestIdx = i; } }
      int maxRows = (H - ui::FOOTER - y) / 30;
      for (int i = laps.size() - 1, shown = 0; i >= 0 && shown < maxRows; i--, shown++) {
        uint32_t lt = laps[i] - (i ? laps[i - 1] : 0);
        ui::textRight(String(i + 1), cLap, y, 3);
        ui::textRight(fmtMs(lt), cLapT + 60, y, 3);
        ui::textRight(fmtMs(laps[i]), cTot + 90, y, 3);
        if (i == bestIdx && laps.size() > 1) ui::text("best", cTot + 105, y + 4, 2);
        y += 30;
      }
    }
  };

  ui::clear(); ui::header("Stopwatch");
  ui::footer("OK start/stop  DN lap/reset  UP save laps  hold OK exit");
  draw(); show(R_FAST);
  for (;;) {
    Event e;
    bool changed = false;
    while (poll(e)) {
      if (e.type == EV_PRESS && e.btn == BTN_OK) {
        // e.t is the exact moment the button went down
        if (running) { accum += e.t - startT; running = false; keepAwake(false); }
        else { startT = e.t; running = true; keepAwake(true); }
        changed = true;
      } else if (e.type == EV_PRESS && e.btn == BTN_DOWN) {
        if (running) { laps.push_back(elapsed(e.t)); beep(2000, 25); }
        else { accum = 0; laps.clear(); }
        changed = true;
      } else if (e.type == EV_PRESS && e.btn == BTN_UP) {
        if (!laps.empty() || accum) {
          String s = "== " + stamp() + "  total " + fmtMs(elapsed(millis())) + "\n";
          for (size_t i = 0; i < laps.size(); i++)
            s += "lap " + String(i + 1) + "  " + fmtMs(laps[i] - (i ? laps[i - 1] : 0)) + "  " + fmtMs(laps[i]) + "\n";
          bool ok = store::appendText(LAPS_PATH, s);
          ui::message("Stopwatch", ok ? "Saved to /sticky/laps.txt" : "Could not save (no SD card?)", 1500);
          ui::clear(); ui::header("Stopwatch");
          ui::footer("OK start/stop  DN lap/reset  UP save laps  hold OK exit");
          changed = true;
        }
      } else if ((e.type == EV_LONG && e.btn == BTN_OK) || (e.type == EV_TAP && e.y < ui::HEADER)) {
        if (!running || ui::confirm("Exit?", "Stopwatch is running. Exit and discard?")) {
          keepAwake(false); setGhostLimit(40); flushInput(); return;
        }
        ui::clear(); ui::header("Stopwatch");
        ui::footer("OK start/stop  DN lap/reset  UP save laps  hold OK exit");
        changed = true;
      }
    }
    int secs = elapsed(millis()) / 1000;
    if (changed || (running && secs != lastShown)) {
      lastShown = secs;
      draw();
      showRegion(0, ui::HEADER, W, H - ui::HEADER - ui::FOOTER);
    }
    runTick();
    delay(5);
  }
}

// ------------------------------------------------------------------ editors
static bool pickDuration(const char* title, uint32_t& secs) {
  int m = secs / 60, s = secs % 60;
  if (!ui::pickNumber((String(title) + ": minutes").c_str(), m, 0, 600, 1, "minutes")) return false;
  if (!ui::pickNumber((String(title) + ": seconds").c_str(), s, 0, 59, 5, "seconds")) return false;
  secs = m * 60 + s;
  return secs > 0;
}

static void newPreset(std::vector<String>& raw) {
  Preset p;
  if (!ui::editText("Preset name", p.name, 30) || !p.name.length()) return;
  p.name.replace("|", "/");
  for (;;) {
    Stage s;
    s.name = "Stage " + String(p.stages.size() + 1);
    if (!ui::editText("Stage name", s.name, 20)) break;
    s.name.replace("|", "/"); s.name.replace(",", " "); s.name.replace(":", " ");
    s.secs = 60;
    if (!pickDuration(s.name.c_str(), s.secs)) break;
    p.stages.push_back(s);
    if (!ui::confirm(p.name.c_str(), "Add another stage?")) break;
  }
  if (p.stages.empty()) return;
  int r = 1;
  ui::pickNumber("Repeat how many times?", r, 1, 99, 1, "rounds");
  p.repeats = r;
  raw.push_back(presetToLine(p));
  if (!store::writeLines(PRESET_PATH, raw)) ui::message("Timer", "Could not save preset (no SD card?)");
}

void appTimer() {
  int sel = 0;
  for (;;) {
    std::vector<Preset> presets;
    std::vector<String> raw;
    loadPresets(presets, raw);
    std::vector<String> items = {"Stopwatch", "Quick timer"};
    for (auto& p : presets) {
      uint32_t t = 0; for (auto& s : p.stages) t += s.secs;
      items.push_back(p.name + "  (" + fmtTime(t * p.repeats) + ")");
    }
    items.push_back("+ New preset");
    sel = ui::menu("Timer & Stopwatch", items, sel);
    if (sel < 0) return;
    if (sel == 0) runStopwatch();
    else if (sel == 1) {
      static uint32_t last = 300;
      if (pickDuration("Quick timer", last)) {
        Preset p; p.name = "Timer " + fmtTime(last); p.stages.push_back({"Countdown", last});
        runPreset(p);
      }
    } else if (sel == (int)items.size() - 1) newPreset(raw);
    else {
      Preset& p = presets[sel - 2];
      String detail;
      for (auto& s : p.stages) detail += s.name + " " + fmtTime(s.secs) + "\n";
      if (p.repeats > 1) detail += "x " + String(p.repeats) + " rounds";
      int a = ui::menu(p.name.c_str(), {"Start", "View stages", "Delete preset"});
      if (a == 0) runPreset(p);
      else if (a == 1) ui::viewText(p.name.c_str(), detail);
      else if (a == 2 && ui::confirm("Delete?", "Delete preset " + p.name + "?")) {
        // remove the matching raw line
        int count = -1;
        for (size_t i = 0; i < raw.size(); i++) {
          Preset tmp;
          if (parsePreset(raw[i], tmp) && ++count == sel - 2) { raw.erase(raw.begin() + i); break; }
        }
        store::writeLines(PRESET_PATH, raw);
        sel = 0;
      }
    }
  }
}
