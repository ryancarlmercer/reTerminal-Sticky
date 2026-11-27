#pragma once
#include <Arduino.h>

struct Settings {
  uint8_t volume = 6;        // buzzer 0..10
  uint8_t sleepMin = 10;     // auto light-sleep after N idle minutes, 0 = never
  // Morse
  uint8_t wpm = 15;          // character speed
  uint8_t fwpm = 10;         // Farnsworth effective speed (<= wpm)
  uint16_t toneHz = 700;
  bool morseFlash = false;   // also flash on the e-ink (slow!)
  uint8_t kochLevel = 2;
  // Touch mapping
  bool touchSwap = false, touchFlipX = false, touchFlipY = false;
  // Recorder
  uint8_t recGain = 4;
  uint16_t recRate = 16000;
  // Time
  String tz = "UTC0";        // POSIX time zone string
  String tzName = "UTC";
  bool autoSync = true;      // sync the clock over WiFi at boot and daily
  // Sleep screen / climate / reader
  bool sleepScreen = true;   // show a clock face while asleep
  bool useF = false;         // Fahrenheit
  uint8_t readerSize = 3;    // 2 small, 3 medium, 4 large
};

extern Settings cfg;
void settingsLoad();
void settingsSave();
