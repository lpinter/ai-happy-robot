// RobotCore: everything the robots have in common. A robot's sketch only does this:
//
//   #include "secrets.h"        // Wi-Fi, PC address, name: robots/<name>/secrets.h
//   #include <RobotCore.h>
//   #include <RobotSecrets.h>
//   class MyBody : public RobotBody { ... };   // its own hardware (see RobotBody.h)
//   MyBody body;
//   void setup() { RobotConfig c; applySecrets(c); /* its pins etc. */ robotSetup(c, body); }
//   void loop()  { robotLoop(); }
//
// What's where:
//   RobotConfig.h     what differs per robot: pins, microphones, camera, default volume...
//   RobotTuning.h     how listening, interrupting and roaming behave, the same for all robots
//   RobotBody.h       what a robot's own hardware can do (head, display, touch...)
//   RobotState.h      what the robot is doing right now, for its hardware to follow
//   RobotMic / RobotDirection / RobotListen / RobotSpeaker / RobotCamera / RobotWifi /
//   RobotSettings / RobotServer (.cpp)   the work itself
//
// Board: ESP32S3 Dev Module, Flash 16MB, PSRAM "OPI PSRAM" (needed for the buffers).
// Core:  esp32 by Espressif 3.x (uses ESP_I2S.h).
#pragma once
#include <Arduino.h>
#include "RobotConfig.h"
#include "RobotTuning.h"
#include "RobotBody.h"
#include "RobotState.h"
#include "RobotSettings.h"

void robotSetup(const RobotConfig& config, RobotBody& body);   // call once from setup()
void robotLoop();                                              // call from loop()
