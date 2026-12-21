// Settings you can change by voice.
// "Happy, speak a bit quieter", "Happy, wait longer before you answer", "Happy, be less sensitive":
// the AI adds [SET: volume=50] to its answer, the server sends it in the X-Robot-Set header, and
// the robot saves the new value in its flash (NVS, via the Preferences library). Saved values are kept
// after a restart and after uploading a new sketch (unless "Erase All Flash Before Sketch Upload" is
// on). "Happy, reset your settings" goes back to the defaults: the robot's volume and minLevel, SILENCE_MS, ...
// Every request tells the server the current values and their ranges (X-Robot-Settings), so the AI
// knows what "a bit louder" means. The server's log and the Serial Monitor show every change.
// To add a setting: a volatile float here, a row in SETTINGS[] (with a label of at most 21 characters
// for the display), and a line in SETTING_HELP in stt_server.py (that's what tells the AI what the
// setting does).
#include "RobotInternal.h"
#include <Preferences.h>

volatile float volumeNow, pauseNow, followUpNow, wakeLevelNow;
// volume and wake_level: this robot's own defaults (RobotConfig) come in loadSettings
Setting SETTINGS[] = {
  {"volume",     "volume",     &volumeNow,    70,                     0,                  100,  false},  // %
  {"pause",      "pause - s wait fr you",      &pauseNow,     SILENCE_MS / 1000.0f,   0.3f,               3,    false},  // s of quiet that end a recording: the robot answers this much later
  {"follow_up",  "follow up - s no wake",  &followUpNow,  FOLLOW_UP_MS / 1000.0f, 0,                  60,   false},  // s to reply without the name
  {"wake_level", "wake level - mic sens", &wakeLevelNow, 300,                    END_MIN_LEVEL + 50, 1500, false},  // loudness that starts a recording
};
const int SETTINGS_COUNT = sizeof(SETTINGS) / sizeof(SETTINGS[0]);
static Preferences prefs;        // its flash folder is called "happy" on every robot, so saved settings survive
bool prefsOk = false;            // false = no flash storage: changes work until the next restart

// Loads the saved settings (or the defaults) at start-up and prints them.
void loadSettings() {
  for (Setting& s : SETTINGS) {
    if (!strcmp(s.name, "volume")) s.def = robotConfig.volume;
    if (!strcmp(s.name, "wake_level")) s.def = robotConfig.minLevel;
  }
  prefsOk = prefs.begin("happy", false);
  if (!prefsOk) Serial.println("Settings: flash storage not available - using the defaults, changes won't be kept.");
  String list;
  char buf[48];
  for (const Setting& s : SETTINGS) {
    // a saved value outside the range (the range was made smaller since) doesn't count: use the default
    float v = prefsOk && prefs.isKey(s.name) ? prefs.getFloat(s.name, s.def) : NAN;
    bool saved = v >= s.lo && v <= s.hi;   // false for NAN
    *s.value = saved ? v : s.def;
    snprintf(buf, sizeof(buf), "  %s %g%s", s.name, (double)*s.value, saved ? "*" : "");
    list += buf;
  }
  Serial.printf("Settings (* = changed by voice):%s\n", list.c_str());
}

// "volume=70/0-100,pause=1.2/0.3-3,...": the current values and ranges, for the server.
String settingsHeader() {
  String h;
  char buf[64];
  for (const Setting& s : SETTINGS) {
    snprintf(buf, sizeof(buf), "%s%s=%g/%g-%g", h.length() ? "," : "", s.name,
             (double)*s.value, (double)s.lo, (double)s.hi);
    h += buf;
  }
  return h;
}

// A value as the display shows it: "on"/"off", "70", "1.5", "0.33".
void formatValue(char* out, size_t n, bool onOff, float v) {
  if (onOff) snprintf(out, n, "%s", v > 0.5f ? "on" : "off");
  else if (fabsf(v - lroundf(v)) < 0.005f) snprintf(out, n, "%ld", lroundf(v));
  else {
    snprintf(out, n, "%.2f", (double)v);
    char* e = out + strlen(out) - 1;
    while (*e == '0') *e-- = 0;                  // "1.50" -> "1.5"
    if (*e == '.') *e = 0;
  }
}

// Applies and saves "volume=50,pause=1.5" (or "reset") from the server. Values are clamped to
// each setting's range; unknown names and non-numbers are skipped.
void applySettings(const String& list) {
  for (int start = 0; start < (int)list.length();) {
    int comma = list.indexOf(',', start);
    if (comma < 0) comma = list.length();
    String item = list.substring(start, comma);
    item.trim();
    start = comma + 1;
    if (item == "reset") {
      if (prefsOk) prefs.clear();
      for (const Setting& s : SETTINGS) *s.value = s.def;
      Serial.println("Settings: back to the defaults.");
      robotBody->settingChanged("settings reset", nullptr, nullptr);
      continue;
    }
    int eq = item.indexOf('=');
    if (eq < 0) continue;
    String name = item.substring(0, eq), val = item.substring(eq + 1);
    name.trim();
    val.trim();
    const Setting* s = nullptr;
    for (const Setting& c : SETTINGS) if (name == c.name) s = &c;
    if (!s || !val.length() || !(isdigit(val[0]) || val[0] == '.' || val[0] == '-')) {
      Serial.printf("Settings: \"%s\" ignored (unknown setting or not a number)\n", item.c_str());
      continue;
    }
    float v = constrain(val.toFloat(), s->lo, s->hi);
    if (s->onOff) v = v >= 0.5f ? 1 : 0;
    float old = *s->value;
    *s->value = v;
    if (prefsOk) prefs.putFloat(s->name, v);
    Serial.printf("Setting: %s %g -> %g%s\n", s->name, (double)old, (double)v, prefsOk ? " (saved)" : " (not saved)");
    char oldV[16], newV[16];
    formatValue(oldV, sizeof(oldV), s->onOff, old);
    formatValue(newV, sizeof(newV), s->onOff, v);
    robotBody->settingChanged(s->name, oldV, newV);
  }
}
