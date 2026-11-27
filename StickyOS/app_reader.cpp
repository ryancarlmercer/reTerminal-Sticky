// Plain-text book reader: /sticky/books/*.txt, with the reading position
// saved per book in /sticky/books/positions.txt.
#include "apps.h"
#include "ui.h"
#include "store.h"
#include "settings.h"
#include <FS.h>
#include <SD.h>

using namespace hw;
using ui::W; using ui::H;

#define DIR_BOOKS DIR_ROOT "/books"
static const char* POS_PATH = DIR_BOOKS "/positions.txt";

// ------------------------------------------------------------------ positions
static std::vector<String> posLines;
static void loadPositions() { posLines.clear(); store::readLines(POS_PATH, posLines); }
static uint32_t getPos(const String& book) {
  for (auto& l : posLines) { int b = l.lastIndexOf('|'); if (b > 0 && l.substring(0, b) == book) return l.substring(b + 1).toInt(); }
  return 0;
}
static void setPos(const String& book, uint32_t pos) {
  for (auto& l : posLines) { int b = l.lastIndexOf('|'); if (b > 0 && l.substring(0, b) == book) { l = book + "|" + String(pos); store::writeLines(POS_PATH, posLines); return; } }
  posLines.push_back(book + "|" + String(pos));
  store::writeLines(POS_PATH, posLines);
}

// ------------------------------------------------------------------ text loading
// The fonts are ASCII only: map common UTF-8 punctuation, drop the rest.
// Single line breaks inside paragraphs (common in Project Gutenberg files) are joined.
static char* loadBook(const String& path, size_t& len) {
  len = 0;
  if (!sdMount()) return nullptr;
  File f = SD.open(path.c_str(), FILE_READ);
  if (!f) { sdUnmount(); return nullptr; }
  size_t sz = f.size();
  uint8_t* raw = (uint8_t*)ps_malloc(sz + 1);
  char* out = (char*)ps_malloc(sz + 2);
  if (!raw || !out) { f.close(); sdUnmount(); free(raw); free(out); return nullptr; }
  size_t got = f.read(raw, sz);
  f.close();
  sdUnmount();
  size_t o = 0;
  int nl = 0;  // pending newlines
  for (size_t i = 0; i < got; i++) {
    uint8_t c = raw[i];
    const char* rep = nullptr;
    if (c == '\r') continue;
    if (c == '\n') { nl++; continue; }
    if (c >= 0x80) {
      // decode a few multi-byte sequences
      if (c == 0xE2 && i + 2 < got && raw[i + 1] == 0x80) {
        uint8_t d = raw[i + 2];
        if (d == 0x98 || d == 0x99) rep = "'";
        else if (d == 0x9C || d == 0x9D) rep = "\"";
        else if (d == 0x93 || d == 0x94) rep = "-";
        else if (d == 0xA6) rep = "...";
        else rep = "";
        i += 2;
      } else if (c == 0xC2 && i + 1 < got && raw[i + 1] == 0xA0) { rep = " "; i += 1; }
      else if (c == 0xEF && i + 2 < got && raw[i + 1] == 0xBB && raw[i + 2] == 0xBF) { rep = ""; i += 2; }  // BOM
      else {
        // skip the rest of an unknown UTF-8 sequence
        int extra = (c >= 0xF0) ? 3 : (c >= 0xE0) ? 2 : (c >= 0xC0) ? 1 : 0;
        i += extra;
        rep = "";
      }
    }
    if (nl) {
      if (nl >= 2) { out[o++] = '\n'; out[o++] = '\n'; }
      else if (o && out[o - 1] != ' ') out[o++] = ' ';
      nl = 0;
    }
    if (rep) { while (*rep) out[o++] = *rep++; }
    else out[o++] = (c == '\t') ? ' ' : (char)c;
  }
  out[o] = 0;
  free(raw);
  len = o;
  return out;
}

// ------------------------------------------------------------------ layout
struct Page { std::vector<String> lines; uint32_t end; };

static int lineHFor(uint8_t sz) { return ui::lineH(sz) + (sz == 2 ? 4 : 3); }

// Lay out one page starting at byte `start`.
static Page layoutPage(const char* txt, size_t len, uint32_t start, uint8_t sz) {
  Page p;
  const int top = ui::HEADER + 10, bottom = H - ui::FOOTER - 6, maxW = W - 48;
  int lh = lineHFor(sz);
  int maxLines = (bottom - top) / lh;
  uint32_t i = start;
  while (i < len && txt[i] == ' ') i++;
  String line;
  uint32_t lineStart = i;
  while (i < len && (int)p.lines.size() < maxLines) {
    if (txt[i] == '\n') {
      p.lines.push_back(line); line = "";
      i++;
      if ((int)p.lines.size() >= maxLines) break;
      lineStart = i;
      continue;
    }
    uint32_t j = i;
    while (j < len && txt[j] != ' ' && txt[j] != '\n') j++;
    String wd(txt + i, j - i);
    String trial = line.length() ? line + " " + wd : wd;
    if (ui::textW(trial, sz) <= maxW) {
      line = trial;
      i = j;
      if (i < len && txt[i] == ' ') i++;
    } else if (!line.length()) {
      // a single word wider than the page: hard split
      size_t k = wd.length();
      while (k > 1 && ui::textW(wd.substring(0, k), sz) > maxW) k--;
      p.lines.push_back(wd.substring(0, k));
      i += k;
      lineStart = i;
    } else {
      p.lines.push_back(line);
      line = "";
      lineStart = i;
    }
  }
  if (line.length() && (int)p.lines.size() < maxLines) { p.lines.push_back(line); lineStart = i; }
  p.end = (i > start) ? i : start + 1;
  (void)lineStart;
  return p;
}

// Find the start of the page before `cur` by laying out forward from a bit earlier.
static uint32_t prevPageStart(const char* txt, size_t len, uint32_t cur, uint8_t sz) {
  if (cur == 0) return 0;
  uint32_t from = cur > 4000 ? cur - 4000 : 0;
  while (from > 0 && txt[from] != '\n') from--;  // start at a paragraph
  uint32_t p = from, last = from;
  while (p < cur) {
    last = p;
    Page pg = layoutPage(txt, len, p, sz);
    if (pg.end <= p) break;
    p = pg.end;
  }
  return last;
}

static void readBook(const String& name) {
  String path = String(DIR_BOOKS) + "/" + name;
  ui::clear(); ui::header("Reader"); ui::text("Opening " + name + "...", 40, 200, 3); show(R_FAST);
  size_t len;
  char* txt = loadBook(path, len);
  if (!txt) { ui::message("Reader", "Could not open " + name + " (file missing, or too big for memory)."); return; }
  loadPositions();
  uint32_t pos = min((uint32_t)len, getPos(name));
  std::vector<uint32_t> back;
  int turns = 0;
  String title = name;
  if (title.endsWith(".txt")) title = title.substring(0, title.length() - 4);
  for (;;) {
    uint8_t sz = cfg.readerSize;
    Page pg = layoutPage(txt, len, pos, sz);
    ui::clear();
    ui::header(title.c_str());
    int pct = len ? (int)((uint64_t)pg.end * 100 / len) : 100;
    ui::footer((String(pct) + "%    DN/OK next   UP back   hold OK menu").c_str());
    int lh = lineHFor(sz), y = ui::HEADER + 10;
    for (auto& l : pg.lines) { ui::text(l, 24, y, sz); y += lh; }
    if (pos >= len) ui::textCentered("~ The End ~", W / 2, H / 2, 4);
    if (++turns % 10 == 0) show(R_FULL); else show(R_FAST);
    if (turns % 5 == 0) setPos(name, pos);

    for (;;) {
      Event e = wait();
      bool next = ((e.type == EV_PRESS || e.type == EV_REPEAT) && (e.btn == BTN_DOWN || e.btn == BTN_OK)) ||
                  (e.type == EV_TAP && e.y > ui::HEADER && e.x >= W / 3);
      bool prev = ((e.type == EV_PRESS || e.type == EV_REPEAT) && e.btn == BTN_UP) ||
                  (e.type == EV_TAP && e.y > ui::HEADER && e.x < W / 3);
      if (next) { if (pg.end < len) { back.push_back(pos); pos = pg.end; } break; }
      if (prev) {
        if (!back.empty()) { pos = back.back(); back.pop_back(); }
        else if (pos > 0) pos = prevPageStart(txt, len, pos, sz);
        else continue;
        break;
      }
      if ((e.type == EV_LONG && e.btn == BTN_OK) || (e.type == EV_TAP && e.y < ui::HEADER)) {
        flushInput();
        const char* sizes[] = {"", "", "small", "medium", "large"};
        int a = ui::menu(title.c_str(), {"Resume", String("Text size: ") + sizes[cfg.readerSize], "Go to %...", "Back to library"});
        if (a == 1) { cfg.readerSize = cfg.readerSize >= 4 ? 2 : cfg.readerSize + 1; settingsSave(); back.clear(); }
        else if (a == 2) {
          int p = pct;
          if (ui::pickNumber("Go to", p, 0, 100, 1, "percent")) {
            uint32_t t = (uint32_t)((uint64_t)len * p / 100);
            while (t > 0 && t < len && txt[t - 1] != ' ' && txt[t - 1] != '\n') t--;
            pos = t; back.clear();
          }
        } else if (a == 3 || a < 0) { setPos(name, pos); free(txt); return; }
        break;
      }
    }
  }
}

void appReader() {
  if (!sdPresent()) { ui::message("Reader", "Books live on the microSD card in /sticky/books."); return; }
  store::ensureDirs();
  {
    // make sure the books folder exists
    if (sdMount()) { if (!SD.exists(DIR_BOOKS)) SD.mkdir(DIR_BOOKS); sdUnmount(); }
  }
  int sel = 0;
  for (;;) {
    std::vector<String> files;
    store::listDir(DIR_BOOKS, files, ".txt");
    std::vector<String> books;
    for (auto& f : files) if (f != "positions.txt") books.push_back(f);
    if (books.empty()) {
      ui::message("Reader", "No books yet. Put .txt files in /sticky/books on the SD card, or upload them with Browser access from Settings.");
      return;
    }
    loadPositions();
    std::vector<String> items;
    for (auto& b : books) {
      size_t sz = store::fileSize((String(DIR_BOOKS) + "/" + b).c_str());
      uint32_t p = getPos(b);
      String n = b.substring(0, b.length() - 4);
      items.push_back(n + (p && sz ? "   " + String((int)min(100ULL, (uint64_t)p * 100 / sz)) + "%" : String("")));
    }
    sel = ui::menu("Reader", items, sel);
    if (sel < 0) return;
    readBook(books[sel]);
  }
}
