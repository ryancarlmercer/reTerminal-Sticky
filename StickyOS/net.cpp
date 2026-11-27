#include "net.h"
#include "hw.h"
#include "settings.h"
#include <WiFi.h>
#include <Preferences.h>
#include "esp_sntp.h"

namespace net {

static Preferences prefs;
static volatile bool bgRunning = false;
static volatile time_t lastOk = 0;
static uint32_t lastAttemptMs = 0;
static bool attemptedThisBoot = false;

static String getPref(const char* key) {
  prefs.begin("net", true);
  String v = prefs.getString(key, "");
  prefs.end();
  return v;
}

bool hasCredentials() { return getPref("ssid").length() > 0; }
String ssid() { return getPref("ssid"); }

void saveCredentials(const String& s, const String& p) {
  prefs.begin("net", false);
  prefs.putString("ssid", s);
  prefs.putString("pass", p);
  prefs.end();
}

void forget() {
  prefs.begin("net", false);
  prefs.clear();
  prefs.end();
  disconnect();
}

bool connected() { return WiFi.status() == WL_CONNECTED; }
String ip() { return connected() ? WiFi.localIP().toString() : String(""); }

bool connect(uint32_t timeoutMs) {
  if (connected()) return true;
  String s = getPref("ssid"), p = getPref("pass");
  if (!s.length()) return false;
  WiFi.mode(WIFI_STA);
  WiFi.setHostname("sticky");
  WiFi.begin(s.c_str(), p.c_str());
  uint32_t t0 = millis();
  while (!connected() && millis() - t0 < timeoutMs) delay(100);
  return connected();
}

void disconnect() {
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
}

static bool doSync(uint32_t timeoutMs) {
  bool wasConnected = connected();
  if (!connect()) return false;
  sntp_set_sync_status(SNTP_SYNC_STATUS_RESET);
  configTzTime(cfg.tz.c_str(), "pool.ntp.org", "time.google.com", "time.nist.gov");
  uint32_t t0 = millis();
  bool ok = false;
  while (millis() - t0 < timeoutMs) {
    if (sntp_get_sync_status() == SNTP_SYNC_STATUS_COMPLETED && time(nullptr) > 1700000000) { ok = true; break; }
    delay(100);
  }
  if (ok) {
    lastOk = time(nullptr);
    hw::requestRtcWrite();  // RTC is written on the main task (shared I2C bus)
  }
  if (!wasConnected) disconnect();
  return ok;
}

bool syncTimeNow(uint32_t timeoutMs) {
  if (bgRunning) { while (bgRunning) delay(50); return lastOk != 0; }
  return doSync(timeoutMs);
}

static void bgTask(void*) {
  doSync(15000);
  bgRunning = false;
  vTaskDelete(nullptr);
}

void syncTimeBackground() {
  if (bgRunning || !hasCredentials()) return;
  bgRunning = true;
  lastAttemptMs = millis();
  xTaskCreatePinnedToCore(bgTask, "ntp", 6144, nullptr, 1, nullptr, 0);
}

bool syncing() { return bgRunning; }
time_t lastSync() { return lastOk; }

void tick() {
  if (!cfg.autoSync || !hasCredentials() || bgRunning) return;
  uint32_t ms = millis();
  if (!attemptedThisBoot) { attemptedThisBoot = true; syncTimeBackground(); return; }
  // Daily, or retry hourly after a failure.
  uint32_t gap = lastOk ? 24UL * 3600 * 1000 : 3600UL * 1000;
  if (ms - lastAttemptMs > gap) syncTimeBackground();
}

}  // namespace net
