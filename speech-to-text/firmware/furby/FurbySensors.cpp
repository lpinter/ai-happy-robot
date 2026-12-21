// Furby's switches (tummy, back, tongue, tilt), its light sensor, and LEDs behind its eyes.
// The tilt switch and the light sensor are only reported on the Serial Monitor so far.
#include "FurbySensors.h"
#include <RobotCore.h>
#include "FurbyConfig.h"

static volatile bool tummy = false;
static volatile bool touched = false;
static volatile bool problemUp = false;

// One switch, with its contact bounce taken out: a change counts after 3 equal readings (30 ms).
struct Debounced {
  const Switch& sw;
  bool on = false;
  int same = 0;
  explicit Debounced(const Switch& s) : sw(s) {}
  // Returns true at the moment it's pressed.
  bool update() {
    if (sw.pin < 0) return false;
    bool now = (digitalRead(sw.pin) == LOW) == sw.pressedLow;
    if (now == on) { same = 0; return false; }
    if (++same < 3) return false;
    same = 0;
    on = now;
    Serial.printf("Touch: %s %s\n", sw.name, on ? "on" : "off");
    return on;
  }
};

// How bright the eyes are for what Furby is doing (0-255).
static int eyeLevel(uint32_t now) {
  if (problemUp && robotState == STATE_IDLE) return (now / 500) % 2 ? 160 : 0;   // something's wrong: blinking
  switch (robotState) {
    case STATE_LISTEN: return 255;
    case STATE_PHOTO:  return 255;
    case STATE_THINK:  return 60 + (int)(60 * (1 + sinf(now / 1000.0f * 4)));    // breathing
    case STATE_SPEAK:  return 80 + (int)(175 * mouthOpen);                       // with its voice
    case STATE_IDLE:   return 50;
    default:           return 10;                                                // starting up, sad
  }
}

static void sensorTask(void*) {
  static Debounced tummySw(SW_TUMMY), backSw(SW_BACK), tongueSw(SW_TONGUE), tiltSw(SW_TILT);
  float light = -1;                       // smoothed, 0-4095
  float lightThen = 0;                    // a second ago
  uint32_t nextLight = 0;
  while (true) {
    uint32_t now = millis();
    if (USE_SENSORS) {
      bool hit = tummySw.update();
      hit |= backSw.update();
      hit |= tongueSw.update();
      tiltSw.update();
      tummy = tummySw.on;
      if (robotState != STATE_SPEAK) touched = false;   // only a touch during the answer interrupts it
      else if (hit) touched = true;
      if (PIN_LIGHT >= 0) {
        float v = analogRead(PIN_LIGHT);
        if (light < 0) light = lightThen = v;
        light += (v - light) * 0.1f;
        if ((int32_t)(now - nextLight) >= 0) {          // more than 10% (and not just noise) within a second
          nextLight = now + 1000;
          if (fabsf(light - lightThen) > max(80.0f, lightThen * 0.1f))
            Serial.printf("Light: %.0f -> %.0f\n", lightThen, light);   // up or down = brighter: depends on the wiring
          lightThen = light;
        }
      }
    }
    if (USE_EYES) ledcWrite(PIN_EYES, eyeLevel(now));
    delay(10);
  }
}

void sensorsBegin() {
  if (USE_SENSORS)
    for (const Switch* s : {&SW_TUMMY, &SW_BACK, &SW_TONGUE, &SW_TILT})
      if (s->pin >= 0) pinMode(s->pin, s->pullUp ? INPUT_PULLUP : INPUT);
  if (USE_EYES) ledcAttach(PIN_EYES, 5000, 8);
  if (USE_SENSORS || USE_EYES) xTaskCreatePinnedToCore(sensorTask, "sensors", 4096, nullptr, 1, nullptr, 0);
}

bool tummyHeld() { return tummy; }

bool touchedWhileSpeaking() {
  bool t = touched;
  touched = false;
  return t;
}

void eyesProblem(bool on) { problemUp = on; }
