#include "power.h"
#include "hw.h"
#include "ui.h"
#include "store.h"
#include "settings.h"
#include "alarms.h"
#include "climate.h"
#include "net.h"
#include "pins.h"
#include <driver/rtc_io.h>

using namespace hw;
using ui::W; using ui::H;

static String nextTodo() {
  std::vector<String> lines;
  if (!store::readLines(DIR_ROOT "/todo.txt", lines)) return "";
  for (auto& l : lines) {
    String s = l; s.trim();
    if (!s.length() || s.startsWith("[x]") || s.startsWith("[X]")) continue;
    if (s.startsWith("[ ]")) s = s.substring(3);
    s.trim();
    return s;
  }
  return "";
}

static void drawFace(const String& todo) {
  static const char* DAYS[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
  static const char* MONTHS[] = {"January", "February", "March", "April", "May", "June", "July",
                                 "August", "September", "October", "November", "December"};
  DateTime d = now();
  ui::clear();
  char hm[8];
  snprintf(hm, sizeof(hm), "%02u:%02u", d.hour, d.minute);
  ui::textCentered(hm, W / 2, 28, 12);
  if (rtcOk()) ui::textCentered(String(DAYS[d.wday % 7]) + " " + String(d.day) + " " + MONTHS[(d.month + 11) % 12] + " " + String(d.year), W / 2, 196, 4);
  else ui::textCentered("Clock not set", W / 2, 196, 4);

  // sensor / battery row
  float t, rh;
  String row;
  if (readClimate(t, rh)) row = climate::fmtTemp(t) + "     " + String((int)lroundf(rh)) + "% RH";
  int b = batteryPercent();
  if (usbPower()) row += String(row.length() ? "     " : "") + "USB power";
  else if (b >= 0) row += String(row.length() ? "     " : "") + "Battery " + String(b) + "%";
  display.drawFastHLine(60, 258, W - 120, TFT_BLACK);
  ui::textCentered(row, W / 2, 272, 3);

  int y = 324;
  String al;
  time_t nx = alarms::nextAny(epochNow(), &al);
  if (nx) {
    DateTime a = toLocal(nx);
    char b2[8]; snprintf(b2, sizeof(b2), "%02u:%02u", a.hour, a.minute);
    String when = (a.day == d.day && a.month == d.month) ? String(b2) : String(DAYS[a.wday % 7]).substring(0, 3) + " " + b2;
    ui::text(ui::fit("Alarm  " + when + "  " + al, W - 80, 3), 40, y, 3);
    y += 40;
  }
  if (todo.length()) ui::text(ui::fit("To-do  " + todo, W - 80, 3), 40, y, 3);
  ui::textCentered("Press any button or tap the screen to wake", W / 2, H - 28, 2);
}

void goToSleep() {
  // Let a background time sync finish first (WiFi cannot run through light sleep).
  uint32_t t0 = millis();
  while (net::syncing() && millis() - t0 < 20000) delay(100);
  net::disconnect();

  if (!cfg.sleepScreen) {
    // No face: still wake for alarms and the climate log.
    for (;;) {
      uint32_t ms = 60000 - (epochNow() % 60) * 1000 + 500;
      if (lightSleep(ms, true) != WAKE_TIMER) return;
      climate::tick();
      alarms::tick();
    }
  }

  holdOrientation(true);
  void* snap = saveScreen();
  String todo = nextTodo();
  drawFace(todo);
  show(R_FULL);
  int updates = 0;
  for (;;) {
    time_t now = epochNow();
    uint32_t ms = (uint32_t)(60 - now % 60) * 1000 + 300;  // just after the next minute
    time_t nx = alarms::nextAny(now);
    if (nx && nx > now && (uint32_t)(nx - now) * 1000 < ms) ms = (uint32_t)(nx - now) * 1000 + 300;
    uint8_t why = lightSleep(ms, true);
    if (why != WAKE_TIMER) break;
    climate::tick();
    alarms::tick();   // rings over the face, then puts the face back
    drawFace(todo);
    if (++updates % 30 == 0) show(R_FULL); else show(R_FAST);
  }
  restoreScreen(snap);
  holdOrientation(false);
}

// =====================================================================
// Power off: leave a "powered off" screen on the e-ink and go into deep
// sleep (a few microamps). Any button press boots the device again.
// The power latch stays held on: releasing it really cuts the battery,
// and then no button can switch the board back on (only USB + reset).
// =====================================================================
void powerOff() {
  if (!ui::confirm("Power off?", "Turn RyanMercerOS off? Alarms and the climate log stop until you turn it back on."))
    return;
  uint32_t t0 = millis();
  while (net::syncing() && millis() - t0 < 10000) delay(100);
  net::disconnect();

  ui::clear();
  ui::textCentered("RyanMercerOS", W / 2, 120, 5);
  ui::textCentered("Powered off", W / 2, 200, 4);
  display.drawFastHLine(160, 268, W - 320, TFT_BLACK);
  ui::textCentered("Press any button to turn on", W / 2, 300, 3);
  show(R_FULL);
  delay(500);
  display.panel().driver().sleep();

  // Wait for every button to be released so the press doesn't wake us at once.
  t0 = millis();
  while ((digitalRead(PIN_BTN_OK) == LOW || digitalRead(PIN_BTN_UP) == LOW ||
          digitalRead(PIN_BTN_DOWN) == LOW) && millis() - t0 < 5000) delay(10);
  delay(100);

  LOG.println("[power] off (deep sleep)");
  LOG.flush();
  digitalWrite(PIN_SD_EN, LOW);
  digitalWrite(PIN_TP_EN, LOW);
  // Keep the power latch driven HIGH through deep sleep.
  digitalWrite(PIN_PWR_HOLD, HIGH);
  digitalWrite(PIN_PWR_LOCK, HIGH);
  gpio_hold_en((gpio_num_t)PIN_PWR_HOLD);
  gpio_hold_en((gpio_num_t)PIN_PWR_LOCK);
  gpio_deep_sleep_hold_en();

  const gpio_num_t btns[] = {(gpio_num_t)PIN_BTN_OK, (gpio_num_t)PIN_BTN_UP, (gpio_num_t)PIN_BTN_DOWN};
  for (gpio_num_t g : btns) { rtc_gpio_pullup_en(g); rtc_gpio_pulldown_dis(g); }
  esp_sleep_enable_ext1_wakeup((1ULL << PIN_BTN_OK) | (1ULL << PIN_BTN_UP) | (1ULL << PIN_BTN_DOWN),
                               ESP_EXT1_WAKEUP_ANY_LOW);
  esp_deep_sleep_start();
}
