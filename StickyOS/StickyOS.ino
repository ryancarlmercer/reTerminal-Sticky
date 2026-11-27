/*
 * RyanMercerOS - custom firmware for the Seeed reTerminal Sticky
 *
 * Apps: Timer & Stopwatch, Alarms, Morse Trainer, Logbook, To-Do, Audio Recorder,
 *       Stories, Reader, Climate, Settings (WiFi, time zone, browser access).
 *
 * Build: see README.md (tools\build.ps1). Board XIAO_ESP32S3, PSRAM = OPI,
 * library Seeed_GFX2 (patched by tools/patch_seeed_gfx2.py for ESP32 core 4.x).
 */
#include "hw.h"
#include "ui.h"
#include "store.h"
#include "settings.h"
#include "apps.h"
#include "alarms.h"
#include "climate.h"
#include "net.h"
#include "power.h"

// Runs about once a second whenever the UI is waiting for input.
static void appTick() {
  net::tick();
  climate::tick();
  alarms::tick();
}

void setup() {
  hw::begin();
  settingsLoad();
  hw::setTimezone(cfg.tz.c_str());
  if (hw::sdPresent()) {
    store::ensureDirs();
    storiesInstallDefaults();
  }
  alarms::begin();
  climate::begin();
  hw::setTickHook(appTick);
  hw::setSleepHook(goToSleep);

  LOG.printf("\n[RyanMercerOS] boot ok  psram=%u KB  display=%s\n",
             (unsigned)(ESP.getPsramSize() / 1024),
             display.driverPtr() ? display.driverPtr()->name() : "none");
  LOG.printf("[RyanMercerOS] sd=%s  clock=%s  local=%s (%s)  battery=%d%%  usb=%d  wifi=%s\n",
             hw::sdPresent() ? "present" : "none",
             hw::rtcOk() ? "ok" : "not-set", hw::stamp().c_str(), cfg.tzName.c_str(),
             hw::batteryPercent(), hw::usbPower(), net::hasCredentials() ? "configured" : "not set");
  LOG.printf("[RyanMercerOS] touch=%s\n", hw::touchName());

  // Clean start for the e-ink.
  ui::clear();
  hw::show(hw::R_FULL);
  if (!hw::sdPresent()) {
    ui::message("No microSD card",
                "The timer and Morse trainer work without a card. The logbook, to-do list, "
                "alarms, recorder, stories and reader need a FAT32 microSD card.");
  } else if (!hw::rtcOk() && !net::hasCredentials()) {
    ui::message("Set the clock", "The clock is not set. Go to Settings > WiFi network (sets it automatically) or Settings > Clock.", 4000);
  }
}

void loop() {
  static int sel = 0;
  std::vector<String> items = {
    "Timer & Stopwatch",
    "Alarms & Reminders",
    "Morse Trainer",
    "Logbook",
    "To-Do List",
    "Audio Recorder",
    "Stories",
    "Reader",
    "Climate",
    "Settings",
    "Sleep now",
    "Power off",
  };
  int r = ui::menu("RyanMercerOS", items, sel, "UP/DN move   OK open   (any button wakes)");
  if (r < 0) return;
  sel = r;
  switch (r) {
    case 0: appTimer(); break;
    case 1: appAlarms(); break;
    case 2: appMorse(); break;
    case 3: appLogbook(); break;
    case 4: appTodo(); break;
    case 5: appRecorder(); break;
    case 6: appStories(); break;
    case 7: appReader(); break;
    case 8: appClimate(); break;
    case 9: appSettings(); break;
    case 10: goToSleep(); break;
    case 11: powerOff(); break;
  }
}
