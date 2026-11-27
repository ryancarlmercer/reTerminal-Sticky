// Logbook (timestamped notes) and To-Do list, both plain text on the SD card
// so you can also read and edit them on a computer.
#include "apps.h"
#include "ui.h"
#include "store.h"
#include "alarms.h"

// Set a one-off reminder alarm for a to-do item.
static void remindTask(const String& text) {
  if (!hw::rtcOk()) { ui::message("Reminder", "Set the clock first (Settings), so the reminder rings at the right time."); return; }
  int r = ui::menu("Remind me", {"In 15 minutes", "In 1 hour", "Tonight at 20:00", "Tomorrow at 09:00", "Pick a day and time..."});
  if (r < 0) return;
  time_t now = hw::epochNow(), when = 0;
  hw::DateTime d = hw::toLocal(now);
  if (r == 0) when = now + 15 * 60;
  else if (r == 1) when = now + 3600;
  else if (r == 2) { d.hour = 20; d.minute = 0; d.second = 0; when = hw::fromLocal(d); if (when <= now) when += 86400; }
  else if (r == 3) { d.hour = 9; d.minute = 0; d.second = 0; when = hw::fromLocal(d) + 86400; }
  else {
    int days = 0, h = d.hour, m = 0;
    if (!ui::pickNumber("How many days from today?", days, 0, 365, 1, "days (0 = today)")) return;
    if (!ui::pickNumber("Hour (24 h)", h, 0, 23, 1, "hour")) return;
    if (!ui::pickNumber("Minute", m, 0, 59, 5, "minute")) return;
    d.hour = h; d.minute = m; d.second = 0;
    when = hw::fromLocal(d) + (time_t)days * 86400;
    if (when <= now) { ui::message("Reminder", "That time has already passed."); return; }
  }
  // round to the minute (alarms ring on whole minutes)
  when = (when + 59) / 60 * 60;
  alarms::addOnce(when, "To-do: " + text);
  hw::DateTime w = hw::toLocal(when);
  char b[40];
  snprintf(b, sizeof(b), "%04u-%02u-%02u %02u:%02u", w.year, w.month, w.day, w.hour, w.minute);
  ui::message("Reminder set", String(b) + "\n" + text + "\n\nIt is listed under Alarms & Reminders.", 2500);
}

using namespace hw;

static bool needSd() {
  if (sdPresent()) return true;
  ui::message("No microSD card", "Insert a FAT32-formatted microSD card. Notes and tasks are saved to it.");
  return false;
}

// ================================================================ logbook
// /sticky/logbook.txt   one entry per line:  YYYY-MM-DD HH:MM|text
static const char* LOG_PATH = DIR_ROOT "/logbook.txt";

static String escapeNl(String s) { s.replace("\n", "\\n"); return s; }
static String unescapeNl(String s) { s.replace("\\n", "\n"); return s; }

void appLogbook() {
  if (!needSd()) return;
  int sel = 0;
  for (;;) {
    std::vector<String> lines;
    store::readLines(LOG_PATH, lines);
    std::vector<int> idx;  // newest first
    for (int i = lines.size() - 1; i >= 0; i--) if (lines[i].indexOf('|') > 0) idx.push_back(i);

    std::vector<String> items = {"+ New entry"};
    for (int i : idx) {
      const String& l = lines[i];
      int bar = l.indexOf('|');
      String when = l.substring(5, bar);  // MM-DD HH:MM
      String body = unescapeNl(l.substring(bar + 1)); body.replace("\n", " ");
      items.push_back(when + "  " + body);
    }
    sel = ui::menu(("Logbook (" + String(idx.size()) + ")").c_str(), items, sel);
    if (sel < 0) return;
    if (sel == 0) {
      String t;
      if (ui::editText(("New entry  " + stamp()).c_str(), t, 500) && t.length()) {
        if (!store::appendText(LOG_PATH, stamp() + "|" + escapeNl(t) + "\n")) ui::message("Logbook", "Could not save.");
      }
      continue;
    }
    int li = idx[sel - 1];
    int bar = lines[li].indexOf('|');
    String when = lines[li].substring(0, bar);
    String body = unescapeNl(lines[li].substring(bar + 1));
    int a = ui::menu(when.c_str(), {"Read", "Edit", "Delete"});
    if (a == 0) ui::viewText(when.c_str(), body);
    else if (a == 1) {
      if (ui::editText(("Edit " + when).c_str(), body, 500)) {
        lines[li] = when + "|" + escapeNl(body);
        store::writeLines(LOG_PATH, lines);
      }
    } else if (a == 2 && ui::confirm("Delete entry?", when + "\n" + ui::fit(body, 1400, 3))) {
      lines.erase(lines.begin() + li);
      store::writeLines(LOG_PATH, lines);
      sel = max(0, sel - 1);
    }
  }
}

// ================================================================ to-do
// /sticky/todo.txt   one task per line: "[ ] text" or "[x] text"
static const char* TODO_PATH = DIR_ROOT "/todo.txt";

struct Task { bool done; String text; };

static void loadTasks(std::vector<Task>& t) {
  t.clear();
  std::vector<String> lines;
  store::readLines(TODO_PATH, lines);
  for (auto& l : lines) {
    String s = l; s.trim();
    if (!s.length()) continue;
    if (s.startsWith("[x]") || s.startsWith("[X]")) t.push_back({true, s.substring(3)});
    else if (s.startsWith("[ ]")) t.push_back({false, s.substring(3)});
    else if (s.startsWith("- ")) t.push_back({false, s.substring(2)});
    else t.push_back({false, s});
    t.back().text.trim();
  }
}

static bool saveTasks(const std::vector<Task>& t) {
  std::vector<String> lines;
  for (auto& k : t) lines.push_back(String(k.done ? "[x] " : "[ ] ") + k.text);
  return store::writeLines(TODO_PATH, lines);
}

static void manageTask(std::vector<Task>& tasks) {
  if (tasks.empty()) return;
  std::vector<String> items;
  for (auto& k : tasks) items.push_back(k.text);
  int i = ui::menu("Pick a task", items);
  if (i < 0) return;
  int a = ui::menu(ui::fit(tasks[i].text, 420, 3).c_str(), {"Edit", "Move up", "Move down", "Move to top", "Delete", "Remind me..."});
  if (a == 5) { remindTask(tasks[i].text); return; }
  switch (a) {
    case 0: { String s = tasks[i].text; if (ui::editText("Edit task", s, 120) && s.length()) tasks[i].text = s; break; }
    case 1: if (i > 0) std::swap(tasks[i], tasks[i - 1]); break;
    case 2: if (i + 1 < (int)tasks.size()) std::swap(tasks[i], tasks[i + 1]); break;
    case 3: { Task t = tasks[i]; tasks.erase(tasks.begin() + i); tasks.insert(tasks.begin(), t); break; }
    case 4: if (ui::confirm("Delete task?", tasks[i].text)) tasks.erase(tasks.begin() + i); break;
    default: return;
  }
  saveTasks(tasks);
}

void appTodo() {
  if (!needSd()) return;
  int sel = 0;
  for (;;) {
    std::vector<Task> tasks;
    loadTasks(tasks);
    int open = 0;
    for (auto& k : tasks) if (!k.done) open++;
    std::vector<String> items = {"+ Add task"};
    for (auto& k : tasks) items.push_back(String(k.done ? "[x] " : "[ ] ") + k.text);
    items.push_back("Edit / move / delete...");
    items.push_back("Clear completed");
    sel = ui::menu(("To-Do (" + String(open) + " open)").c_str(), items, sel, "UP/DN move   OK tick / open   hold OK back");
    if (sel < 0) return;
    int n = tasks.size();
    if (sel == 0) {
      String s;
      if (ui::editText("New task", s, 120) && s.length()) {
        tasks.push_back({false, s});
        if (!saveTasks(tasks)) ui::message("To-Do", "Could not save.");
      }
    } else if (sel <= n) {
      tasks[sel - 1].done = !tasks[sel - 1].done;
      if (tasks[sel - 1].done) beep(2400, 30);
      saveTasks(tasks);
    } else if (sel == n + 1) {
      manageTask(tasks);
    } else if (sel == n + 2) {
      int d = n - open;
      if (d && ui::confirm("Clear completed", "Remove " + String(d) + " completed task(s)?")) {
        std::vector<Task> keep;
        for (auto& k : tasks) if (!k.done) keep.push_back(k);
        saveTasks(keep);
        sel = 0;
      }
    }
  }
}
