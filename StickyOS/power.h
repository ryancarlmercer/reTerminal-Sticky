#pragma once

// Sleep with a clock face. The face updates once a minute, alarms still ring,
// the climate log keeps running, and any button or a tap wakes the device back
// to exactly the screen it was on.
void goToSleep();

// Show a "powered off" screen and cut power (deep sleep when on USB).
void powerOff();
