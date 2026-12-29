// Happy: a talking desk robot with a face on a display and a head on three servos.
//
// Hands-free: just say "Happy, ..." - the ESP32 starts recording when it hears speech
// and stops after a short silence. The PC only answers if Whisper heard the name "Happy"
// (or if you reply within FOLLOW_UP_MS of Happy's last answer). Holding the BOOT button
// (GPIO 0) works as push-to-talk when no servos are connected, and then no name is needed.
// The ESP32-S3 records from the INMP441 (same pins as mic_test) and POSTs 16 kHz / 16-bit / mono raw PCM to
// the PC's stt_server.py /talk. The PC runs Whisper -> Gemma -> Kokoro and sends
// back Happy's spoken answer, which plays on the MAX98357A (same pins as amp_test).
//
// The listening, speaking, Wi-Fi, camera and settings are the same for every robot: they're in
// libraries/RobotCore. This sketch is only what's Happy's own:
//   happy.ino          joins it all together, and the head pat
//   HappyConfig.h      pins, and what's connected: change your wiring and tuning here
//   HappyDisplay.cpp   the face, the lists and the bars on the 1.5" OLED
//   HappyHead.cpp      the three servos
// The face and the servos run in their own tasks on core 0, so they never interrupt the microphone
// or the speaker.
//
// Upload with `make upload happy`: it adds the library and robots/happy/secrets.h.
// Board: ESP32S3 Dev Module, Flash 16MB, PSRAM "OPI PSRAM". Core: esp32 by Espressif 3.x.

#if __has_include("secrets.h")
#include "secrets.h"
#else
#error "No secrets.h: upload with 'make upload happy' (or another robot's folder name). In the Arduino IDE, copy robots/<name>/secrets.h next to this sketch first."
#endif
#include <RobotCore.h>
#include <RobotSecrets.h>
#include "HappyConfig.h"
#include "HappyDisplay.h"
#include "HappyHead.h"

// BOOT button held? Always false while servo 3 owns GPIO 0.
bool talkPressed() {
  return !USE_SERVOS && digitalRead(PIN_TALK) == LOW;
}

// Head pat (USE_TOUCH): the copper pad on GPIO 3, read by the ESP32-S3's touch sensor (same as
// firmware/tests/touch_test). A touch reads at least TOUCH_TRIGGER x the untouched level.
uint32_t touchBase = 0;          // the untouched level, measured at start-up, then followed slowly

void touchInit() {
  if (!USE_TOUCH) return;
  uint64_t sum = 0;
  for (int i = 0; i < 20; i++) { sum += touchRead(PIN_TOUCH); delay(20); }
  touchBase = max((uint64_t)1, sum / 20);
  Serial.printf("Head pat: untouched level %u (a touch reads above %.0f)\n", touchBase, touchBase * TOUCH_TRIGGER);
}

// True once the pad has read as touched twice in a row.
bool headPatted() {
  static int hits = 0;
  uint32_t v = touchRead(PIN_TOUCH);
  bool touched = v > touchBase * TOUCH_TRIGGER;
  if (!touched) touchBase += ((int32_t)v - (int32_t)touchBase) / 32;   // follow slow drift (humidity, temperature)
  hits = touched ? hits + 1 : 0;
  return hits >= 2;
}

class HappyBody : public RobotBody {
 public:
  void begin() override {
    if (USE_SERVOS) headBegin();
    else            pinMode(PIN_TALK, INPUT_PULLUP);
    if (SHOW_FACE) displayBegin();
    touchInit();                   // nobody touching the pad yet
  }
  String abilities() override {
    String a = SHOW_FACE ? "display" : "";
    if (canTurnHead()) a += a.length() ? ",head" : "head";
    return a;
  }
  const char* readyHint() override {
    if (USE_SERVOS) return " (BOOT push-to-talk is off: servo 3 uses GPIO 0)";
    return HANDS_FREE ? " (or hold BOOT, talk, release)" : ". Hold BOOT, talk, release";
  }
  bool talkPressed() override { return ::talkPressed(); }
  bool stopTouched() override { return USE_TOUCH && headPatted(); }

  bool  canTurnHead() override { return USE_SERVOS && ANIMATE_NECK; }
  float headPan() override { return headPanNow; }
  float restPan() override { return facePan; }
  void  faceVoice(float pan) override { if (canTurnHead() && TURN_TO_SOUND) headFaceVoice(pan); }
  void  lookAt(float pan, float nod) override { turnHeadTo(pan, nod); }
  void  lookLevel() override { headLevel(); }
  void  lookDone() override { headLookDone(); }
  void  gesture(const String& moves) override { if (canTurnHead()) queueHeadMoves(moves); }
  void  finishGesture() override { finishHeadMoves(); }
  bool  motorsBusy() override { return canTurnHead() && headMovingBig(); }

  void heard(const String& text, bool forMe) override { displayHeard(text, forMe); }
  void addressed() override { displayAddressed(); }
  void show(const String& what) override { displayShow(what); }
  void answered(const String& what, bool spoke) override { displayAnswered(what, spoke); }
  void settingChanged(const char* name, const char* oldValue, const char* newValue) override {
    displayNotice(name, oldValue, newValue);
  }
  void problem(const char* line1, const char* line2, bool connecting) override { displayProblem(line1, line2, connecting); }
  void problemGone() override { displayProblemGone(); }
  void micLevel(float level) override { displayMicLevel(level); }
  bool showsPreview() override { return SHOW_FACE; }
  bool preview(const camera_fb_t* photo, int percent) override { return displayPreview(photo, percent); }
};

HappyBody body;

void setup() {
  RobotConfig c;
  applySecrets(c);                 // name, Wi-Fi, PC address, key: robots/<name>/secrets.h
  c.pinMicSck = PIN_SCK;
  c.pinMicWs  = PIN_WS;
  c.pinMicSd  = PIN_SD;
  c.twoMics      = LOOK_AT_SOUND;
  c.micsSwapped  = LOOK_FLIP;
  c.micDistanceM = MIC_DISTANCE_M;
  c.micsOnHead   = MICS_ON_HEAD;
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
