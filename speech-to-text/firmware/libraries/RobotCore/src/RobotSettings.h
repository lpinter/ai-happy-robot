// Settings you can change by voice, kept in the ESP32's flash (see RobotSettings.cpp).
#pragma once
#include <Arduino.h>

extern volatile float volumeNow, pauseNow, followUpNow, wakeLevelNow;

struct Setting { const char* name; const char* label; volatile float* value; float def, lo, hi; bool onOff; };
// name: at most 15 characters (NVS key); label: at most 21, for a "show settings" screen
extern Setting SETTINGS[];
extern const int SETTINGS_COUNT;

void loadSettings();
String settingsHeader();
void applySettings(const String& list);
void formatValue(char* out, size_t n, bool onOff, float v);
