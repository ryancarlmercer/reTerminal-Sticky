#pragma once
#include <Arduino.h>
#include <vector>
#include <time.h>

// Room temperature / humidity history from the SHT40.
// A reading every 10 minutes is appended to /sticky/climate.csv
// (local time, unix time, temp C, %RH); the last 48 h are kept in RAM.
namespace climate {
struct Sample { time_t t; int16_t t10; uint8_t rh; };  // t10 = 0.1 C
void begin();
void tick();                               // logs when a 10-minute slot comes round
bool current(float& tempC, float& rh);
const std::vector<Sample>& history();
String fmtTemp(float c, bool unit = true); // honours the C/F setting
}

void appClimate();
