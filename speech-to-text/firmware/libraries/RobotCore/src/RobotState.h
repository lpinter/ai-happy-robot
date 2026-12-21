// What the robot is doing right now. RobotCore writes these; a RobotBody's tasks read them.
#pragma once
#include <Arduino.h>

enum RobotState {
  STATE_SLEEP,        // starting up
  STATE_CONNECT,      // joining a Wi-Fi network
  STATE_IDLE,         // waiting for its name
  STATE_LISTEN,       // recording what you say
  STATE_THINK,        // the PC is working on the answer
  STATE_SPEAK,        // speaking
  STATE_SAD,          // something went wrong
  STATE_PHOTO,        // taking a photo, on robots that show a preview
};
extern volatile RobotState robotState;
extern volatile float mouthOpen;             // 0..1, how loud the robot is speaking right now
const char* robotTitle();                    // "Happy", "Furby": its name with a capital letter

// where the last sound came from (robots with two mics), in degrees: + = the robot's left
extern volatile float gazeAngle;
extern volatile unsigned long gazeUntil;     // millis() until which to look there

// how loud a sound must be (see listenForSpeech)
float levelEndAt();                          // quieter than this = silence, it ends a recording
float levelStartAt();                        // louder than this = starts a recording

// Wi-Fi
extern volatile bool apMode;                 // no router: the robot made its own network
extern volatile uint32_t apClientIp;         // the last computer that joined it (0 = none yet)
extern const char* wifiSsid;                 // the network being used
extern volatile bool     wifiScanning;       // looking around for the known networks
extern volatile int      wifiTrying;         // the entry of wifiNets being joined now (-1 = none)
extern volatile uint32_t wifiInRange;        // bit i = wifiNets[i] was found by the scan
extern volatile uint32_t wifiFailed;         // bit i = joining wifiNets[i] failed
extern volatile bool     wifiProblemShown;   // time to read why the last one failed (see RobotBody::problem)

// camera (STATE_PHOTO)
extern volatile int  previewPercent;         // how close the photo is (100 = it's taken)
extern volatile bool previewThinking;        // the photo is taken and the PC is looking at it
extern volatile bool previewAround;          // "look around" instead of "what do you see?"
