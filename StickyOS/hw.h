#pragma once
#include <Arduino.h>
#include <Seeed_GFX.h>
#include <time.h>

extern Seeed_GFX display;

// Debug log: the CH343 USB-serial chip is wired to UART1 on GPIO44 (RX) / GPIO43 (TX).
#define LOG Serial1

namespace hw {

// ---------- input ----------
enum Btn : uint8_t { BTN_OK = 0, BTN_UP = 1, BTN_DOWN = 2, BTN_TOUCH = 3 };

enum EvType : uint8_t {
  EV_NONE = 0,
  EV_KEYDOWN,   // raw press edge (t = exact time from interrupt)
  EV_KEYUP,     // raw release edge (dur = how long it was held)
  EV_PRESS,     // short press, sent on release (t = time it went down)
  EV_LONG,      // held >= LONG_MS (sent once while still held)
  EV_REPEAT,    // auto-repeat while still held after EV_LONG
  EV_TAP        // touch tap (x, y in screen coordinates)
};

struct Event {
  EvType type = EV_NONE;
  uint8_t btn = 0;
  uint32_t t = 0;
  uint32_t dur = 0;
  int16_t x = 0, y = 0;
};

constexpr uint32_t LONG_MS = 650;

void begin();
bool poll(Event& e);                 // non-blocking
Event wait(uint32_t timeoutMs = 0);  // 0 = forever. Returns EV_NONE on timeout.
void flushInput();
bool isDown(uint8_t btn);
void keepAwake(bool on);             // block auto-sleep (timers, recording)
void sleepNow();                     // light sleep until any button or touch
enum Wake : uint8_t { WAKE_TIMER = 0, WAKE_BUTTON = 1, WAKE_TOUCH = 2 };
uint8_t lightSleep(uint32_t ms, bool touchWake);  // ms = 0: no timer
// Called about once a second from wait() (alarms, climate log, time sync).
void setTickHook(void (*fn)());
void runTick();
// Called instead of sleepNow() when auto-sleep kicks in (sleep screen).
void setSleepHook(void (*fn)());

// Straight-key sidetone: when on, a background task mirrors the OK button
// to the buzzer with ~1 ms latency even while the display is refreshing.
void sidetone(bool on);

// ---------- buzzer ----------
void toneOn(uint16_t freq);
void toneOff();
void beep(uint16_t freq, uint16_t ms);
void click();

// ---------- display ----------
enum Refresh : uint8_t { R_FULL, R_FAST };
void show(Refresh r = R_FAST);
void showRegion(int x, int y, int w, int h);
void setGhostLimit(int partialsBeforeFull);  // default 40

// ---------- SD ----------
bool sdPresent();
bool sdMount();     // nestable; returns false if no card / mount failed
void sdUnmount();
bool sdMounted();

// ---------- clock ----------
struct DateTime {
  uint16_t year = 2026;
  uint8_t month = 1, day = 1, hour = 0, minute = 0, second = 0;
  uint8_t wday = 0;  // 0 = Sunday (filled by toLocal/now)
};
bool rtcOk();                          // true once the clock has been set
DateTime now();                        // local time
bool setNow(const DateTime& local);    // set from local time (also writes the RTC)
time_t epochNow();                     // UTC seconds
DateTime toLocal(time_t t);
time_t fromLocal(const DateTime& d);
void setTimezone(const char* posixTz);
void requestRtcWrite();                // e.g. after NTP: RTC is updated on the main task
String stamp();       // "YYYY-MM-DD HH:MM" local
String clockHM();     // "HH:MM" local

// ---------- power ----------
int batteryPercent(); // -1 if unknown
bool usbPower();

// ---------- sensors ----------
bool readClimate(float& tempC, float& rh);   // SHT40

// ---------- screen snapshots (for overlays) ----------
void* saveScreen();
void restoreScreen(void* snap);   // refreshes and frees the snapshot
void holdOrientation(bool on);    // pause auto-flip (e.g. during an overlay)
bool isFlipped();

// ---------- touch ----------
bool touchAvailable();
const char* touchName();
bool touchRawRead(int16_t& x, int16_t& y);  // raw, unmapped
void touchLastRaw(int16_t& x, int16_t& y);  // raw coords of the last touch
}
