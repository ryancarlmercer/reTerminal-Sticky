#include "apps.h"
#include "ui.h"
#include "store.h"
#include "settings.h"
#include "net.h"
#include <WiFi.h>
#include <FS.h>
#include <SD.h>
#include <algorithm>

using namespace hw;
using ui::W; using ui::H;

static void setClock() {
  DateTime d = now();
  int v;
  v = d.year;   if (!ui::pickNumber("Year", v, 2024, 2099, 1)) return; d.year = v;
  v = d.month;  if (!ui::pickNumber("Month", v, 1, 12, 1)) return; d.month = v;
  v = d.day;    if (!ui::pickNumber("Day", v, 1, 31, 1)) return; d.day = v;
  v = d.hour;   if (!ui::pickNumber("Hour (24h)", v, 0, 23, 1)) return; d.hour = v;
  v = d.minute; if (!ui::pickNumber("Minute", v, 0, 59, 1)) return; d.minute = v;
  d.second = 0;
  bool ok = setNow(d);
  ui::message("Clock", ok ? "Clock set to " + stamp() + " (" + cfg.tzName + ")" : "No RTC found: time is kept only until power off.", 1800);
}

static void touchTest() {
  if (!touchAvailable()) {
    ui::message("Touch", String("No supported touch controller answered.\nI2C scan: ") + touchName() +
                "\n\nEverything works with the three buttons.");
    return;
  }
  bool full = true;
  int16_t lx = -1, ly = -1, rx = 0, ry = 0;
  for (;;) {
    if (full) {
      ui::clear(); ui::header("Touch test");
      ui::footer("Tap the screen. UP swap XY  DN flip  hold OK save+exit");
      full = false;
    }
    display.fillRect(0, ui::HEADER + 1, W, H - ui::HEADER - ui::FOOTER - 2, TFT_WHITE);
    // targets in the corners
    int tx[4] = {60, W - 60, 60, W - 60}, ty[4] = {100, 100, H - 90, H - 90};
    for (int i = 0; i < 4; i++) { display.drawLine(tx[i] - 20, ty[i], tx[i] + 20, ty[i], TFT_BLACK); display.drawLine(tx[i], ty[i] - 20, tx[i], ty[i] + 20, TFT_BLACK); }
    ui::text(String("Chip: ") + touchName(), 150, 120, 2);
    ui::text(String("swapXY=") + (cfg.touchSwap ? "on" : "off") + "  flipX=" + (cfg.touchFlipX ? "on" : "off") + "  flipY=" + (cfg.touchFlipY ? "on" : "off"), 150, 150, 2);
    ui::text("Raw: " + String(rx) + ", " + String(ry) + "   Mapped: " + String(lx) + ", " + String(ly), 150, 180, 2);
    ui::text("Tap the crosses. The dot should land", 150, 230, 2);
    ui::text("where your finger was.", 150, 255, 2);
    if (lx >= 0) display.fillCircle(lx, ly, 12, TFT_BLACK);
    showRegion(0, ui::HEADER, W, H - ui::HEADER - ui::FOOTER);
    for (;;) {
      Event e = wait();
      if (e.type == EV_TAP) { lx = e.x; ly = e.y; touchLastRaw(rx, ry); break; }
      if (e.type == EV_PRESS && e.btn == BTN_UP) { cfg.touchSwap = !cfg.touchSwap; break; }
      if (e.type == EV_PRESS && e.btn == BTN_DOWN) {
        // cycle flips: none -> X -> Y -> XY
        int f = (cfg.touchFlipX ? 1 : 0) | (cfg.touchFlipY ? 2 : 0);
        f = (f + 1) % 4;
        cfg.touchFlipX = f & 1; cfg.touchFlipY = f & 2;
        break;
      }
      if (e.type == EV_LONG && e.btn == BTN_OK) { settingsSave(); flushInput(); return; }
    }
  }
}

static void sdInfo() {
  String s;
  if (!sdPresent()) s = "No card detected.";
  else if (!sdMount()) s = "Card detected but it could not be mounted.\nFormat it as FAT32 (MBR).";
  else {
    uint64_t total = SD.totalBytes(), used = SD.usedBytes();
    s = "Card size: " + String((uint32_t)(SD.cardSize() / (1024 * 1024))) + " MB\n";
    s += "Used: " + String((uint32_t)(used / (1024 * 1024))) + " MB of " + String((uint32_t)(total / (1024 * 1024))) + " MB\n\n";
    s += "Files live in /sticky:\n  logbook.txt  todo.txt  timers.txt\n  laps.txt  morse_stats.txt  settings.txt\n  rec/*.wav   stories/*.cyoa";
    sdUnmount();
  }
  ui::viewText("microSD", s);
}

// ------------------------------------------------------------------ WiFi / time
struct Zone { const char* name; const char* tz; };
static const Zone ZONES[] = {
  {"UTC", "UTC0"},
  {"US Eastern", "EST5EDT,M3.2.0,M11.1.0"},
  {"US Central", "CST6CDT,M3.2.0,M11.1.0"},
  {"US Mountain", "MST7MDT,M3.2.0,M11.1.0"},
  {"US Arizona", "MST7"},
  {"US Pacific", "PST8PDT,M3.2.0,M11.1.0"},
  {"US Alaska", "AKST9AKDT,M3.2.0,M11.1.0"},
  {"US Hawaii", "HST10"},
  {"Atlantic Canada", "AST4ADT,M3.2.0,M11.1.0"},
  {"UK / Ireland / Portugal", "GMT0BST,M3.5.0/1,M10.5.0"},
  {"Central Europe", "CET-1CEST,M3.5.0,M10.5.0/3"},
  {"Eastern Europe", "EET-2EEST,M3.5.0/3,M10.5.0/4"},
  {"Moscow / Istanbul", "<+03>-3"},
  {"Gulf (Dubai)", "<+04>-4"},
  {"India", "IST-5:30"},
  {"China / Singapore / Perth", "CST-8"},
  {"Japan / Korea", "JST-9"},
  {"Australia East", "AEST-10AEDT,M10.1.0,M4.1.0/3"},
  {"New Zealand", "NZST-12NZDT,M9.5.0,M4.1.0/3"},
  {"Brazil (Sao Paulo)", "<-03>3"},
  {"Mexico City", "CST6"},
};

static void pickZone() {
  std::vector<String> it;
  int cur = 0, n = sizeof(ZONES) / sizeof(ZONES[0]);
  for (int i = 0; i < n; i++) { it.push_back(ZONES[i].name); if (cfg.tz == ZONES[i].tz) cur = i; }
  int r = ui::menu("Time zone", it, cur);
  if (r < 0) return;
  cfg.tz = ZONES[r].tz; cfg.tzName = ZONES[r].name;
  setTimezone(cfg.tz.c_str());
  settingsSave();
}

static void syncNow() {
  if (!net::hasCredentials()) { ui::message("Time sync", "Set up WiFi first."); return; }
  ui::clear(); ui::header("Time sync"); ui::text("Connecting to " + net::ssid() + "...", 40, 200, 3); show(R_FAST);
  bool ok = net::syncTimeNow();
  runTick();  // lets the main task write the new time to the RTC
  ui::message("Time sync", ok ? "Clock set from the internet: " + stamp() + " (" + cfg.tzName + ")"
                              : String("Could not get the time. Check WiFi and try again."), 2500);
}

static void wifiTest() {
  if (!net::hasCredentials()) { ui::message("WiFi", "No network set up yet."); return; }
  ui::clear(); ui::header("WiFi"); ui::text("Connecting to " + net::ssid() + "...", 40, 200, 3); show(R_FAST);
  bool ok = net::connect();
  String ip = net::ip();
  bool synced = ok && net::syncTimeNow();
  net::disconnect();
  runTick();
  String msg;
  if (!ok) msg = "Could not connect. Check the password, and that the network is 2.4 GHz.";
  else {
    msg = "Connected (" + ip + ").";
    msg += synced ? "\nClock set: " + stamp() + " (" + cfg.tzName + ")" : String("\nTime sync failed.");
  }
  ui::message("WiFi", msg);
}

static void wifiSetup() {
  for (;;) {
    String cur = net::hasCredentials() ? net::ssid() : String("(none)");
    int r = ui::menu("WiFi", {"Scan and choose a network", "Type a network name", "Test connection (" + cur + ")",
                             String("Auto time sync: ") + (cfg.autoSync ? "on" : "off"), "Forget " + cur});
    if (r < 0) return;
    if (r == 0) {
      ui::clear(); ui::header("WiFi"); ui::text("Scanning...", 40, 200, 3); show(R_FAST);
      WiFi.mode(WIFI_STA);
      int n = WiFi.scanNetworks();
      std::vector<String> names, items;
      std::vector<bool> open;
      for (int i = 0; i < n; i++) {
        String s = WiFi.SSID(i);
        if (!s.length() || std::find(names.begin(), names.end(), s) != names.end()) continue;
        names.push_back(s);
        open.push_back(WiFi.encryptionType(i) == WIFI_AUTH_OPEN);
        int q = constrain(2 * (WiFi.RSSI(i) + 100), 0, 100);
        items.push_back(s + "   " + String(q) + "%" + (open.back() ? "  (open)" : ""));
      }
      WiFi.scanDelete();
      net::disconnect();
      if (items.empty()) { ui::message("WiFi", "No networks found."); continue; }
      int k = ui::menu("Choose network", items);
      if (k < 0) continue;
      String pass;
      if (!open[k] && !ui::editText(("Password for " + names[k]).c_str(), pass, 64)) continue;
      net::saveCredentials(names[k], pass);
      wifiTest();
    } else if (r == 1) {
      String ssid, pass;
      if (!ui::editText("Network name (SSID)", ssid, 32) || !ssid.length()) continue;
      if (!ui::editText(("Password for " + ssid).c_str(), pass, 64)) continue;
      net::saveCredentials(ssid, pass);
      wifiTest();
    } else if (r == 2) {
      wifiTest();
    } else if (r == 3) {
      cfg.autoSync = !cfg.autoSync;
      settingsSave();
    } else if (r == 4) {
      if (net::hasCredentials() && ui::confirm("Forget WiFi?", "Remove " + net::ssid() + " and its password from this device?")) net::forget();
    }
  }
}

void appSettings() {
  int sel = 0;
  for (;;) {
    std::vector<String> items = {
      "Clock: " + stamp() + (rtcOk() ? "" : "  (not set)"),
      "WiFi network: " + (net::hasCredentials() ? net::ssid() : String("not set")),
      "Time zone: " + cfg.tzName,
      "Sync time now",
      "Browser access (edit files from a computer)",
      "Buzzer volume: " + String(cfg.volume) + (cfg.volume ? "" : " (muted)"),
      "Auto-sleep: " + (cfg.sleepMin ? String(cfg.sleepMin) + " min idle" : String("off")),
      String("Sleep screen: ") + (cfg.sleepScreen ? "clock face" : "off"),
      String("Temperature unit: ") + (cfg.useF ? "Fahrenheit" : "Celsius"),
      String("Touch: ") + (touchAvailable() ? "test / calibrate" : "not detected"),
      "microSD info",
      "Clean screen (full refresh)",
      "About",
    };
    sel = ui::menu("Settings", items, sel);
    if (sel < 0) { settingsSave(); return; }
    int v;
    switch (sel) {
      case 0: setClock(); break;
      case 1: wifiSetup(); break;
      case 2: pickZone(); break;
      case 3: syncNow(); break;
      case 4: appWeb(); break;
      case 5: v = cfg.volume; if (ui::pickNumber("Buzzer volume", v, 0, 10, 1, "0 = mute")) { cfg.volume = v; beep(2000, 150); } break;
      case 6: v = cfg.sleepMin; if (ui::pickNumber("Auto-sleep after", v, 0, 60, 1, "minutes idle (0 = never)")) cfg.sleepMin = v; break;
      case 7: cfg.sleepScreen = !cfg.sleepScreen; break;
      case 8: cfg.useF = !cfg.useF; break;
      case 9: touchTest(); break;
      case 10: sdInfo(); break;
      case 11: ui::clear(); show(R_FULL); display.fillScreen(TFT_BLACK); show(R_FULL); ui::clear(); show(R_FULL); break;
      case 12: ui::viewText("About", "RyanMercerOS 1.1 for reTerminal Sticky\n\n"
                                    "Buttons: UP / DOWN move, OK selects, hold OK goes back. "
                                    "In Morse keying screens OK is the key and holding UP exits.\n\n"
                                    "All your data is plain text on the microSD card under /sticky."); break;
    }
  }
}
