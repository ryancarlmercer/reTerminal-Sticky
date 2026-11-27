// Morse code trainer: learn, copy (listen + key the answer), callsigns,
// send practice, free keying decoder. The OK button is a straight key.
#include "apps.h"
#include "ui.h"
#include "store.h"
#include "settings.h"
#include <algorithm>

using namespace hw;
using ui::W; using ui::H;

struct MC { char c; const char* p; };
static const MC TABLE[] = {
  {'A', ".-"}, {'B', "-..."}, {'C', "-.-."}, {'D', "-.."}, {'E', "."}, {'F', "..-."},
  {'G', "--."}, {'H', "...."}, {'I', ".."}, {'J', ".---"}, {'K', "-.-"}, {'L', ".-.."},
  {'M', "--"}, {'N', "-."}, {'O', "---"}, {'P', ".--."}, {'Q', "--.-"}, {'R', ".-."},
  {'S', "..."}, {'T', "-"}, {'U', "..-"}, {'V', "...-"}, {'W', ".--"}, {'X', "-..-"},
  {'Y', "-.--"}, {'Z', "--.."},
  {'0', "-----"}, {'1', ".----"}, {'2', "..---"}, {'3', "...--"}, {'4', "....-"},
  {'5', "....."}, {'6', "-...."}, {'7', "--..."}, {'8', "---.."}, {'9', "----."},
  {'.', ".-.-.-"}, {',', "--..--"}, {'?', "..--.."}, {'/', "-..-."}, {'=', "-...-"},
  {'+', ".-.-."}, {'-', "-....-"},
};
static constexpr int NT = sizeof(TABLE) / sizeof(TABLE[0]);
static const char* KOCH = "KMURESNAPTLWI.JZ=FOY,VG5/Q92H38B?47C1D60X+-";  // LCWO-style order

static const char* WORDS[] = {
  "CQ", "DE", "TEST", "RST", "599", "NAME", "QTH", "WX", "RIG", "ANT", "TNX", "73", "GM", "GE",
  "THE", "AND", "FOR", "ARE", "BUT", "NOT", "YOU", "ALL", "ANY", "CAN", "HAD", "HER", "WAS",
  "ONE", "OUR", "OUT", "DAY", "GET", "HAS", "HIM", "HOW", "MAN", "NEW", "NOW", "OLD", "SEE",
  "TWO", "WAY", "WHO", "BOY", "DID", "ITS", "LET", "PUT", "SAY", "SHE", "TOO", "USE", "RADIO",
  "MORSE", "CODE", "KEY", "SIGNAL", "POWER", "QRP", "QSL", "QRZ", "COPY", "GOOD", "FB", "OM",
};
static constexpr int NWORDS = sizeof(WORDS) / sizeof(WORDS[0]);

static const char* PFX[] = {
  "K", "W", "N", "AA", "AB", "AD", "AE", "AF", "AG", "AI", "AJ", "AK", "KA", "KB", "KC", "KD",
  "KE", "KF", "KG", "KI", "KJ", "KK", "KM", "KN", "KO", "WA", "WB", "WD", "VE", "VA", "G", "M",
  "2E", "GM", "GW", "EI", "DL", "DK", "DJ", "F", "I", "IK", "IZ", "EA", "CT", "ON", "PA", "OH",
  "SM", "LA", "OZ", "SP", "OK", "OM", "HA", "YO", "LZ", "9A", "S5", "JA", "JH", "JR", "BV",
  "HL", "VK", "ZL", "PY", "LU", "CE", "XE", "ZS", "HB9", "OE", "UA", "UR", "YB", "DU", "4X",
};
static constexpr int NPFX = sizeof(PFX) / sizeof(PFX[0]);

static const char* patternOf(char c) {
  c = toupper(c);
  for (int i = 0; i < NT; i++) if (TABLE[i].c == c) return TABLE[i].p;
  return nullptr;
}
static int indexOf(char c) {
  c = toupper(c);
  for (int i = 0; i < NT; i++) if (TABLE[i].c == c) return i;
  return -1;
}
static char charOf(const String& p) {
  for (int i = 0; i < NT; i++) if (p == TABLE[i].p) return TABLE[i].c;
  return 0;
}

// ------------------------------------------------------------------ stats
static uint16_t tries[NT], hits[NT];
static bool statsLoaded = false;
static const char* STATS_PATH = DIR_ROOT "/morse_stats.txt";

static void loadStats() {
  if (statsLoaded) return;
  statsLoaded = true;
  memset(tries, 0, sizeof(tries)); memset(hits, 0, sizeof(hits));
  std::vector<String> lines;
  if (!store::readLines(STATS_PATH, lines)) return;
  for (auto& l : lines) {
    if (l.length() < 3) continue;
    int i = indexOf(l[0]);
    if (i < 0) continue;
    int sp = l.indexOf(' ', 2);
    tries[i] = l.substring(2, sp).toInt();
    hits[i] = l.substring(sp + 1).toInt();
  }
}
static void saveStats() {
  String s = "# char tries hits\n";
  for (int i = 0; i < NT; i++) if (tries[i]) s += String(TABLE[i].c) + " " + String(tries[i]) + " " + String(hits[i]) + "\n";
  store::writeText(STATS_PATH, s);
}
static void record(char c, bool ok) {
  int i = indexOf(c);
  if (i < 0) return;
  tries[i]++; if (ok) hits[i]++;
}

// Weighted random pick: characters you miss come up more often.
static char pickFrom(const String& pool) {
  int n = pool.length();
  uint32_t total = 0;
  uint32_t w[64];
  for (int k = 0; k < n && k < 64; k++) {
    int i = indexOf(pool[k]);
    uint32_t miss = i >= 0 ? tries[i] - hits[i] : 0;
    uint32_t t = i >= 0 ? tries[i] : 0;
    w[k] = 4 + miss * 6 / (1 + t / 4) + (t < 5 ? 4 : 0);
    total += w[k];
  }
  uint32_t r = esp_random() % total;
  for (int k = 0; k < n; k++) { if (r < w[k]) return pool[k]; r -= w[k]; }
  return pool[0];
}

static String kochPool() { return String(KOCH).substring(0, constrain(cfg.kochLevel, 2, (int)strlen(KOCH))); }

static String randomCallsign() {
  String c = PFX[esp_random() % NPFX];
  if (!isdigit(c[c.length() - 1])) c += char('0' + esp_random() % 10);
  int n = 1 + esp_random() % 3;
  for (int i = 0; i < n; i++) c += char('A' + esp_random() % 26);
  if (esp_random() % 10 == 0) c += (esp_random() % 2) ? "/P" : "/M";
  return c;
}

static String randomGroup(const String& pool, int len) {
  String s;
  for (int i = 0; i < len; i++) s += pickFrom(pool);
  return s;
}

// ------------------------------------------------------------------ timing
struct Timing { uint32_t unit, charGap, wordGap; };
static Timing timing() {
  Timing t;
  t.unit = 1200 / cfg.wpm;
  if (cfg.fwpm < cfg.wpm) {
    float ta = (60.0f * cfg.wpm - 37.2f * cfg.fwpm) / (cfg.wpm * cfg.fwpm);  // seconds
    t.charGap = (uint32_t)(3 * ta / 19 * 1000);
    t.wordGap = (uint32_t)(7 * ta / 19 * 1000);
  } else {
    t.charGap = 3 * t.unit;
    t.wordGap = 7 * t.unit;
  }
  if (cfg.morseFlash) {  // e-ink needs ~300 ms per flash: slow everything down proportionally
    float k = t.unit < 300 ? 300.0f / t.unit : 1.0f;
    t.unit *= k; t.charGap *= k; t.wordGap *= k;
  }
  return t;
}

// ------------------------------------------------------------------ playback
static const int FX = W - 200, FY = ui::HEADER + 12, FW = 184, FH = 100;
static bool gAbort = false;

static void flashBox(bool on) {
  display.fillRect(FX, FY, FW, FH, on ? TFT_BLACK : TFT_WHITE);
  display.drawRect(FX, FY, FW, FH, TFT_BLACK);
  showRegion(FX, FY, FW, FH);
}

static bool isExit(const Event& e) {
  return ((e.type == EV_LONG || e.type == EV_REPEAT) && e.btn == BTN_UP) || (e.type == EV_TAP && e.y < ui::HEADER);
}

static bool sleepAbortable(int32_t ms) {
  uint32_t t0 = millis();
  while ((int32_t)(millis() - t0) < ms) {
    Event e;
    if (poll(e) && isExit(e)) { gAbort = true; return false; }
    delay(1);
  }
  return true;
}

static bool playChar(char c, const Timing& t) {
  const char* p = patternOf(c);
  if (!p) return true;
  for (int i = 0; p[i]; i++) {
    uint32_t dur = (p[i] == '.' ? 1 : 3) * t.unit;
    uint32_t t0 = millis();
    toneOn(cfg.toneHz);
    if (cfg.morseFlash) flashBox(true);
    bool ok = sleepAbortable((int32_t)dur - (int32_t)(millis() - t0));
    toneOff();
    if (!ok) return false;
    t0 = millis();
    if (cfg.morseFlash) flashBox(false);
    if (p[i + 1] && !sleepAbortable((int32_t)t.unit - (int32_t)(millis() - t0))) return false;
  }
  return true;
}

static bool playText(const String& s) {
  Timing t = timing();
  for (unsigned i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == ' ') { if (!sleepAbortable(t.wordGap - t.charGap)) return false; continue; }
    if (!playChar(c, t)) return false;
    if (i + 1 < s.length() && !sleepAbortable(t.charGap)) return false;
  }
  return true;
}

// ------------------------------------------------------------------ keyer
// Adaptive straight-key decoder: tracks your dot and dash lengths separately.
struct Keyer {
  float dotEst = 100, dashEst = 300;
  bool down = false, charPending = false, spacePending = false;
  uint32_t downAt = 0, upAt = 0;
  String sym, lastSym;
  void reset() {
    uint32_t u = 1200 / (cfg.fwpm < 5 ? 5 : cfg.fwpm);
    if (dotEst < 30 || dotEst > 600) dotEst = u;   // keep learned speed between rounds
    if (dashEst < 3 * 30 || dashEst > 1800) dashEst = 3 * u;
    down = charPending = spacePending = false;
    sym = "";
  }
  void hardReset() { dotEst = 0; dashEst = 0; reset(); }
  void onDown(uint32_t t) { down = true; downAt = t; }
  void onUp(uint32_t t) {
    if (!down) return;
    down = false;
    uint32_t d = t - downAt;
    if (d < 15) return;
    float thr = (dotEst + dashEst) / 2;
    if (d < thr) { sym += '.'; dotEst = dotEst * 0.7f + d * 0.3f; }
    else { sym += '-'; dashEst = dashEst * 0.7f + d * 0.3f; }
    if (dashEst < dotEst * 2) dashEst = dotEst * 2;
    upAt = t;
    charPending = true;
  }
  // Returns a decoded char, ' ' for a word gap, '#' for an unknown pattern, 0 if nothing yet.
  char poll(uint32_t now) {
    if (down) return 0;
    uint32_t gap = now - upAt;
    if (charPending && gap > 2.6f * dotEst) {
      charPending = false; spacePending = true;
      lastSym = sym; char c = charOf(sym); sym = "";
      return c ? c : '#';
    }
    if (spacePending && gap > 6.5f * dotEst) { spacePending = false; return ' '; }
    return 0;
  }
  int wpm() const { return dotEst > 0 ? (int)(1200 / dotEst) : 0; }
};
static Keyer keyer;

// Feed key events (OK button or touch) into the keyer. Returns true if consumed.
static bool keyEvent(const Event& e) {
  if (e.btn != BTN_OK && e.btn != BTN_TOUCH) return false;
  if (e.btn == BTN_TOUCH && e.type != EV_KEYDOWN && e.type != EV_KEYUP) return true;
  if (e.type == EV_KEYDOWN) {
    if (e.btn == BTN_TOUCH) { if (e.y < ui::HEADER) return false; toneOn(cfg.toneHz); }
    keyer.onDown(e.t);
    return true;
  }
  if (e.type == EV_KEYUP) {
    if (e.btn == BTN_TOUCH) toneOff();
    keyer.onUp(e.t);
    return true;
  }
  return true;  // swallow PRESS/LONG of the key
}

// ------------------------------------------------------------------ drawing helpers
static void drawPattern(const char* p, int x, int y, int scale) {
  for (int i = 0; p && p[i]; i++) {
    if (p[i] == '.') { display.fillCircle(x + scale, y + scale, scale, TFT_BLACK); x += scale * 2 + scale; }
    else { display.fillRoundRect(x, y, scale * 5, scale * 2, scale / 2, TFT_BLACK); x += scale * 5 + scale; }
  }
}

static String patternText(const String& s) {
  String out;
  for (unsigned i = 0; i < s.length(); i++) {
    const char* p = patternOf(s[i]);
    if (s[i] == ' ') out += " / ";
    else { out += p ? p : "?"; out += ' '; }
  }
  return out;
}

static void screen(const char* title, const char* hint) {
  ui::clear(); ui::header(title); ui::footer(hint);
  if (cfg.morseFlash) display.drawRect(FX, FY, FW, FH, TFT_BLACK);
}

static void area(int y, int h) { display.fillRect(0, y, cfg.morseFlash ? FX - 4 : W, h, TFT_WHITE); }

// ------------------------------------------------------------------ modes
static void learnMode() {
  String order = KOCH;
  int i = 0;
  bool full = true;
  for (;;) {
    char c = order[i];
    if (full) screen("Learn", "UP/DN prev/next   OK play   hold OK back");
    area(ui::HEADER + 1, H - ui::HEADER - ui::FOOTER - 2);
    String sc(c);
    ui::text(sc, 70, 90, 20);
    drawPattern(patternOf(c), 300, 140, 16);
    ui::text(patternText(sc), 300, 220, 4);
    ui::text(String(i + 1) + " of " + String(order.length()) + " (Koch order)", 300, 300, 2);
    int k = indexOf(c);
    if (k >= 0 && tries[k]) ui::text("Your accuracy: " + String(hits[k] * 100 / tries[k]) + "%", 300, 330, 2);
    if (full) show(R_FAST); else showRegion(0, ui::HEADER, W, H - ui::HEADER - ui::FOOTER);
    full = false;
    gAbort = false;
    playText(sc);
    for (;;) {
      Event e = wait();
      if ((e.type == EV_PRESS || e.type == EV_REPEAT) && e.btn == BTN_DOWN) { i = (i + 1) % order.length(); break; }
      if ((e.type == EV_PRESS || e.type == EV_REPEAT) && e.btn == BTN_UP) { i = (i - 1 + order.length()) % order.length(); break; }
      if (e.type == EV_PRESS && e.btn == BTN_OK) { playText(sc); }
      if ((e.type == EV_LONG && e.btn == BTN_OK) || (e.type == EV_TAP && e.y < ui::HEADER)) { flushInput(); return; }
    }
  }
}

// Copy practice. `kind`: 0 = single characters from pool, 1 = 5-char groups, 2 = callsigns, 3 = words
static void copyMode(const String& pool, int kind) {
  const char* titles[] = {"Copy: characters", "Copy: 5-char groups", "Copy: callsigns", "Copy: words"};
  const char* hint = "OK = key   UP replay   DN reveal   hold UP exit";
  int good = 0, total = 0;
  keyer.reset();
  screen(titles[kind], hint);
  if (pool.length()) ui::text("Pool: " + ui::fit(pool, 600, 2), 24, ui::HEADER + 14, 2);
  show(R_FAST);
  sidetone(true);

  for (;;) {
    String target;
    if (kind == 0) target = String(pickFrom(pool));
    else if (kind == 1) target = randomGroup(pool, 5);
    else if (kind == 2) target = randomCallsign();
    else target = WORDS[esp_random() % NWORDS];

    area(ui::HEADER + 40, H - ui::HEADER - ui::FOOTER - 42);
    String score = "Score " + String(good) + "/" + String(total);
    if (total) score += "  (" + String(good * 100 / total) + "%)";
    ui::text(score, 24, ui::HEADER + 44, 3);
    ui::text("Listen...", 24, 150, 4);
    showRegion(0, ui::HEADER + 40, W, H - ui::HEADER - ui::FOOTER - 42);

    flushInput();
    gAbort = false;
    sidetone(false);
    if (!playText(target)) break;
    sidetone(true);

    area(140, 60);
    ui::text("Your turn: key it", 24, 150, 4);
    showRegion(0, 140, W, 60);

    String answer;
    bool revealed = false, replay = false, quit = false;
    keyer.reset();
    uint32_t lastDraw = 0;
    String drawn;
    for (;;) {
      Event e;
      while (poll(e)) {
        if (isExit(e)) { quit = true; break; }
        if (e.type == EV_PRESS && e.btn == BTN_UP) { replay = true; break; }
        if (e.type == EV_PRESS && e.btn == BTN_DOWN) { revealed = true; break; }
        keyEvent(e);
      }
      if (quit || revealed) break;
      if (replay) {
        replay = false;
        sidetone(false);
        if (!playText(target)) { quit = true; break; }
        sidetone(true);
        continue;
      }
      char c = keyer.poll(millis());
      if (c == ' ' && answer.length()) break;              // word gap ends the answer
      if (c && c != ' ') {
        answer += c;
        if (kind == 0) break;                               // single char: done
        if (answer.length() >= target.length() + 3) break;
      }
      if (answer != drawn && millis() - lastDraw > 200 && !keyer.down) {
        drawn = answer; lastDraw = millis();
        area(210, 60);
        ui::text(answer, 24, 215, 5);
        showRegion(0, 210, W, 60);
      }
      delay(2);
    }
    if (quit) break;

    total++;
    bool ok = !revealed && answer == target;
    if (ok) good++;
    for (unsigned i = 0; i < target.length(); i++) {
      if (!patternOf(target[i])) continue;
      record(target[i], !revealed && i < answer.length() && answer[i] == target[i]);
    }

    area(140, H - 140 - ui::FOOTER - 1);
    ui::text(ok ? "Correct!" : (revealed ? "It was:" : "Not quite. It was:"), 24, 150, 4);
    ui::text(target, 24, 200, 6);
    ui::text(ui::fit(patternText(target), W - 48, 2), 24, 268, 2);
    if (!ok && answer.length()) {
      ui::text("You sent: " + answer, 24, 300, 3);
      ui::text(ui::fit(patternText(answer), W - 48, 2), 24, 340, 2);
    }
    showRegion(0, 140, W, H - 140 - ui::FOOTER);
    sidetone(false);
    if (!ok) { beep(300, 250); }
    // pause; any key continues early, hold UP exits
    uint32_t t0 = millis();
    bool stop = false;
    while (millis() - t0 < (ok ? 900u : 2500u)) {
      Event e;
      if (poll(e)) {
        if (isExit(e)) { stop = true; break; }
        if (e.type == EV_PRESS) break;
      }
      delay(5);
    }
    if (stop) break;
    sidetone(true);
  }
  sidetone(false);
  saveStats();
  flushInput();
  if (total) ui::message("Session done", String(good) + " of " + String(total) + " correct (" + String(good * 100 / total) + "%).", 2500);
}

// Send practice: the screen shows text, you key it.
static void sendMode() {
  const char* hint = "OK = key   DN skip   hold UP exit";
  keyer.reset();
  int good = 0, total = 0;
  screen("Send practice", hint);
  show(R_FAST);
  sidetone(true);
  for (;;) {
    String target = (esp_random() % 2) ? randomCallsign() : String(WORDS[esp_random() % NWORDS]);
    area(ui::HEADER + 1, H - ui::HEADER - ui::FOOTER - 2);
    ui::text("Send this:", 24, ui::HEADER + 20, 3);
    ui::text(target, 24, 120, 8);
    ui::text(ui::fit(patternText(target), W - 48, 2), 24, 205, 2);
    ui::text("Score " + String(good) + "/" + String(total) + "   your speed ~" + String(keyer.wpm()) + " wpm", 24, 400, 2);
    showRegion(0, ui::HEADER, W, H - ui::HEADER - ui::FOOTER);
    String sent, drawn;
    bool quit = false, skip = false;
    keyer.reset();
    for (;;) {
      Event e;
      while (poll(e)) {
        if (isExit(e)) { quit = true; break; }
        if (e.type == EV_PRESS && e.btn == BTN_DOWN) { skip = true; break; }
        keyEvent(e);
      }
      if (quit || skip) break;
      char c = keyer.poll(millis());
      if (c == ' ' && sent.length()) break;
      if (c && c != ' ') sent += c;
      if (sent != drawn && !keyer.down) {
        drawn = sent;
        area(240, 80);
        ui::text(sent, 24, 250, 6);
        showRegion(0, 240, W, 80);
      }
      delay(2);
    }
    if (quit) break;
    total++;
    bool ok = sent == target;
    if (ok) good++;
    area(330, 60);
    ui::text(ok ? "Perfect!" : (skip ? "Skipped" : "Close - compare the patterns"), 24, 340, 3);
    showRegion(0, 330, W, 60);
    sidetone(false);
    if (!ok && !skip) beep(300, 250);
    delay(ok ? 900 : 2000);
    flushInput();
    sidetone(true);
  }
  sidetone(false);
  flushInput();
}

static void freeKeying() {
  const char* hint = "OK = key   DN clear   UP play back   hold UP exit";
  keyer.reset();
  String text;
  screen("Free keying", hint);
  show(R_FAST);
  sidetone(true);
  String drawn = "x";
  for (;;) {
    Event e;
    bool quit = false, redraw = false;
    while (poll(e)) {
      if (isExit(e)) { quit = true; break; }
      if (e.type == EV_PRESS && e.btn == BTN_DOWN) { text = ""; redraw = true; }
      if (e.type == EV_PRESS && e.btn == BTN_UP && text.length()) {
        sidetone(false); playText(text); sidetone(true);
      }
      keyEvent(e);
    }
    if (quit) break;
    char c = keyer.poll(millis());
    if (c) { if (!(c == ' ' && (text.length() == 0 || text.endsWith(" ")))) text += c; }
    if (text.length() > 400) text = text.substring(text.length() - 400);
    if ((text != drawn || redraw) && !keyer.down) {
      drawn = text;
      area(ui::HEADER + 1, H - ui::HEADER - ui::FOOTER - 2);
      std::vector<String> lines;
      ui::wrap(text.length() ? text : String("(start keying)"), W - 60, 4, lines);
      int maxL = 7, first = max(0, (int)lines.size() - maxL);
      for (int i = first; i < (int)lines.size(); i++) ui::text(lines[i], 24, ui::HEADER + 20 + (i - first) * 42, 4);
      ui::text("last: " + keyer.lastSym + "    speed ~" + String(keyer.wpm()) + " wpm", 24, H - ui::FOOTER - 28, 2);
      showRegion(0, ui::HEADER, W, H - ui::HEADER - ui::FOOTER);
    }
    delay(2);
  }
  sidetone(false);
  flushInput();
}

static void statsView() {
  String s;
  uint32_t T = 0, Hh = 0;
  for (int i = 0; i < NT; i++) { T += tries[i]; Hh += hits[i]; }
  if (!T) { ui::message("Stats", "No practice recorded yet."); return; }
  s += "Overall: " + String(Hh) + "/" + String(T) + " (" + String(Hh * 100 / T) + "%)\n\nWeakest characters:\n";
  // sort indices by accuracy
  int idx[NT]; int n = 0;
  for (int i = 0; i < NT; i++) if (tries[i]) idx[n++] = i;
  std::sort(idx, idx + n, [](int a, int b) { return hits[a] * 1000 / tries[a] < hits[b] * 1000 / tries[b]; });
  for (int k = 0; k < n && k < 8; k++) {
    int i = idx[k];
    s += String(TABLE[i].c) + "  " + TABLE[i].p + "   " + String(hits[i] * 100 / tries[i]) + "% of " + String(tries[i]) + "\n";
  }
  ui::viewText("Stats", s);
  if (ui::confirm("Stats", "Reset all statistics?")) {
    memset(tries, 0, sizeof(tries)); memset(hits, 0, sizeof(hits));
    saveStats();
  }
}

static void morseSettings() {
  int sel = 0;
  for (;;) {
    std::vector<String> items = {
      "Character speed: " + String(cfg.wpm) + " wpm",
      "Farnsworth speed: " + String(cfg.fwpm) + " wpm",
      "Tone: " + String(cfg.toneHz) + " Hz",
      String("Screen flash: ") + (cfg.morseFlash ? "on (slow)" : "off"),
      "Koch level: " + String(cfg.kochLevel) + " chars",
      "Reset keyer speed",
    };
    sel = ui::menu("Morse settings", items, sel);
    if (sel < 0) { settingsSave(); return; }
    int v;
    switch (sel) {
      case 0: v = cfg.wpm; if (ui::pickNumber("Character speed", v, 5, 40, 1, "wpm")) { cfg.wpm = v; if (cfg.fwpm > v) cfg.fwpm = v; } break;
      case 1: v = cfg.fwpm; if (ui::pickNumber("Farnsworth speed", v, 3, cfg.wpm, 1, "wpm (spacing)")) cfg.fwpm = v; break;
      case 2: v = cfg.toneHz; if (ui::pickNumber("Tone", v, 300, 3000, 50, "Hz")) { cfg.toneHz = v; beep(cfg.toneHz, 300); } break;
      case 3: cfg.morseFlash = !cfg.morseFlash; break;
      case 4: v = cfg.kochLevel; if (ui::pickNumber("Koch level", v, 2, strlen(KOCH), 1, "characters")) cfg.kochLevel = v; break;
      case 5: keyer.hardReset(); ui::message("Keyer", "Keyer will re-learn your speed.", 1200); break;
    }
  }
}

void appMorse() {
  loadStats();
  int sel = 0;
  for (;;) {
    String kp = kochPool();
    std::vector<String> items = {
      "Learn characters",
      "Copy: Koch level " + String(cfg.kochLevel) + " (" + ui::fit(kp, 150, 3) + ")",
      "Copy: 5-char groups (Koch)",
      "Copy: all letters",
      "Copy: letters + numbers",
      "Copy: callsigns",
      "Copy: words",
      "Send practice",
      "Free keying decoder",
      "Stats",
      "Settings",
    };
    sel = ui::menu("Morse Trainer", items, sel);
    switch (sel) {
      case -1: return;
      case 0: learnMode(); break;
      case 1: copyMode(kp, 0); break;
      case 2: copyMode(kp, 1); break;
      case 3: copyMode("ABCDEFGHIJKLMNOPQRSTUVWXYZ", 0); break;
      case 4: copyMode("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789", 0); break;
      case 5: copyMode("", 2); break;
      case 6: copyMode("", 3); break;
      case 7: sendMode(); break;
      case 8: freeKeying(); break;
      case 9: statsView(); break;
      case 10: morseSettings(); break;
    }
  }
}
