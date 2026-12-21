// What differs from robot to robot. Each sketch fills one of these in and gives it to robotSetup().
// The values here are the defaults for a sketch that doesn't set them.
#pragma once
#include <Arduino.h>

// A Wi-Fi network the robot knows, with the address of the PC to talk to there (WIFI_LIST in
// secrets.h). place is only a note for you; url "" = the first network's url.
struct WifiNet { const char* place; const char* ssid; const char* pass; const char* url; };

struct RobotConfig {
  // --- from secrets.h (see RobotSecrets.h)
  const char* name  = "happy";          // its folder in robots/: personality, memory, wake word
  const WifiNet* wifiNets = nullptr;    // in order of preference (at most 32)
  int wifiNetCount  = 0;
  const char* apSsid = "Happy-Robot";   // its own network, used when no router can be reached
  const char* apPass = "happy1234";     // (at least 8 characters)
  const char* key    = "";              // ROBOT_KEY: the secret for requests over the internet
  const char* cfAccessId = "";          // optional Cloudflare Access service token
  const char* cfAccessSecret = "";
  bool cameraUpsideDown = false;        // the camera is mounted upside down in this robot's head

  // --- microphones (INMP441)
  int pinMicSck = 42, pinMicWs = 41, pinMicSd = 1;
  bool  twoMics     = false;    // a second mic (L/R -> 3V3) on the same wires: hears where a sound comes from
  bool  micsSwapped = false;    // it turns AWAY from the sound? flip this (or swap the two mics)
  float micDistanceM = 0.106f;  // distance between the two mic holes, in metres. Measure yours!
  bool  micsOnHead  = false;    // the two mics turn with the head (mounted on the face)
  int   minLevel    = 300;      // default of the setting "wake_level": never start recording below this loudness

  // --- speaker (MAX98357A)
  int pinAmpBclk = 40, pinAmpLrc = 39, pinAmpDin = 38;
  int volume = 70;              // default of the setting "volume", 0-100 %. Lower it if the speaker distorts
                                // or the board resets
  float bargeMargin = 3.5f;     // interrupting: your voice must be this much louder than the robot's own echo.
                                // It stops by itself in mid-answer? raise it. Hard to interrupt? lower it

  // --- camera (the ribbon socket of the Freenove ESP32-S3 CAM: GPIO 4-13 and 15-18)
  bool useCamera = false;       // false = no camera connected ("what do you see" then says so)
};

extern RobotConfig robotConfig;   // this robot's, set by robotSetup()
