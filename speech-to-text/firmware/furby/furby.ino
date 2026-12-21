// Furby: a talking robot in the body of a 1998 Furby.
//
// It listens, thinks and speaks like Happy: "Furby, ..." (or hold the BOOT button or its tummy). All
// that is the same for every robot and is in libraries/RobotCore. This sketch is only what's Furby's own:
//   furby.ino          joins it all together
//   FurbyConfig.h      pins, and what's connected: START HERE, the motor and switches are still off
//   FurbyMotor.cpp     the one motor and camshaft that move the eyes, ears, mouth and body
//   FurbySensors.cpp   the switches, the tilt and light sensors, the eye LEDs
//
// Not possible with this body: turning the head (so "look around" takes one photo, straight ahead), and
// everything that needs a display (settings list, signal bars, heard text, help).
//
// Upload with `make upload furby`: it adds the library and robots/furby/secrets.h.
// Board: ESP32S3 Dev Module, Flash 16MB, PSRAM "OPI PSRAM". Core: esp32 by Espressif 3.x.

#if __has_include("secrets.h")
#include "secrets.h"
#else
#error "No secrets.h: upload with 'make upload furby'. In the Arduino IDE, copy robots/furby/secrets.h next to this sketch first."
#endif
#include <RobotCore.h>
#include <RobotSecrets.h>
#include "FurbyConfig.h"
#include "FurbyMotor.h"
#include "FurbySensors.h"

class FurbyBody : public RobotBody {
 public:
  void begin() override {
    pinMode(PIN_TALK, INPUT_PULLUP);
    sensorsBegin();
    if (USE_MOTOR) motorBegin();
    else Serial.println("Motor: off (USE_MOTOR in FurbyConfig.h)");
  }
  String abilities() override { return USE_MOTOR && motorReady() ? "dance" : ""; }
  const char* readyHint() override {
    return USE_SENSORS ? " (or hold BOOT or the tummy, talk, release)" : " (or hold BOOT, talk, release)";
  }

  bool talkPressed() override { return digitalRead(PIN_TALK) == LOW || tummyHeld(); }
  bool stopTouched() override { return touchedWhileSpeaking(); }

  // Furby has no neck: whatever head move the AI asks for, the whole Furby dances, once per move.
  void gesture(const String& moves) override {
    if (!USE_MOTOR) return;
    int n = 1;
    for (char c : moves) if (c == ',') n++;
    motorDance(n);
  }
  void finishGesture() override { if (USE_MOTOR) motorFinish(); }

  void problem(const char*, const char*, bool connecting) override { if (!connecting) eyesProblem(true); }
  void problemGone() override { eyesProblem(false); }
};

FurbyBody body;

void setup() {
  RobotConfig c;
  applySecrets(c);                 // name, Wi-Fi, PC address, key: robots/<name>/secrets.h
  c.pinMicSck = PIN_SCK;
  c.pinMicWs  = PIN_WS;
  c.pinMicSd  = PIN_SD;
  c.twoMics      = TWO_MICS;
  c.micDistanceM = MIC_DISTANCE_M;
  c.minLevel     = MIN_LEVEL;
  c.pinAmpBclk = PIN_AMP_BCLK;
  c.pinAmpLrc  = PIN_AMP_LRC;
  c.pinAmpDin  = PIN_AMP_DIN;
  c.volume      = VOLUME;
  c.bargeMargin = BARGE_MARGIN;
  c.useCamera   = USE_CAMERA;
  robotSetup(c, body);
}

void loop() { robotLoop(); }
