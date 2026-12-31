// Furby's hardware: a 1998 Furby's own motor, sensors and switches. Pins, and what's connected. How it
// listens and interrupts is the same for every robot: libraries/RobotCore/src/RobotTuning.h.
//
// NOTHING HERE HAS RUN ON A REAL FURBY YET. The motor, the switches and the eyes are therefore off
// (USE_MOTOR, USE_SENSORS, USE_EYES = false): Furby then only listens and talks. Wire and measure
// one part at a time, then switch it on here.
//
// The motor's pins are ones the camera doesn't need, so a camera can be added later. The
// switches, the light sensor and the eyes use the camera's pins: with a camera they have to go elsewhere.
#pragma once
#include <Arduino.h>

// Microphone and speaker: the same wiring as Happy's
const int PIN_SCK = 42;
const int PIN_WS  = 41;
const int PIN_SD  = 1;
const int PIN_AMP_BCLK = 40;
const int PIN_AMP_LRC  = 39;
const int PIN_AMP_DIN  = 38;
const int   VOLUME        = 70;      // 0-100 %, only the default: a volume changed by voice wins
const int   MIN_LEVEL     = 300;     // never start recording below this loudness
const float BARGE_MARGIN  = 3.5f;    // stops by itself in mid-answer? raise it. Hard to interrupt? lower it
const bool  TWO_MICS      = false;   // Furby can't turn its head toward a voice, so one mic is enough
const float MIC_DISTANCE_M = 0.106f; // with two mics: the distance between them, in metres

const int  PIN_TALK   = 0;           // BOOT button: hold to talk, no name needed
const bool USE_CAMERA = false;       // true = a camera is on the board's ribbon socket

// ------------------------------------------------------------------ motor (FurbyMotor.cpp)
// One motor turns a camshaft that moves the eyes, ears, mouth and body. A light sensor on a gear
// counts steps (about 416 per turn, but it can't see the direction), a switch closes once per turn.
const bool USE_MOTOR = false;        // true once the motor AND both of its sensors are wired and measured

// How the motor is driven (wiring: Furby-robot/README.md):
// TB6612 = a TB6612FNG driver on the motor's own plug: AIN1, AIN2, and PWMA on PIN_MOTOR_EN; STBY -> 3V3.
//   The gear sensor and the home switch are then wired straight to the ESP32 (internal pull-ups).
// ORIGINAL_BOARD = Furby's own main board, with its processor board taken off (it would drive the same lines).
//   Its two motor inputs are contact 4 (forward) and 3 (reverse). Contacts 5 (gear LED) and 6 (/POWER DOWN)
//   must be HIGH: PIN_MOTOR_EN switches them. The two motor inputs are NEVER high together (that could
//   short its transistors), so it can't brake, only roll out.
//   The board runs at ~5.3 V, the ESP32's pins take at most 3.3 V: a voltage divider on every signal
//   that goes above that. Check that 3.3 V is enough for its inputs, and that contact 5 draws only a
//   few mA; else put a level shifter / transistor in between.
enum MotorDriver { ORIGINAL_BOARD, TB6612 };
const MotorDriver MOTOR_DRIVER = TB6612;
const int PIN_MOTOR_FWD  = 14;       // TB6612: AIN1
const int PIN_MOTOR_BACK = 21;       // TB6612: AIN2
const int PIN_MOTOR_EN   = 47;       // ORIGINAL_BOARD: contacts 5 + 6. TB6612: PWMA
const int PIN_GEAR       = 2;        // the gear's light sensor (contact 22)
const int PIN_CAM_HOME   = 3;        // the once-per-turn switch, LOW = home (contact 23)

const int MOTOR_DUTY      = 150;     // 0-255, how fast. Start slow: the gears are old
const int MOTOR_PWM_HZ    = MOTOR_DRIVER == TB6612 ? 20000 : 1000;   // the old board's transistors are slow
const int MOTOR_STALL_MS  = 300;     // no step for this long = jammed: stop, until the next restart or "h"
const int MOTOR_MAX_RUN_MS = 8000;   // never longer than this in one go
// While talking, the motor may run this much in one go, then only this share of the time, so a long
// answer doesn't wear out the gears.
const int   MOTOR_BUDGET_MS    = 6000;
const float MOTOR_BUDGET_SHARE = 0.4f;

// Where on the camshaft the poses are, in steps from home: -1 = not known yet, Furby then doesn't use
// it. Find them with USE_MOTOR = true and the Serial Monitor (115200): h = home, g120 = go to step
// 120, f / b = a small nudge, p = where it is now. Choose the two mouth poses close together.
const int POSE_IDLE         = -1;    // awake, mouth closed
const int POSE_THINK        = -1;    // e.g. ears up, or eyes half closed
const int POSE_MOUTH_OPEN   = -1;
const int POSE_MOUTH_CLOSED = -1;
const float MOUTH_OPEN_AT   = 0.35f; // how loud (0-1) Furby must be speaking to open its mouth

// ------------------------------------------------------------------ touch, tilt and light (FurbySensors.cpp)
const bool USE_SENSORS = false;      // true once they're wired. -1 = this one isn't connected
// Wired straight to the ESP32 (switch between the pin and GND): pressedLow = true, pullUp = true. On
// Furby's main board some give HIGH when pressed (see each line), through a voltage divider: pullUp = false.
struct Switch { const char* name; int pin; bool pressedLow; bool pullUp; };
const bool ON_BOARD = MOTOR_DRIVER == ORIGINAL_BOARD;
const Switch SW_TUMMY  = {"tummy",  9,  !ON_BOARD, !ON_BOARD};   // contact 20, HIGH = pressed
const Switch SW_BACK   = {"back",   10, true,      !ON_BOARD};   // contact 21, LOW = pressed
const Switch SW_TONGUE = {"tongue", 11, true,      !ON_BOARD};   // contact 2, LOW = pressed
const Switch SW_TILT   = {"tilt",   12, !ON_BOARD, !ON_BOARD};   // contact 10, HIGH = tilted
const int PIN_LIGHT = 8;             // the forehead's light sensor (contact 8). Must be GPIO 1-10 (ADC1): ADC2 clashes with Wi-Fi

// ------------------------------------------------------------------ eyes
const bool USE_EYES = false;         // true once LEDs are behind the eyes (a transistor or resistors; at most ~20 mA per pin)
const int  PIN_EYES = 13;

static_assert(!USE_CAMERA || (!USE_SENSORS && !USE_EYES),
              "The switches, the light sensor and the eyes are on the camera's pins: give them others first");
