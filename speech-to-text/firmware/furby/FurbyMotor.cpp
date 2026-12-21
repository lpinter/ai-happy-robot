// Furby's one motor turns a camshaft that moves the eyes, ears, mouth and body, so every pose is a
// position of the camshaft: a number of steps after the home switch.
//
// The motor is loud, so like Happy's head it moves only while Furby thinks or speaks, never while it
// waits or listens.
#include "FurbyMotor.h"
#include <RobotCore.h>
#include "FurbyConfig.h"

static volatile int32_t pos = 0;          // steps since home (+ = forward)
static volatile int dir = 1;              // the sensor can't see the direction: this remembers it
static volatile uint32_t lastEdgeUs = 0;
static portMUX_TYPE posMux = portMUX_INITIALIZER_UNLOCKED;
static int32_t stepsPerTurn = 0;          // 0 = home not found (yet): no moves
static float budgetMs = MOTOR_BUDGET_MS;  // how long the motor may still run while talking

static volatile int  danceTurns = 0;      // whole turns still to do
static volatile bool finishing = false;   // motorFinish waits for the idle pose
static volatile bool busy = false;

static void IRAM_ATTR onGearEdge() {
  uint32_t now = micros();
  if (now - lastEdgeUs < 500) return;     // ignore flicker at a slot's edge
  lastEdgeUs = now;
  portENTER_CRITICAL_ISR(&posMux);
  pos = pos + dir;
  portEXIT_CRITICAL_ISR(&posMux);
}

static bool atHome() { return digitalRead(PIN_CAM_HOME) == LOW; }

// Direction d (1 = forward, -1 = back), 0 = stop.
static void drive(int d) {
  if (MOTOR_DRIVER == TB6612) {
    ledcWrite(PIN_MOTOR_EN, 0);
    if (d == 0) {                         // both inputs HIGH = brake, so it stops where it should
      digitalWrite(PIN_MOTOR_FWD, HIGH);
      digitalWrite(PIN_MOTOR_BACK, HIGH);
      return;
    }
    digitalWrite(PIN_MOTOR_FWD, LOW);
    digitalWrite(PIN_MOTOR_BACK, LOW);
    delay(10);
    dir = d;
    digitalWrite(d > 0 ? PIN_MOTOR_FWD : PIN_MOTOR_BACK, HIGH);
    ledcWrite(PIN_MOTOR_EN, MOTOR_DUTY);
  } else {                                // never both inputs at once
    ledcWrite(PIN_MOTOR_FWD, 0);
    ledcWrite(PIN_MOTOR_BACK, 0);
    if (d == 0) return;
    delay(10);
    dir = d;
    ledcWrite(d > 0 ? PIN_MOTOR_FWD : PIN_MOTOR_BACK, MOTOR_DUTY);
  }
}

// Only while Furby thinks or speaks: the motor's noise must not get into a recording.
static bool mayMove() { return robotState == STATE_THINK || robotState == STATE_SPEAK; }

enum RunResult { RUN_DONE, RUN_ABORTED, RUN_JAMMED };

// Runs until done(). always = also while Furby waits or listens (start-up and Serial Monitor commands).
template <typename F> static RunResult runUntil(int d, bool always, F done) {
  RunResult result = RUN_DONE;
  uint32_t start = millis(), moved = start;
  int32_t last = pos;
  bool wasHome = atHome();
  drive(d);
  while (!done()) {
    uint32_t now = millis();
    if (pos != last) { last = pos; moved = now; }
    if (now - moved > (uint32_t)MOTOR_STALL_MS || now - start > (uint32_t)MOTOR_MAX_RUN_MS) { result = RUN_JAMMED; break; }
    if (!always && !mayMove()) { result = RUN_ABORTED; break; }
    // passing home forwards: correct what was miscounted since the last turn
    bool home = atHome();
    if (d > 0 && home && !wasHome && stepsPerTurn > 0) {
      portENTER_CRITICAL(&posMux);
      int32_t turn = (int32_t)lroundf((float)pos / stepsPerTurn) * stepsPerTurn;
      if (abs(pos - turn) < stepsPerTurn / 8) pos = turn;
      portEXIT_CRITICAL(&posMux);
    }
    wasHome = home;
    delay(1);
  }
  drive(0);
  delay(60);                              // still counting while it rolls out
  budgetMs = max(0.0f, budgetMs - (millis() - start));
  if (result == RUN_JAMMED) {
    stepsPerTurn = 0;
    Serial.println("Motor: STOPPED - no steps, or it ran too long. Is something jammed or not wired? \"h\" tries again.");
  }
  return result;
}

// Forward until the home switch has just closed: always the same edge, from the same side. edge = the
// step where it closed (the motor then still rolls on a bit).
static bool toHomeEdge(int32_t& edge) {
  if (runUntil(1, true, [] { return !atHome(); }) != RUN_DONE) return false;
  return runUntil(1, true, [&edge] {
    if (!atHome()) return false;
    edge = pos;
    return true;
  }) == RUN_DONE;
}

static void setPos(int32_t p) {
  portENTER_CRITICAL(&posMux);
  pos = p;
  portEXIT_CRITICAL(&posMux);
}

// Finds the home position, then counts the steps of one whole turn.
static bool findHome() {
  stepsPerTurn = 0;
  int32_t first, second;
  if (!toHomeEdge(first) || !toHomeEdge(second)) return false;
  int32_t steps = second - first;
  if (steps < 50) {
    Serial.printf("Motor: only %ld steps in a whole turn - check the gear's light sensor.\n", (long)steps);
    return false;
  }
  stepsPerTurn = steps;
  setPos(pos - second);                   // home = where the switch closed
  Serial.printf("Motor: home found, %ld steps per turn (expected about 416)\n", (long)steps);
  return true;
}

// Goes to a step of the camshaft (0 = home). shortest = the shorter way round (the mouth), else always
// forwards, so play in the gears doesn't matter.
static RunResult goTo(int32_t target, bool shortest, bool always) {
  if (stepsPerTurn <= 0) return RUN_JAMMED;
  int32_t turn = stepsPerTurn;
  int32_t here = ((pos % turn) + turn) % turn;
  setPos(here);
  int32_t way = ((target - here) % turn + turn) % turn;
  if (shortest && way > turn / 2) way -= turn;
  if (abs(way) <= 2 || way >= turn - 2) return RUN_DONE;   // close enough
  int32_t goal = here + way;
  if (way > 0) return runUntil(1, always, [goal] { return pos >= goal; });
  return runUntil(-1, always, [goal] { return pos <= goal; });
}

// Commands typed in the Serial Monitor, to find the poses (see FurbyConfig.h).
static void serialCommand() {
  if (!Serial.available()) return;
  char c = Serial.read();
  if (c == 'h') findHome();
  else if (c == 'g') {
    int32_t target = Serial.parseInt();
    if (stepsPerTurn <= 0) { Serial.println("Motor: find home first (h)"); return; }
    goTo(target, false, true);
  } else if (c == 'f' || c == 'b') {
    uint32_t until = millis() + 150;
    runUntil(c == 'f' ? 1 : -1, true, [until] { return (int32_t)(millis() - until) >= 0; });
  } else if (c != 'p') return;            // line ends and typos
  int32_t turn = stepsPerTurn;
  Serial.printf("Motor: step %ld of %ld, gear sensor %d, home switch %s\n",
                (long)(turn ? ((pos % turn) + turn) % turn : pos), (long)turn, digitalRead(PIN_GEAR), atHome() ? "closed" : "open");
}

// Runs on core 0. While Furby thinks: the thinking pose. While it speaks: the dances the AI asked
// for, else the mouth follows its voice.
static void motorTask(void*) {
  RobotState was = STATE_SLEEP;
  int mouth = -1;                         // the mouth pose it last went to (-1 = none): it moves only when
                                          // that changes, so rolling a bit too far doesn't make it hunt
  uint32_t last = millis();
  while (true) {
    uint32_t now = millis();
    budgetMs = min((float)MOTOR_BUDGET_MS, budgetMs + (now - last) * MOTOR_BUDGET_SHARE);
    last = now;
    serialCommand();
    RobotState state = robotState;
    if (state != STATE_SPEAK) mouth = -1;
    if (state != STATE_SPEAK && state != STATE_THINK) danceTurns = 0;   // interrupted: forget the rest
    if (stepsPerTurn > 0) {
      busy = true;
      if (state == STATE_THINK) {
        if (was != STATE_THINK && POSE_THINK >= 0) goTo(POSE_THINK, false, false);
      } else if (state == STATE_SPEAK) {
        if (danceTurns > 0) {
          int32_t goal = pos + stepsPerTurn;
          runUntil(1, false, [goal] { return pos >= goal; });
          if (danceTurns > 0) danceTurns = danceTurns - 1;
          mouth = -1;
        } else if (finishing) {
          if (POSE_IDLE >= 0) goTo(POSE_IDLE, false, false);
          finishing = false;
        } else if (POSE_MOUTH_OPEN >= 0 && POSE_MOUTH_CLOSED >= 0 && budgetMs > 500) {
          int want = mouthOpen > MOUTH_OPEN_AT ? POSE_MOUTH_OPEN : POSE_MOUTH_CLOSED;
          if (want != mouth) goTo(want, true, false);
          mouth = want;
        }
      }
      busy = false;
    } else {                              // no home: nothing to wait for
      danceTurns = 0;
      finishing = false;
    }
    was = state;
    delay(10);
  }
}

void motorBegin() {
  if (MOTOR_DRIVER == TB6612) {
    pinMode(PIN_MOTOR_FWD, OUTPUT);
    pinMode(PIN_MOTOR_BACK, OUTPUT);
    ledcAttach(PIN_MOTOR_EN, MOTOR_PWM_HZ, 8);
  } else {
    ledcAttach(PIN_MOTOR_FWD, MOTOR_PWM_HZ, 8);
    ledcAttach(PIN_MOTOR_BACK, MOTOR_PWM_HZ, 8);
  }
  drive(0);
  if (MOTOR_DRIVER == ORIGINAL_BOARD) {   // only now that the motor inputs are LOW: wake the board up
    pinMode(PIN_MOTOR_EN, OUTPUT);
    digitalWrite(PIN_MOTOR_EN, HIGH);
    delay(50);
  }
  // the old board drives these lines itself (through a voltage divider); bare sensors need the pull-up
  int mode = MOTOR_DRIVER == ORIGINAL_BOARD ? INPUT : INPUT_PULLUP;
  pinMode(PIN_GEAR, mode);
  pinMode(PIN_CAM_HOME, mode);
  attachInterrupt(digitalPinToInterrupt(PIN_GEAR), onGearEdge, CHANGE);
  findHome();
  if (stepsPerTurn > 0 && POSE_IDLE >= 0) goTo(POSE_IDLE, false, true);
  xTaskCreatePinnedToCore(motorTask, "motor", 4096, nullptr, 2, nullptr, 0);
}

bool motorReady() { return stepsPerTurn > 0; }

void motorDance(int turns) { danceTurns = constrain(turns, 0, 3); }

void motorFinish() {
  if (stepsPerTurn <= 0 || robotState != STATE_SPEAK) return;   // interrupted: it has already stopped
  finishing = true;
  for (uint32_t t0 = millis(); (finishing || busy) && millis() - t0 < 4000;) delay(20);
  finishing = false;
}
