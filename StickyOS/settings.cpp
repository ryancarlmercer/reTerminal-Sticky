#include "settings.h"
#include "store.h"
#include <vector>

Settings cfg;
static const char* PATH = DIR_ROOT "/settings.txt";

void settingsLoad() {
  std::vector<String> lines;
  if (!store::readLines(PATH, lines)) return;
  for (auto& l : lines) {
    int eq = l.indexOf('=');
    if (eq < 0) continue;
    String k = l.substring(0, eq); k.trim();
    String sv = l.substring(eq + 1); sv.trim();
    long v = sv.toInt();
    if (k == "tz") cfg.tz = sv;
    else if (k == "tz_name") cfg.tzName = sv;
    else if (k == "auto_sync") cfg.autoSync = v != 0;
    else if (k == "sleep_screen") cfg.sleepScreen = v != 0;
    else if (k == "use_f") cfg.useF = v != 0;
    else if (k == "reader_size") cfg.readerSize = constrain(v, 2, 4);
    else if (k == "volume") cfg.volume = constrain(v, 0, 10);
    else if (k == "sleep_min") cfg.sleepMin = constrain(v, 0, 120);
    else if (k == "wpm") cfg.wpm = constrain(v, 5, 40);
    else if (k == "fwpm") cfg.fwpm = constrain(v, 3, 40);
    else if (k == "tone_hz") cfg.toneHz = constrain(v, 300, 4000);
    else if (k == "morse_flash") cfg.morseFlash = v != 0;
    else if (k == "koch_level") cfg.kochLevel = constrain(v, 2, 43);
    else if (k == "touch_swap") cfg.touchSwap = v != 0;
    else if (k == "touch_flipx") cfg.touchFlipX = v != 0;
    else if (k == "touch_flipy") cfg.touchFlipY = v != 0;
    else if (k == "rec_gain") cfg.recGain = constrain(v, 1, 32);
    else if (k == "rec_rate") cfg.recRate = (v == 8000 || v == 22050 || v == 44100) ? v : 16000;
  }
  if (cfg.fwpm > cfg.wpm) cfg.fwpm = cfg.wpm;
}

void settingsSave() {
  String s;
  s += "volume=" + String(cfg.volume) + "\n";
  s += "sleep_min=" + String(cfg.sleepMin) + "\n";
  s += "wpm=" + String(cfg.wpm) + "\n";
  s += "fwpm=" + String(cfg.fwpm) + "\n";
  s += "tone_hz=" + String(cfg.toneHz) + "\n";
  s += "morse_flash=" + String(cfg.morseFlash ? 1 : 0) + "\n";
  s += "koch_level=" + String(cfg.kochLevel) + "\n";
  s += "touch_swap=" + String(cfg.touchSwap ? 1 : 0) + "\n";
  s += "touch_flipx=" + String(cfg.touchFlipX ? 1 : 0) + "\n";
  s += "touch_flipy=" + String(cfg.touchFlipY ? 1 : 0) + "\n";
  s += "rec_gain=" + String(cfg.recGain) + "\n";
  s += "rec_rate=" + String(cfg.recRate) + "\n";
  s += "tz=" + cfg.tz + "\n";
  s += "tz_name=" + cfg.tzName + "\n";
  s += "auto_sync=" + String(cfg.autoSync ? 1 : 0) + "\n";
  s += "sleep_screen=" + String(cfg.sleepScreen ? 1 : 0) + "\n";
  s += "use_f=" + String(cfg.useF ? 1 : 0) + "\n";
  s += "reader_size=" + String(cfg.readerSize) + "\n";
  store::writeText(PATH, s);
}
