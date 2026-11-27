#pragma once
#include <Arduino.h>
#include <vector>
#include "hw.h"

// Shared UI widgets. Everything works with the three buttons:
//   UP / DOWN  move      OK  select      hold OK  back
// If touch is detected, tapping a row selects it and tapping the header goes back.
namespace ui {

constexpr int W = 800, H = 480, HEADER = 44, FOOTER = 30;
constexpr uint32_t BLACK = TFT_BLACK, WHITE = TFT_WHITE;

// Text "sizes" map to smooth fonts:
//   2 = FreeSans 9pt   3 = FreeSans 12pt   4 = FreeSans 18pt   5 = FreeSansBold 24pt
//   6+ = large: number strings use the 75 px numeric font (x2 from size 9),
//        other text uses FreeSansBold 24pt scaled by size/5.
// Positions are always the top-left corner of the text.
void setFont(const String& s, uint8_t size);
int textW(const String& s, uint8_t size);   // width in pixels
int lineH(uint8_t size);                     // recommended line height

void clear();
void header(const char* title);
void footer(const char* hint);
void text(const String& s, int x, int y, uint8_t size, bool inverted = false);
void textCentered(const String& s, int cx, int y, uint8_t size, bool inverted = false);
void textRight(const String& s, int rx, int y, uint8_t size, bool inverted = false);
String fit(const String& s, int maxPx, uint8_t size);   // truncate with ".." to fit
void wrap(const String& s, int maxPx, uint8_t size, std::vector<String>& out);

// Returns selected index, or -1 for back.
int menu(const char* title, const std::vector<String>& items, int sel = 0, const char* hint = nullptr);
bool confirm(const char* title, const String& msg);
void message(const char* title, const String& msg, uint32_t autoCloseMs = 0);
void viewText(const char* title, const String& body);
bool pickNumber(const char* title, int& value, int mn, int mx, int step, const char* unit = "");
bool editText(const char* title, String& s, int maxLen = 240);
}
