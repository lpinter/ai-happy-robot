// Happy's hardware: pins, and what's connected. How it listens and interrupts is the same for every
// robot: libraries/RobotCore/src/RobotTuning.h.
#pragma once
#include <Arduino.h>

// Microphones and speaker
// INMP441 wiring (from the README / mic_test)
const int PIN_SCK = 42;
const int PIN_WS  = 41;
const int PIN_SD  = 1;
const int PIN_TALK = 0;          // BOOT button, LOW when pressed (shared with servo 3, see below)

// MAX98357A wiring (from the README / amp_test)
const int PIN_AMP_BCLK = 40;
const int PIN_AMP_LRC  = 39;
const int PIN_AMP_DIN  = 38;
const int VOLUME       = 70;     // 0-100 %. Lower it if the speaker distorts or the board resets.
                                 // Only the default: a volume changed by voice wins
const int   MIN_LEVEL     = 300;    // never start recording below this loudness...
const float BARGE_MARGIN  = 3.5f;   // Original value:2.5f, 3.0f is too small, 3.5f is OK Happy stops by itself in mid-answer? raise it. Hard to interrupt? lower it

// Sound direction (2 mics, see RobotDirection.cpp for the wiring)
const bool  LOOK_AT_SOUND  = true;    // false = only one mic connected, the eyes stay in the middle
const bool  LOOK_FLIP      = false;  // head and eyes turn AWAY from the sound? flip this (or swap the two mics)
constexpr float MIC_DISTANCE_M = 0.106f;   // distance between the two mic holes, in metres. Measure yours!
// When you stop talking, the neck (servo 1) turns toward where the voice came from (while Happy
// thinks) and stays turned that way after the answer, until someone talks from somewhere else.
const bool   TURN_TO_SOUND = true;    // false = only the eyes look, the head stays where it is
const bool   MICS_ON_HEAD  = false;   // true = the two mics turn with the head (mounted on the face)

// Display (wiring: HappyDisplay.cpp)
const bool SHOW_FACE   = true;   // false = no display connected
const int PIN_OLED_SCK  = 21;
const int PIN_OLED_MOSI = 47;
const int PIN_OLED_CS   = 14;
const int PIN_OLED_DC   = 2;

// Camera
const bool USE_CAMERA       = true;   // false = no camera connected ("what do you see" then says so)
const bool PREVIEW_MIRROR = true;     // show the preview like a mirror (move left, it moves left);
                                      // the photo itself isn't mirrored

// Head pat: the copper pad on top of the head (firmware/tests/touch_test) stops Happy at once.
const bool  USE_TOUCH     = false;  // true once the pad is connected to PIN_TOUCH
const int   PIN_TOUCH     = 3;
const float TOUCH_TRIGGER = 1.3f;   // a touch reads at least 1.3x the untouched level

// Servos (wiring: HappyHead.cpp)
const bool USE_SERVOS = true;    // false = no servos connected, BOOT push-to-talk works again
const int  PIN_SERVOS[] = {45, 46, 0};
const int  NUM_SERVOS   = sizeof(PIN_SERVOS) / sizeof(PIN_SERVOS[0]);
// Start-up ("home") angle of each servo, same order as PIN_SERVOS. 90 = middle.
const int  SERVO_HOME[] = {85, 100, 80};
// true = keep sending the pulse so the servo actively holds its angle (it can buzz/jitter
// under load); false = stop the pulse once it has arrived, so it goes quiet and is held
// only by its gears' friction.
const bool SERVO_HOLD[] = {false, false, false};
// Hard end points (degrees) of each servo, same order as PIN_SERVOS. No move ever goes past
// these, whatever NECK_RANGE or a head move asks for. Servo 2's up end (the max) stops short
// of where the head hits the frame.
const float SERVO_MIN[] = {0, 0, 0};
const float SERVO_MAX[] = {180, 150, 180};
// All directions are from the viewpoint of the robot
// Servo 1 - right (0) to left (180) 
// Servo 2 - down (0) and up (180)
// Servo 3 - bank left (0) to right (180)

// Neck animation (see neckTask). The head moves only while Happy thinks or speaks; any other
// time (waiting, listening) it stops where it is and the pulses stop (unless SERVO_HOLD).
const bool  ANIMATE_NECK = true;     // false = the servos go home at start-up and stay there
const float NECK_RANGE[] = {180, 60, 180};  // how far (degrees) each servo may move away from home, either way
const float SPEAK_SWAY   = 1.0f;     // gentle sway while speaking: 0 = none, 1 = normal, 2 = twice as much
const float SPEAK_NOD    = 8.0f;     // how strongly the head nods with the speech (0 = no nodding)
const float MAX_SPEED    = 60.0f;    // degrees per second, never faster (gentler on the power supply too)

// Head moves the AI asks for ("Happy, turn your head left and right", "look up and down", "tilt
// your head"): the server sends them in X-Robot-Head, e.g. "left,up,tilt left,center", and neckTask
// plays them on servo 1 (left/right), servo 2 (up/down) and servo 3 (tilt) while Happy speaks.
const float HEAD_TURN = 90.0f;       // degrees for "left" / "right"           (stays within NECK_RANGE[0])
const float HEAD_LIFT = NECK_RANGE[1];  // degrees for "up" / "down": as far as servo 2 may go (also capped by SERVO_MIN[1] / SERVO_MAX[1])
const float HEAD_TILT = 45.0f;       // degrees for "tilt left" / "tilt right" (stays within NECK_RANGE[2])
