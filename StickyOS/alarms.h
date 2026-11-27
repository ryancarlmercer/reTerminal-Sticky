#pragma once
#include <Arduino.h>
#include <vector>
#include <time.h>

// Alarms and reminders. Stored in /sticky/alarms.txt, one per line:
//   on|HH:MM|days|YYYY-MM-DD|label
// days = 7 characters Sun..Sat, a letter = active, '-' = off ("-MTWTF-" = weekdays),
// or "once" for a one-off on the given date.
namespace alarms {
struct Alarm {
  bool on = true;
  uint8_t hour = 7, minute = 0;
  uint8_t days = 0x7F;   // bit 0 = Sunday ... bit 6 = Saturday; 0 = once
  String date;           // YYYY-MM-DD when days == 0
  String label = "Alarm";
};

void load();
void save();
std::vector<Alarm>& list();
time_t nextFire(const Alarm& a, time_t after);       // 0 = never
time_t nextAny(time_t after, String* label = nullptr);
void addOnce(time_t when, const String& label);
String describe(const Alarm& a);                      // "07:00  Mon-Fri  Wake up"

void begin();
void tick();   // checks once a second; rings when due (shows an overlay)
}

void appAlarms();
