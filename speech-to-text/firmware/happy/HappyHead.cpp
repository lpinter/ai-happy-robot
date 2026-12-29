// Happy's head: three micro servos.
// Wiring (from the README / servo_test, servo_test2, servo_test3): red -> 5V, brown -> GND,
// orange -> GPIO 45 (neck), GPIO 46 (servo 2), GPIO 0 (servo 3).
// No library: a 50 Hz PWM signal where the pulse width (0.5-2.5 ms) sets the angle.
// Servo 3 shares GPIO 0 with the BOOT button, so while the servos are on, push-to-talk is off
// (the pin is an output then); hands-free "Happy, ..." still works.
#include "HappyHead.h"
#include <RobotCore.h>
#include "HappyConfig.h"

volatile float facePan = 0;            // where the head rests when it isn't busy (set when Happy answers)
volatile float headPanNow = 0;         // where the head is turned right now (written by neckTask)
// Looking with the camera: while neckLooking, the head may move even though Happy isn't thinking or
// speaking, and goes to lookPan / lookNod (+ = up) instead of facePan / level; neckArrived = it got
// there (written by neckTask)
volatile bool  neckLooking = false;
volatile float lookPan = 0;
volatile float lookNod = 0;
volatile bool  neckArrived = false;
// a servo is more than BIG_MOVE_DEG from its goal (written by neckTask): it whines, which the mics hear
volatile unsigned long bigMoveUntil = 0;
const float BIG_MOVE_DEG = 3.0f;

struct HeadStep { float pan, nod, roll; uint16_t ms; float k; };   // where to look, for how long, how quickly
const int MAX_HEAD_STEPS = 32;
HeadStep headSteps[MAX_HEAD_STEPS];  // filled by the main loop, taken by neckTask
volatile int  headCount = 0;
volatile bool headNew = false;
volatile bool headBusy = false;      // head moves are waiting or playing (cleared by neckTask)
portMUX_TYPE headMux = portMUX_INITIALIZER_UNLOCKED;

// Turns "left,up,tilt left,center" into steps for neckTask. Each move changes only its own
// direction, so "up,left" ends up looking up and to the left; "center" brings everything back.
// Unknown words are skipped.
void queueHeadMoves(const String& moves) {
  HeadStep s[MAX_HEAD_STEPS];
  int n = 0;
  float pan = 0, nod = 0, roll = 0;      // where the head is after the previous step
  auto add = [&](float p, float d, float r, uint16_t ms, float k) {
    if (n < MAX_HEAD_STEPS) s[n++] = {p, d, r, ms, k};
  };
  // time for an up/down move: the way there at MAX_SPEED, plus speeding up, slowing down and a short stay
  auto nodMs = [&](float to) { return (uint16_t)fmaxf(1300, fabsf(to - nod) / MAX_SPEED * 1000 + 700); };
  for (int start = 0; start < (int)moves.length();) {
    int comma = moves.indexOf(',', start);
    if (comma < 0) comma = moves.length();
    String m = moves.substring(start, comma);
    m.trim();
    start = comma + 1;
    if      (m == "left")       { pan  =  HEAD_TURN; add(pan, nod, roll, 1300, 0.07f); }
    else if (m == "right")      { pan  = -HEAD_TURN; add(pan, nod, roll, 1300, 0.07f); }
    else if (m == "up")         { uint16_t ms = nodMs( HEAD_LIFT); nod =  HEAD_LIFT; add(pan, nod, roll, ms, 0.07f); }
    else if (m == "down")       { uint16_t ms = nodMs(-HEAD_LIFT); nod = -HEAD_LIFT; add(pan, nod, roll, ms, 0.07f); }
    else if (m == "tilt left")  { roll = -HEAD_TILT; add(pan, nod, roll, 1300, 0.07f); }  // servo 3: 0 = bank left
    else if (m == "tilt right") { roll =  HEAD_TILT; add(pan, nod, roll, 1300, 0.07f); }
    else if (m == "center")     { uint16_t ms = nodMs(0); pan = nod = roll = 0; add(pan, nod, roll, ms, 0.07f); }
    else if (m == "shake") {             // a quick "no-no"
      for (int i = 0; i < 2; i++) { add(pan + 10, nod, roll, 350, 0.15f); add(pan - 10, nod, roll, 350, 0.15f); }
      add(pan, nod, roll, 500, 0.1f);
    } else if (m == "nod") {             // a quick "yes-yes"
      for (int i = 0; i < 2; i++) { add(pan, nod - 10, roll, 350, 0.15f); add(pan, nod + 3, roll, 350, 0.15f); }
      add(pan, nod, roll, 500, 0.1f);
    }
  }
  if (n == 0) return;
  const HeadStep& end = s[n - 1];
  if (end.pan != 0 || end.nod != 0 || end.roll != 0) s[n - 1].ms += 1500;   // left looking somewhere: stay a bit longer
  // what each step asks of the servos, in servo degrees (after NECK_RANGE and SERVO_MIN / SERVO_MAX)
  for (int i = 0; i < n; i++) {
    float want[3] = {s[i].pan, s[i].nod, s[i].roll}, deg[3];
    for (int j = 0; j < NUM_SERVOS; j++)
      deg[j] = constrain(SERVO_HOME[j] + constrain(want[j], -NECK_RANGE[j], NECK_RANGE[j]), SERVO_MIN[j], SERVO_MAX[j]);
    Serial.printf("Head step %d: servos %.0f / %.0f / %.0f deg for %u ms\n", i + 1, deg[0], deg[1], deg[2], s[i].ms);
  }
  portENTER_CRITICAL(&headMux);
  memcpy(headSteps, s, n * sizeof(HeadStep));
  headCount = n;
  headNew = true;
  headBusy = true;
  portEXIT_CRITICAL(&headMux);
}

// After a short answer: lets the head finish its moves (at most 10 s) before Happy listens again,
// because neckTask drops them, and stops the head where it is, once the state isn't STATE_SPEAK.
void finishHeadMoves() {
  for (unsigned long t0 = millis(); headBusy && millis() - t0 < 10000;) delay(20);
}

// Sends the pulse for an angle, with fractions of a degree (1 duty step = ~1.2 us = ~0.1 degree),
// so slow moves glide instead of stepping a whole degree at a time. 14-bit duty, 20 ms period.
void servoWriteF(int pin, float deg) {
  float us = 500.0f + constrain(deg, 0.0f, 180.0f) * (2000.0f / 180.0f);
  ledcWrite(pin, (uint32_t)(us * 16384.0f / 20000.0f + 0.5f));
}

// Moves every servo to its home angle, one at a time, so they don't all pull current at once
// (that can brown out the board).
// The PWM is attached once, here, and never detached: attaching a pin again later sets up the
// shared PWM timer again, which glitches the pulses of the other servos and makes them all jump.
// "No pulses" is duty 0 instead (the line just stays LOW).
void servosToMiddle() {
  for (int i = 0; i < NUM_SERVOS; i++) {
    ledcAttach(PIN_SERVOS[i], 50, 14);
    servoWriteF(PIN_SERVOS[i], SERVO_HOME[i]);   // same float math as neckTask, so no step later
    delay(400);
  }
  delay(400);                    // let the last one arrive
  for (int i = 0; i < NUM_SERVOS; i++) {
    if (SERVO_HOLD[i]) continue;
    ledcWrite(PIN_SERVOS[i], 0); // no more pulses: the servo stops correcting (and buzzing)
  }
  Serial.printf("Servos: home position %d / %d / %d degrees.\n", SERVO_HOME[0], SERVO_HOME[1], SERVO_HOME[2]);
}

// Switches the servo pulses on (at the given angles) or off. Off = the servo motor stops
// driving, which saves battery and is silent; the gears' friction holds the head in place.
// Servos with SERVO_HOLD keep their pulse. Only the duty changes; the hardware applies it at
// the start of the next 20 ms period, so the first pulse after "on" is always a whole one.
void servosPower(bool on, const float* pos) {
  for (int i = 0; i < NUM_SERVOS; i++) {
    if (SERVO_HOLD[i]) continue;
    if (on) servoWriteF(PIN_SERVOS[i], pos[i]);
    else    ledcWrite(PIN_SERVOS[i], 0);
  }
}

// Slow, never-repeating sway for one axis (0 = turn, 1 = nod, 2 = tilt), in degrees.
// Sine waves whose periods don't divide into each other, so the pattern never visibly loops.
float neckDrift(int axis, float t) {
  switch (axis) {
    case 0:  return 2.5f * sinf(t * 0.83f)        + 1.2f * sinf(t * 2.03f + 1.3f);
    case 1:  return 1.0f * sinf(t * 1.57f)        + 1.0f * sinf(t * 0.61f + 0.7f);
    default: return 1.2f * sinf(t * 0.47f + 2.1f) + 0.5f * sinf(t * 1.31f);
  }
}

// Runs on core 0 at 50 Hz. The head moves only while Happy thinks (turns toward the voice /
// glides to its resting place) or speaks (nods with the speech, a gentle sway, and the head
// moves the AI asked for). Any other time (waiting, listening) it never moves: leftover head
// moves are dropped and the pulses stop right where the head is, so the servos stay silent.
// The position follows the goal through two smoothing stages, so every move starts and stops
// gently (an S-curve) instead of jumping. Offsets below: turn + = left, nod + = up, tilt + = right.
void neckTask(void*) {
  float pos[3], mid[3];                    // smoothed position, and the stage before it
  for (int i = 0; i < NUM_SERVOS; i++) pos[i] = mid[i] = SERVO_HOME[i];
  float talk = 0, talkSlow = 0;            // speech loudness: quick and slow follower
  HeadStep cmd[MAX_HEAD_STEPS];            // head moves the AI asked for (all three servos)
  int cmdN = 0, cmdI = 0;
  unsigned long cmdEnd = 0;
  bool powered = false;                    // servosToMiddle() left the pulses off
  TickType_t wake = xTaskGetTickCount();

  while (true) {
    RobotState f = robotState;
    unsigned long now = millis();
    float t = now / 1000.0f;
    const float maxStep = MAX_SPEED * 0.02f;

    // asked to move the head: these moves take over the servos until they're done
    if (headNew) {
      portENTER_CRITICAL(&headMux);
      cmdN = headCount;
      memcpy(cmd, headSteps, cmdN * sizeof(HeadStep));
      headNew = false;
      portEXIT_CRITICAL(&headMux);
      cmdI = -1;
      cmdEnd = 0;
    }
    // the head moves only while Happy thinks or speaks; any other time (waiting, listening, sad)
    // it stays still with the pulses off, so the servo noise never gets into the microphones
    bool looking = neckLooking;            // looking with the camera: move now, whatever the face
    bool still = f != STATE_THINK && f != STATE_SPEAK && !looking;
    if (still) cmdN = 0;                   // drop leftover head moves
    if (cmdN && now >= cmdEnd) {
      if (++cmdI < cmdN) cmdEnd = now + cmd[cmdI].ms;
      else cmdN = 0;                       // done
    }
    headBusy = cmdN > 0 || headNew;

    bool speaking = f == STATE_SPEAK;
    // the resting place: home, except servo 1 stays turned toward the last person Happy answered
    // (looking with the camera: where it should look right now)
    float rest[3] = {looking ? lookPan : facePan, looking ? lookNod : 0, 0};
    float restDeg[3];
    for (int i = 0; i < NUM_SERVOS; i++)
      restDeg[i] = constrain(SERVO_HOME[i] + constrain(rest[i], -NECK_RANGE[i], NECK_RANGE[i]), SERVO_MIN[i], SERVO_MAX[i]);
    bool atHome = true;
    for (int i = 0; i < NUM_SERVOS; i++)
      if (fabsf(pos[i] - restDeg[i]) > 0.3f || fabsf(mid[i] - restDeg[i]) > 0.3f) atHome = false;
    headPanNow = pos[0] - SERVO_HOME[0];
    neckArrived = atHome;

    // not thinking/speaking, or nothing to do: pulses off, servos silent and drawing no power
    if (still || (!speaking && !cmdN && atHome)) {
      if (powered) { servosPower(false, pos); powered = false; }
      talk = talkSlow = 0;
      vTaskDelayUntil(&wake, pdMS_TO_TICKS(20));
      continue;
    }
    if (!powered) { servosPower(true, pos); powered = true; }

    // speaking: nod on the stressed syllables (loudness above its own average) and sway a little
    talk += (mouthOpen - talk) * 0.08f;
    talkSlow += (talk - talkSlow) * 0.02f;
    float speech[3] = {0, 0, 0};
    float sway = 0;
    if (speaking) {
      speech[1] = SPEAK_NOD * (talk - talkSlow);
      speech[0] = 3.0f * sinf(t * 0.9f);
      sway = 0.8f * SPEAK_SWAY;
    }
    // otherwise: done talking, glide back to the resting place

    for (int i = 0; i < NUM_SERVOS; i++) {
      float off = rest[i] + speech[i] + neckDrift(i, t) * sway;
      float ki = 0.06f;                    // smoothing per stage: bigger = quicker moves
      if (cmdN) {                          // servo 1 = turn, servo 2 = nod, servo 3 = tilt
        float want = i == 0 ? cmd[cmdI].pan : i == 1 ? cmd[cmdI].nod : cmd[cmdI].roll;
        off = want;
        ki = cmd[cmdI].k;
      }
      float goal = SERVO_HOME[i] + constrain(off, -NECK_RANGE[i], NECK_RANGE[i]);
      goal = constrain(goal, SERVO_MIN[i], SERVO_MAX[i]);
      if (fabsf(goal - pos[i]) > BIG_MOVE_DEG) bigMoveUntil = now + 300;   // + the whine dying away
      mid[i] += (goal - mid[i]) * ki;
      pos[i] += constrain((mid[i] - pos[i]) * ki * 1.5f, -maxStep, maxStep);
      servoWriteF(PIN_SERVOS[i], pos[i]);
    }
    vTaskDelayUntil(&wake, pdMS_TO_TICKS(20));     // one servo frame
  }
}

// Moves the head to pan (+ = Happy's left) and nod (+ = up), in degrees from home, and waits until
// it's there (at most 4 s). The head moves even though Happy isn't thinking or speaking, until
// neckLooking is false again.
void turnHeadTo(float pan, float nod) {
  lookPan = pan;
  lookNod = nod;
  neckLooking = true;
  delay(100);                    // a few neckTask frames, so neckArrived is about the new goal
  for (unsigned long t0 = millis(); !neckArrived && millis() - t0 < 4000;) delay(20);
}

void headBegin() {
  servosToMiddle();
  if (ANIMATE_NECK) xTaskCreatePinnedToCore(neckTask, "neck", 4096, nullptr, 2, nullptr, 0);
}

// Someone talked from there: the head turns that way and rests there.
void headFaceVoice(float pan) {
  facePan = constrain(pan, -NECK_RANGE[0], NECK_RANGE[0]);
  Serial.printf("Turning to the voice: %+.0f deg\n", facePan);
}

// The photo is taken: turn back to where it was looking, and level, without waiting for it.
void headLevel() {
  lookPan = facePan;
  lookNod = 0;
}

void headLookDone() { neckLooking = false; }   // back to moving only while thinking or speaking

bool headMovingBig() { return (long)(bigMoveUntil - millis()) > 0; }
