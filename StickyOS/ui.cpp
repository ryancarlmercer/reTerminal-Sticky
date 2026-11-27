#include "ui.h"
#include <font/GFXFF/FreeSans9pt7b.h>
#include <font/GFXFF/FreeSans12pt7b.h>
#include <font/GFXFF/FreeSans18pt7b.h>
#include <font/GFXFF/FreeSansBold24pt7b.h>

using namespace hw;

namespace ui {

static const char* DEFAULT_HINT = "UP/DN move   OK select   hold OK back";

void clear() { display.fillScreen(WHITE); }

// ---------------------------------------------------------------- fonts
static bool isNumeric(const String& s) {
  if (!s.length()) return false;
  for (unsigned i = 0; i < s.length(); i++) {
    char c = s[i];
    if (!(isdigit(c) || c == ':' || c == '.' || c == '-' || c == ' ')) return false;
  }
  return true;
}

void setFont(const String& s, uint8_t size) {
  display.setTextSize(1);
  switch (size) {
    case 0:
    case 1: display.setFreeFont(nullptr); display.setTextFont(1); break;
    case 2: display.setFreeFont(&FreeSans9pt7b); break;
    case 3: display.setFreeFont(&FreeSans12pt7b); break;
    case 4: display.setFreeFont(&FreeSans18pt7b); break;
    case 5: display.setFreeFont(&FreeSansBold24pt7b); break;
    default:
      if (isNumeric(s)) {
        display.setFreeFont(nullptr);
        display.setTextFont(8);                // 75 px numeric font
        display.setTextSize(size >= 9 ? 2 : 1);
      } else {
        display.setFreeFont(&FreeSansBold24pt7b);
        display.setTextSize(max(1, size / 5));
      }
  }
}

int textW(const String& s, uint8_t size) {
  setFont(s, size);
  return display.textWidth(s);
}

int lineH(uint8_t size) {
  switch (size) {
    case 0: case 1: return 10;
    case 2: return 22;
    case 3: return 29;
    case 4: return 42;
    case 5: return 56;
    default: return 75 * (size >= 9 ? 2 : 1);
  }
}

void text(const String& s, int x, int y, uint8_t size, bool inv) {
  setFont(s, size);
  display.setTextDatum(TL_DATUM);
  display.setTextColor(inv ? WHITE : BLACK, inv ? BLACK : WHITE);
  display.drawString(s, x, y);
}

void textCentered(const String& s, int cx, int y, uint8_t size, bool inv) {
  text(s, cx - textW(s, size) / 2, y, size, inv);
}

void textRight(const String& s, int rx, int y, uint8_t size, bool inv) {
  text(s, rx - textW(s, size), y, size, inv);
}

String fit(const String& s, int maxPx, uint8_t size) {
  if (textW(s, size) <= maxPx) return s;
  String t = s;
  while (t.length() > 1 && textW(t + "..", size) > maxPx) t.remove(t.length() - 1);
  return t + "..";
}

void header(const char* title) {
  display.fillRect(0, 0, W, HEADER, BLACK);
  String right = clockHM();
  if (usbPower()) right += "  USB";
  else {
    int b = batteryPercent();
    if (b >= 0) right += "  " + String(b) + "%";
  }
  int rw = textW(right, 2);
  text(right, W - 14 - rw, 12, 2, true);
  text(fit(String(title), W - 50 - rw, 3), 14, 8, 3, true);
}

void footer(const char* hint) {
  display.fillRect(0, H - FOOTER, W, FOOTER, WHITE);
  display.drawFastHLine(0, H - FOOTER, W, BLACK);
  text(fit(String(hint ? hint : DEFAULT_HINT), W - 24, 2), 12, H - FOOTER + 5, 2);
}

void wrap(const String& s, int maxPx, uint8_t size, std::vector<String>& out) {
  out.clear();
  String line;
  int i = 0, n = s.length();
  while (i <= n) {
    if (i == n || s[i] == '\n') {
      out.push_back(line);
      line = "";
      i++;
      if (i > n) break;
      continue;
    }
    int j = i;
    while (j < n && s[j] != ' ' && s[j] != '\n') j++;
    String word = s.substring(i, j);
    while (textW(word, size) > maxPx && word.length() > 1) {  // hard-split very long words
      if (line.length()) { out.push_back(line); line = ""; }
      int k = word.length() - 1;
      while (k > 1 && textW(word.substring(0, k), size) > maxPx) k--;
      out.push_back(word.substring(0, k));
      word = word.substring(k);
    }
    if (line.length() == 0) line = word;
    else if (textW(line + " " + word, size) <= maxPx) line += " " + word;
    else { out.push_back(line); line = word; }
    i = j;
    if (i < n && s[i] == ' ') i++;
  }
  while (!out.empty() && out.back().length() == 0) out.pop_back();
}

// ---------------------------------------------------------------- menu
int menu(const char* title, const std::vector<String>& items, int sel, const char* hint) {
  const int rowH = 46, top = HEADER + 6;
  const int rows = (H - HEADER - FOOTER - 12) / rowH;
  const int n = items.size();
  if (n == 0) return -1;
  if (sel < 0 || sel >= n) sel = 0;
  bool full = true;
  int shownPage = -1;
  for (;;) {
    int page = sel / rows, pages = (n + rows - 1) / rows;
    if (full) { clear(); header(title); footer(hint ? hint : DEFAULT_HINT); }
    display.fillRect(0, HEADER, W, H - HEADER - FOOTER, WHITE);
    for (int r = 0; r < rows; r++) {
      int idx = page * rows + r;
      if (idx >= n) break;
      int y = top + r * rowH;
      bool s = idx == sel;
      if (s) display.fillRoundRect(8, y, W - 16, rowH - 4, 8, BLACK);
      text(fit(items[idx], W - 64, 3), 24, y + 8, 3, s);
    }
    if (pages > 1) {
      String p = String(page + 1) + "/" + String(pages);
      textRight(p, W - 16, H - FOOTER - 24, 2);
    }
    if (full || page != shownPage) show(R_FAST);
    else showRegion(0, HEADER, W, H - HEADER - FOOTER);
    full = false;
    shownPage = page;

    for (;;) {
      Event e = wait();
      if ((e.type == EV_PRESS || e.type == EV_REPEAT || e.type == EV_LONG) && e.btn == BTN_UP) {
        sel = (sel - 1 + n) % n; break;
      }
      if ((e.type == EV_PRESS || e.type == EV_REPEAT || e.type == EV_LONG) && e.btn == BTN_DOWN) {
        sel = (sel + 1) % n; break;
      }
      if (e.type == EV_PRESS && e.btn == BTN_OK) return sel;
      if (e.type == EV_LONG && e.btn == BTN_OK) { flushInput(); return -1; }
      if (e.type == EV_TAP) {
        if (e.y < HEADER) return -1;
        if (e.y > H - FOOTER) { sel = min(n - 1, (page + 1) * rows) % n; if (page == pages - 1) sel = 0; break; }
        int r = (e.y - top) / rowH, idx = page * rows + r;
        if (e.y >= top && r < rows && idx < n) return idx;
      }
    }
  }
}

// ---------------------------------------------------------------- dialogs
static void drawBody(const String& msg, int y0) {
  std::vector<String> lines;
  wrap(msg, W - 48, 3, lines);
  int y = y0;
  for (auto& l : lines) {
    if (y > H - FOOTER - 100) break;
    text(l, 24, y, 3);
    y += 30;
  }
}

bool confirm(const char* title, const String& msg) {
  int sel = 0;  // 0 = No, 1 = Yes
  const int by = H - FOOTER - 80, bw = 240, bh = 60;
  const int bx[2] = {W / 2 - bw - 30, W / 2 + 30};
  bool full = true;
  for (;;) {
    if (full) { clear(); header(title); footer("UP/DN choose   OK confirm"); drawBody(msg, HEADER + 24); }
    for (int i = 0; i < 2; i++) {
      display.fillRoundRect(bx[i], by, bw, bh, 10, WHITE);
      if (i == sel) display.fillRoundRect(bx[i], by, bw, bh, 10, BLACK);
      else display.drawRoundRect(bx[i], by, bw, bh, 10, BLACK);
      textCentered(i ? "Yes" : "No", bx[i] + bw / 2, by + 18, 3, i == sel);
    }
    if (full) show(R_FAST); else showRegion(0, by - 4, W, bh + 8);
    full = false;
    for (;;) {
      Event e = wait();
      if ((e.type == EV_PRESS || e.type == EV_REPEAT) && (e.btn == BTN_UP || e.btn == BTN_DOWN)) { sel ^= 1; break; }
      if (e.type == EV_PRESS && e.btn == BTN_OK) return sel == 1;
      if (e.type == EV_LONG && e.btn == BTN_OK) { flushInput(); return false; }
      if (e.type == EV_TAP) {
        if (e.y >= by && e.y <= by + bh) {
          if (e.x >= bx[0] && e.x <= bx[0] + bw) return false;
          if (e.x >= bx[1] && e.x <= bx[1] + bw) return true;
        }
        if (e.y < HEADER) return false;
      }
    }
  }
}

void message(const char* title, const String& msg, uint32_t autoCloseMs) {
  clear(); header(title);
  footer(autoCloseMs ? "" : "Press any button");
  drawBody(msg, HEADER + 24);
  show(R_FAST);
  uint32_t t0 = millis();
  for (;;) {
    Event e = wait(autoCloseMs ? 100 : 0);
    if (e.type == EV_PRESS || e.type == EV_LONG || e.type == EV_TAP) { flushInput(); return; }
    if (autoCloseMs && millis() - t0 > autoCloseMs) return;
  }
}

void viewText(const char* title, const String& body) {
  std::vector<String> lines;
  wrap(body, W - 48, 3, lines);
  if (lines.empty()) lines.push_back("(empty)");
  const int lineH = 30, top = HEADER + 14;
  const int per = (H - HEADER - FOOTER - 20) / lineH;
  int pages = (lines.size() + per - 1) / per, page = 0;
  for (;;) {
    clear(); header(title);
    footer(pages > 1 ? "UP/DN page   OK / hold OK close" : "OK / hold OK close");
    for (int i = 0; i < per; i++) {
      int idx = page * per + i;
      if (idx >= (int)lines.size()) break;
      text(lines[idx], 24, top + i * lineH, 3);
    }
    if (pages > 1) {
      String p = String(page + 1) + "/" + String(pages);
      textRight(p, W - 16, H - FOOTER - 24, 2);
    }
    show(R_FAST);
    for (;;) {
      Event e = wait();
      if ((e.type == EV_PRESS || e.type == EV_REPEAT) && e.btn == BTN_DOWN) { if (page < pages - 1) { page++; break; } }
      else if ((e.type == EV_PRESS || e.type == EV_REPEAT) && e.btn == BTN_UP) { if (page > 0) { page--; break; } }
      else if ((e.type == EV_PRESS || e.type == EV_LONG) && e.btn == BTN_OK) { flushInput(); return; }
      else if (e.type == EV_TAP) {
        if (e.y < HEADER) return;
        if (e.y > H / 2 && page < pages - 1) { page++; break; }
        if (e.y <= H / 2 && page > 0) { page--; break; }
      }
    }
  }
}

// ---------------------------------------------------------------- number picker
bool pickNumber(const char* title, int& value, int mn, int mx, int step, const char* unit) {
  int v = constrain(value, mn, mx);
  bool full = true;
  int held = 0;
  for (;;) {
    if (full) {
      clear(); header(title);
      footer("UP +  DN -  (hold = fast)   OK set   hold OK cancel");
      if (touchAvailable()) {
        display.drawRoundRect(60, 180, 120, 120, 12, BLACK); textCentered("-", 120, 220, 6);
        display.drawRoundRect(W - 180, 180, 120, 120, 12, BLACK); textCentered("+", W - 120, 220, 6);
      }
    }
    display.fillRect(200, 140, W - 400, 220, WHITE);
    String s = String(v);
    textCentered(s, W / 2, 150, 10);
    if (unit && *unit) textCentered(unit, W / 2, 318, 3);
    if (full) show(R_FAST); else showRegion(200, 140, W - 400, 220);
    full = false;
    for (;;) {
      Event e = wait();
      int d = 0;
      if (e.type == EV_PRESS || e.type == EV_LONG || e.type == EV_REPEAT) {
        if (e.btn == BTN_UP) d = 1;
        else if (e.btn == BTN_DOWN) d = -1;
      }
      if (e.type == EV_REPEAT) held++; else if (d) held = 0;
      if (d) {
        int mult = held > 12 ? 10 : (held > 5 ? 5 : 1);
        v += d * step * mult;
        if (v > mx) v = mn + (v - mx - 1) % (mx - mn + 1);   // wrap
        if (v < mn) v = mx - (mn - v - 1) % (mx - mn + 1);
        break;
      }
      if (e.type == EV_PRESS && e.btn == BTN_OK) { value = v; return true; }
      if (e.type == EV_LONG && e.btn == BTN_OK) { flushInput(); return false; }
      if (e.type == EV_TAP) {
        if (e.y < HEADER) return false;
        if (e.x < 200) { v = v - step < mn ? mx : v - step; break; }
        if (e.x > W - 200) { v = v + step > mx ? mn : v + step; break; }
        value = v; return true;
      }
    }
  }
}

// ---------------------------------------------------------------- keyboard
enum : int16_t { K_SHIFT = -1, K_SYM = -2, K_SPACE = -3, K_DEL = -4, K_ESC = -5, K_DONE = -6 };
struct Key { int16_t x, y, w, h; int16_t code; };

static const char* ROWS_ABC[4] = {"1234567890", "qwertyuiop", "asdfghjkl-", "zxcvbnm,.?"};
static const char* ROWS_SYM[4] = {"1234567890", "!@#$%&*()'", "\":;/+=_<>~", ",.?[]{}|\\`"};

bool editText(const char* title, String& s, int maxLen) {
  String buf = s;
  bool shift = buf.length() == 0, sym = false;
  const int kh = 54, ky0 = H - FOOTER - 5 * kh - 4, kw = 80;
  std::vector<Key> keys;
  auto build = [&]() {
    keys.clear();
    const char** rows = sym ? ROWS_SYM : ROWS_ABC;
    for (int r = 0; r < 4; r++)
      for (int c = 0; c < 10; c++) keys.push_back({(int16_t)(c * kw), (int16_t)(ky0 + r * kh), (int16_t)kw, (int16_t)kh, (int16_t)rows[r][c]});
    int y = ky0 + 4 * kh;
    // widths in key units: SHIFT 1, SYM 1, SPACE 3, DEL 2, ESC 1, DONE 2
    const int16_t codes[6] = {K_SHIFT, K_SYM, K_SPACE, K_DEL, K_ESC, K_DONE};
    const int units[6] = {1, 1, 3, 2, 1, 2};
    int x = 0;
    for (int i = 0; i < 6; i++) { keys.push_back({(int16_t)x, (int16_t)y, (int16_t)(units[i] * kw), (int16_t)kh, codes[i]}); x += units[i] * kw; }
  };
  build();
  int cur = 11;  // 'q'

  auto label = [&](const Key& k) -> String {
    switch (k.code) {
      case K_SHIFT: return shift ? "ABC" : "abc";
      case K_SYM: return sym ? "abc" : "#+=";
      case K_SPACE: return "space";
      case K_DEL: return "del";
      case K_ESC: return "esc";
      case K_DONE: return "DONE";
    }
    char c = (char)k.code;
    if (shift && c >= 'a' && c <= 'z') c -= 32;
    return String(c);
  };
  auto drawKey = [&](int i) {
    const Key& k = keys[i];
    bool s = i == cur;
    display.fillRect(k.x, k.y, k.w, k.h, s ? BLACK : WHITE);
    display.drawRect(k.x, k.y, k.w, k.h, BLACK);
    String l = label(k);
    uint8_t sz = l.length() > 1 ? 2 : 3;
    textCentered(l, k.x + k.w / 2, k.y + (k.h - lineH(sz)) / 2, sz, s);
  };
  auto drawText = [&]() {
    display.fillRect(0, HEADER, W, ky0 - HEADER, WHITE);
    std::vector<String> lines;
    wrap(buf + "_", W - 32, 3, lines);
    int maxLines = (ky0 - HEADER - 12) / 28;
    int first = max(0, (int)lines.size() - maxLines);
    for (int i = first; i < (int)lines.size(); i++) text(lines[i], 16, HEADER + 8 + (i - first) * 28, 3);
    String cnt = String(buf.length()) + "/" + String(maxLen);
    textRight(cnt, W - 16, ky0 - 24, 2);
  };
  auto drawAll = [&]() {
    clear(); header(title);
    footer("UP/DN left/right  hold UP/DN row  OK type  hold OK done");
    drawText();
    for (int i = 0; i < (int)keys.size(); i++) drawKey(i);
  };
  auto rowOf = [&](int i) { return i < 40 ? i / 10 : 4; };
  auto keyAt = [&](int row, int x) {
    int best = 0, bd = 99999;
    for (int i = 0; i < (int)keys.size(); i++) {
      if (rowOf(i) != row) continue;
      int d = abs(keys[i].x + keys[i].w / 2 - x);
      if (d < bd) { bd = d; best = i; }
    }
    return best;
  };

  drawAll();
  show(R_FAST);
  for (;;) {
    Event e = wait();
    int prev = cur;
    int act = -1;  // key index to activate
    bool done = false, cancel = false;
    if (e.type == EV_PRESS && e.btn == BTN_UP) cur = (cur - 1 + keys.size()) % keys.size();
    else if (e.type == EV_PRESS && e.btn == BTN_DOWN) cur = (cur + 1) % keys.size();
    else if ((e.type == EV_LONG || e.type == EV_REPEAT) && (e.btn == BTN_UP || e.btn == BTN_DOWN)) {
      int r = rowOf(cur) + (e.btn == BTN_UP ? -1 : 1);
      r = (r + 5) % 5;
      cur = keyAt(r, keys[cur].x + keys[cur].w / 2);
    }
    else if (e.type == EV_PRESS && e.btn == BTN_OK) act = cur;
    else if (e.type == EV_LONG && e.btn == BTN_OK) done = true;
    else if (e.type == EV_TAP) {
      if (e.y < HEADER) cancel = true;
      for (int i = 0; i < (int)keys.size(); i++) {
        const Key& k = keys[i];
        if (e.x >= k.x && e.x < k.x + k.w && e.y >= k.y && e.y < k.y + k.h) { cur = i; act = i; }
      }
    }
    else continue;

    bool redrawAll = false, textChanged = false;
    if (act >= 0) {
      int16_t c = keys[act].code;
      if (c == K_DONE) done = true;
      else if (c == K_ESC) cancel = true;
      else if (c == K_SHIFT) { shift = !shift; redrawAll = true; }
      else if (c == K_SYM) { sym = !sym; build(); redrawAll = true; }
      else if (c == K_DEL) { if (buf.length()) buf.remove(buf.length() - 1); textChanged = true; }
      else if ((int)buf.length() < maxLen) {
        char ch = c == K_SPACE ? ' ' : (char)c;
        if (shift && ch >= 'a' && ch <= 'z') { ch -= 32; shift = false; redrawAll = true; }
        buf += ch;
        textChanged = true;
      }
    }
    if (done) { flushInput(); buf.trim(); s = buf; return true; }
    if (cancel) {
      flushInput();
      if (buf == s || confirm("Discard?", "Throw away your changes?")) return false;
      drawAll(); show(R_FAST); continue;
    }
    if (redrawAll) {
      for (int i = 0; i < (int)keys.size(); i++) drawKey(i);
      if (textChanged) drawText();
      showRegion(0, textChanged ? HEADER : ky0, W, H - FOOTER - (textChanged ? HEADER : ky0));
      continue;
    }
    if (textChanged) drawText();
    if (prev != cur) { drawKey(prev); drawKey(cur); }
    else drawKey(cur);
    int x0 = min(keys[prev].x, keys[cur].x), y0 = min(keys[prev].y, keys[cur].y);
    int x1 = max(keys[prev].x + keys[prev].w, keys[cur].x + keys[cur].w);
    int y1 = max(keys[prev].y + keys[prev].h, keys[cur].y + keys[cur].h);
    if (textChanged) { y0 = HEADER; x0 = 0; x1 = W; }
    showRegion(x0, y0, x1 - x0, y1 - y0);
  }
}

}  // namespace ui
