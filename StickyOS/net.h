#pragma once
#include <Arduino.h>

// WiFi + internet time. Credentials live in the ESP32's internal flash (NVS),
// not on the SD card, so they don't travel with the card.
namespace net {
bool hasCredentials();
String ssid();
void saveCredentials(const String& ssid, const String& pass);
void forget();

bool connect(uint32_t timeoutMs = 12000);   // blocking; true when connected
void disconnect();                          // WiFi off (saves battery)
bool connected();
String ip();

// Blocking NTP sync (connects if needed). Returns true when the clock was set.
bool syncTimeNow(uint32_t timeoutMs = 15000);
// Background sync: connect, set the clock, disconnect. Safe to call anytime.
void syncTimeBackground();
bool syncing();
time_t lastSync();   // 0 if never synced this boot
// Called once a second from the app tick: re-syncs every 24 h when enabled.
void tick();
}
