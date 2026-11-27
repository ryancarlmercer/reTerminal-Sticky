// Choose-your-own-adventure engine. Stories are .cyoa text files in
// /sticky/stories on the SD card (format: /sticky/stories/FORMAT.txt).
// Progress, flags and discovered endings are saved per story in /sticky/stories/saves.
#include "apps.h"
#include "ui.h"
#include "store.h"
#include "stories_data.h"
#include <algorithm>
#include <functional>
#include <FS.h>
#include <SD.h>

using namespace hw;
using ui::W; using ui::H;

struct Choice { String text, target, cond; bool neg = false; };
struct Node {
  String id, body;
  std::vector<Choice> choices;
  std::vector<String> sets, clears;
  bool end = false;
  String endType;
};
struct Story {
  String file, title, blurb, start;
  std::vector<Node> nodes;
  int find(const String& id) const {
    for (size_t i = 0; i < nodes.size(); i++) if (nodes[i].id == id) return i;
    return -1;
  }
  int endings() const { int n = 0; for (auto& x : nodes) if (x.end) n++; return n; }
};
struct Save { String node; std::vector<String> flags, endings; };

// ------------------------------------------------------------------ install built-ins
void storiesInstallDefaults() {
  if (!sdPresent()) return;
  store::ensureDirs();
  for (int i = 0; i < BUILTIN_STORY_COUNT; i++) {
    String p = String(DIR_STORIES) + "/" + BUILTIN_STORIES[i].file;
    if (!store::exists(p.c_str())) store::writeText(p.c_str(), BUILTIN_STORIES[i].text);
  }
  String fmt = String(DIR_STORIES) + "/FORMAT.txt";
  if (!store::exists(fmt.c_str())) store::writeText(fmt.c_str(), BUILTIN_FORMAT);
}

// ------------------------------------------------------------------ parsing
static void forEachLine(const String& all, std::function<bool(String&)> fn) {
  int start = 0, n = all.length();
  while (start < n) {
    int nl = all.indexOf('\n', start);
    if (nl < 0) nl = n;
    String ln = all.substring(start, nl);
    if (ln.endsWith("\r")) ln.remove(ln.length() - 1);
    if (!fn(ln)) return;
    start = nl + 1;
  }
}

static bool parseStory(const String& all, Story& s) {
  s.nodes.clear();
  Node* cur = nullptr;
  bool pendingPara = false;
  forEachLine(all, [&](String& ln) {
    String t = ln; t.trim();
    if (t.startsWith("//")) return true;
    if (t.startsWith("#")) {
      s.nodes.emplace_back();
      cur = &s.nodes.back();
      cur->id = t.substring(1); cur->id.trim();
      pendingPara = false;
      return true;
    }
    if (!cur) {
      if (t.startsWith("TITLE:")) { s.title = t.substring(6); s.title.trim(); }
      else if (t.startsWith("BLURB:")) { s.blurb = t.substring(6); s.blurb.trim(); }
      else if (t.startsWith("START:")) { s.start = t.substring(6); s.start.trim(); }
      return true;
    }
    if (t.startsWith("* ") || t.startsWith("*{") || t == "*") {
      Choice c;
      String r = t.substring(1); r.trim();
      if (r.startsWith("{")) {
        int close = r.indexOf('}');
        if (close > 0) {
          c.cond = r.substring(1, close); c.cond.trim();
          if (c.cond.startsWith("!")) { c.neg = true; c.cond = c.cond.substring(1); }
          r = r.substring(close + 1); r.trim();
        }
      }
      int arrow = r.lastIndexOf("->");
      if (arrow < 0) return true;
      c.text = r.substring(0, arrow); c.text.trim();
      c.target = r.substring(arrow + 2); c.target.trim();
      cur->choices.push_back(c);
      return true;
    }
    if (t.startsWith("~set ")) { String f = t.substring(5); f.trim(); cur->sets.push_back(f); return true; }
    if (t.startsWith("~clear ")) { String f = t.substring(7); f.trim(); cur->clears.push_back(f); return true; }
    if (t == "END" || t.startsWith("END ")) {
      cur->end = true;
      cur->endType = t.length() > 4 ? t.substring(4) : String("");
      cur->endType.trim();
      return true;
    }
    if (t.length() == 0) { if (cur->body.length()) pendingPara = true; return true; }
    if (pendingPara) { cur->body += "\n\n"; pendingPara = false; }
    else if (cur->body.length()) cur->body += " ";
    cur->body += t;
    return true;
  });
  if (!s.start.length() && !s.nodes.empty()) s.start = s.nodes[0].id;
  if (!s.title.length()) s.title = s.file;
  return !s.nodes.empty();
}

static void readHeader(const String& path, String& title, String& blurb) {
  // Read only the top of the file for the library listing.
  title = ""; blurb = "";
  if (!sdMount()) return;
  File f = SD.open(path.c_str(), FILE_READ);
  if (f) {
    for (int i = 0; i < 20 && f.available(); i++) {
      String l = f.readStringUntil('\n'); l.trim();
      if (l.startsWith("#")) break;
      if (l.startsWith("TITLE:")) { title = l.substring(6); title.trim(); }
      if (l.startsWith("BLURB:")) { blurb = l.substring(6); blurb.trim(); }
    }
    f.close();
  }
  sdUnmount();
}

// ------------------------------------------------------------------ saves
static String savePath(const String& file) {
  String b = file;
  int dot = b.lastIndexOf('.');
  if (dot > 0) b = b.substring(0, dot);
  return String(DIR_SAVES) + "/" + b + ".sav";
}

static void splitCsv(const String& s, std::vector<String>& out) {
  out.clear();
  int st = 0;
  while (st < (int)s.length()) {
    int c = s.indexOf(',', st);
    if (c < 0) c = s.length();
    String v = s.substring(st, c); v.trim();
    if (v.length()) out.push_back(v);
    st = c + 1;
  }
}
static String joinCsv(const std::vector<String>& v) {
  String s;
  for (size_t i = 0; i < v.size(); i++) { if (i) s += ","; s += v[i]; }
  return s;
}

static bool loadSave(const String& file, Save& sv) {
  sv = Save();
  std::vector<String> lines;
  if (!store::readLines(savePath(file).c_str(), lines)) return false;
  for (auto& l : lines) {
    if (l.startsWith("node=")) sv.node = l.substring(5);
    else if (l.startsWith("flags=")) splitCsv(l.substring(6), sv.flags);
    else if (l.startsWith("endings=")) splitCsv(l.substring(8), sv.endings);
  }
  return true;
}
static void writeSave(const String& file, const Save& sv) {
  store::writeText(savePath(file).c_str(),
                   "node=" + sv.node + "\nflags=" + joinCsv(sv.flags) + "\nendings=" + joinCsv(sv.endings) + "\n");
}

static bool hasFlag(const Save& sv, const String& f) {
  return std::find(sv.flags.begin(), sv.flags.end(), f) != sv.flags.end();
}

// ------------------------------------------------------------------ reader
struct Line { String text; int choice; };  // choice = -1 for body text

static constexpr uint8_t TS = 3;                  // text size
static constexpr int LH = 30;                     // line height
static constexpr int TOP = ui::HEADER + 12;
static const int PER_PAGE = (H - ui::HEADER - ui::FOOTER - 18) / LH;
static const int TEXT_W = W - 44;

// Returns: 0 = continue to next node, 1 = back to library
static int showNode(const Story& st, const Node& n, Save& sv, String& nextId) {
  // visible choices
  std::vector<Choice> vis;
  if (n.end) {
    vis.push_back({"Play again", "__restart", "", false});
    vis.push_back({"Back to library", "__library", "", false});
  } else {
    for (auto& c : n.choices) {
      if (c.cond.length() && hasFlag(sv, c.cond) == c.neg) continue;
      vis.push_back(c);
    }
    if (vis.empty()) vis.push_back({"(the story ends here)", "__library", "", false});
  }

  // layout: body lines, then choices kept together on the last page(s)
  std::vector<Line> lines;
  std::vector<String> w;
  String body = n.body;
  if (n.end) {
    String et = n.endType; et.toLowerCase();
    body += "\n\n      ~ THE END ~";
    if (et.length()) body += "\n      (" + et + " ending)";
    int found = sv.endings.size(), total = st.endings();
    body += "\n      Endings found: " + String(found) + " of " + String(total);
  }
  ui::wrap(body, TEXT_W, TS, w);
  for (auto& s : w) lines.push_back({s, -1});
  std::vector<std::vector<String>> cw(vis.size());
  int choiceLines = 0;
  for (size_t i = 0; i < vis.size(); i++) {
    ui::wrap(String(i + 1) + ". " + vis[i].text, TEXT_W - 24, TS, cw[i]);
    choiceLines += cw[i].size();
  }
  int used = lines.size() % PER_PAGE;
  if (used && used + 1 + choiceLines > PER_PAGE) {
    while (lines.size() % PER_PAGE) lines.push_back({"", -1});
  } else if (lines.size()) {
    lines.push_back({"", -1});
  }
  for (size_t i = 0; i < vis.size(); i++)
    for (size_t k = 0; k < cw[i].size(); k++) lines.push_back({String(k ? "   " : "") + cw[i][k], (int)i});

  int pages = (lines.size() + PER_PAGE - 1) / PER_PAGE;
  int page = 0, sel = 0;
  auto choicesOnPage = [&](int p) {
    for (int i = p * PER_PAGE; i < min((int)lines.size(), (p + 1) * PER_PAGE); i++) if (lines[i].choice >= 0) return true;
    return false;
  };

  bool full = true;
  for (;;) {
    bool hasCh = choicesOnPage(page);
    if (full) {
      ui::clear();
      ui::header(st.title.c_str());
      ui::footer(hasCh ? "UP/DN choose   OK go   hold OK menu" : "DN/OK next page   UP back   hold OK menu");
    } else {
      display.fillRect(0, ui::HEADER, W, H - ui::HEADER - ui::FOOTER, TFT_WHITE);
    }
    for (int r = 0; r < PER_PAGE; r++) {
      int i = page * PER_PAGE + r;
      if (i >= (int)lines.size()) break;
      int y = TOP + r * LH;
      bool s = lines[i].choice >= 0 && lines[i].choice == sel;
      if (s) display.fillRect(14, y - 3, W - 28, LH, TFT_BLACK);
      ui::text(lines[i].text, 22, y, TS, s);
    }
    if (pages > 1) {
      String p = String(page + 1) + "/" + String(pages);
      ui::textRight(p, W - 16, H - ui::FOOTER - 24, 2);
    }
    if (full) show(R_FAST); else showRegion(0, ui::HEADER, W, H - ui::HEADER - ui::FOOTER);
    full = false;

    for (;;) {
      Event e = wait();
      bool up = (e.type == EV_PRESS || e.type == EV_REPEAT) && e.btn == BTN_UP;
      bool dn = (e.type == EV_PRESS || e.type == EV_REPEAT) && e.btn == BTN_DOWN;
      bool ok = e.type == EV_PRESS && e.btn == BTN_OK;
      if ((e.type == EV_LONG && e.btn == BTN_OK) || (e.type == EV_TAP && e.y < ui::HEADER)) {
        flushInput();
        int a = ui::menu(st.title.c_str(), {"Resume", "Restart story", "Save & back to library"});
        if (a == 1 && ui::confirm("Restart?", "Start " + st.title + " from the beginning? Endings found are kept.")) { nextId = "__restart"; return 0; }
        if (a == 2 || a < 0) return 1;  // hold OK again = save and leave
        full = true; break;
      }
      if (e.type == EV_TAP) {
        int r = (e.y - TOP + 3) / LH, i = page * PER_PAGE + r;
        if (r >= 0 && r < PER_PAGE && i < (int)lines.size() && lines[i].choice >= 0) { nextId = vis[lines[i].choice].target; return 0; }
        if (e.y > H / 2 && page < pages - 1) { page++; full = choicesOnPage(page) != hasCh; break; }
        if (e.y <= H / 2 && page > 0) { page--; full = choicesOnPage(page) != hasCh; break; }
        continue;
      }
      if (!hasCh) {
        if ((dn || ok) && page < pages - 1) { page++; full = choicesOnPage(page); break; }
        if (up && page > 0) { page--; break; }
        continue;
      }
      // page with choices
      if (ok) { nextId = vis[sel].target; return 0; }
      if (dn) {
        if (sel + 1 < (int)vis.size()) { sel++; }
        else sel = 0;
        // move to the page the selection is on
        for (int i = 0; i < (int)lines.size(); i++) if (lines[i].choice == sel) { int p = i / PER_PAGE; if (p != page) { page = p; } break; }
        break;
      }
      if (up) {
        if (sel > 0) {
          sel--;
          for (int i = 0; i < (int)lines.size(); i++) if (lines[i].choice == sel) { page = i / PER_PAGE; break; }
        } else if (page > 0) { page--; full = !choicesOnPage(page); }
        else sel = vis.size() - 1;
        break;
      }
    }
  }
}

static void enterNode(const Node& n, Save& sv) {
  for (auto& f : n.sets) if (!hasFlag(sv, f)) sv.flags.push_back(f);
  for (auto& f : n.clears) sv.flags.erase(std::remove(sv.flags.begin(), sv.flags.end(), f), sv.flags.end());
  if (n.end && std::find(sv.endings.begin(), sv.endings.end(), n.id) == sv.endings.end()) sv.endings.push_back(n.id);
}

static void playStory(const String& file, bool fresh) {
  String path = String(DIR_STORIES) + "/" + file;
  ui::clear(); ui::header("Stories"); ui::text("Opening story...", 40, 200, 3); show(R_FAST);
  String all;
  Story st; st.file = file;
  if (!store::readText(path.c_str(), all) || !parseStory(all, st)) { ui::message("Stories", "Could not read " + file); return; }
  all = String();  // free

  Save sv;
  loadSave(file, sv);
  if (fresh || st.find(sv.node) < 0) { sv.node = st.start; sv.flags.clear(); }
  int ni = st.find(sv.node);
  if (ni < 0) { ui::message("Stories", "Start node '" + st.start + "' not found."); return; }
  if (fresh) { enterNode(st.nodes[ni], sv); writeSave(file, sv); }

  int turns = 0;
  for (;;) {
    const Node& n = st.nodes[ni];
    String next;
    if (++turns % 8 == 0) show(R_FULL);  // clear e-ink ghosting now and then
    int r = showNode(st, n, sv, next);
    if (r == 1 || next == "__library") { writeSave(file, sv); return; }
    if (next == "__restart") {
      sv.flags.clear();
      ni = st.find(st.start);
    } else {
      int k = st.find(next);
      if (k < 0) { ui::message("Story error", "Missing node: " + next); continue; }
      ni = k;
    }
    sv.node = st.nodes[ni].id;
    enterNode(st.nodes[ni], sv);
    writeSave(file, sv);
  }
}

void appStories() {
  if (!sdPresent()) {
    ui::message("Stories", "Stories live on the microSD card. Insert a card and the built-in stories will be copied to /sticky/stories.");
    return;
  }
  storiesInstallDefaults();
  int sel = 0;
  for (;;) {
    std::vector<String> files;
    store::listDir(DIR_STORIES, files, ".cyoa");
    if (files.empty()) { ui::message("Stories", "No .cyoa files in /sticky/stories."); return; }
    std::vector<String> items, titles, blurbs;
    for (auto& f : files) {
      String t, b;
      readHeader(String(DIR_STORIES) + "/" + f, t, b);
      if (!t.length()) t = f;
      Save sv;
      bool has = loadSave(f, sv);
      String extra = has && sv.endings.size() ? "  [" + String(sv.endings.size()) + " end]" : "";
      items.push_back(t + extra);
      titles.push_back(t); blurbs.push_back(b);
    }
    sel = ui::menu("Stories", items, sel);
    if (sel < 0) return;
    Save sv;
    bool has = loadSave(files[sel], sv) && sv.node.length();
    std::vector<String> acts;
    if (has) acts.push_back("Continue");
    acts.push_back("New game");
    acts.push_back("About this story");
    int a = ui::menu(titles[sel].c_str(), acts);
    if (a < 0) continue;
    String act = acts[a];
    if (act == "Continue") playStory(files[sel], false);
    else if (act == "New game") {
      if (!has || ui::confirm("New game?", "Start over? Your current place is lost but endings found are kept.")) playStory(files[sel], true);
    } else {
      String about = blurbs[sel] + "\n\nFile: " + files[sel];
      if (sv.endings.size()) about += "\nEndings found: " + String(sv.endings.size());
      ui::viewText(titles[sel].c_str(), about);
    }
  }
}
