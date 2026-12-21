// Turns the #defines of a robot's secrets.h into its RobotConfig. Only the sketch includes this, after
// secrets.h, so the library itself never depends on a robot's secrets.
#pragma once
#include "RobotConfig.h"

// Which robot this is. The PC gives every robot its own personality, wake word, memory and
// conversation, chosen by this name (lowercase a-z, 0-9, - or _). It's also the robot's name on the network.
#ifndef ROBOT_NAME
#define ROBOT_NAME "happy"
#endif
// The robot's own Wi-Fi network, used when the router can't be reached (see startAccessPoint).
// Set these in secrets.h to change them. The password needs at least 8 characters.
#ifndef AP_SSID
#define AP_SSID "Happy-Robot"
#endif
#ifndef AP_PASS
#define AP_PASS "happy1234"
#endif
#ifndef ROBOT_KEY
#define ROBOT_KEY ""
#endif
// Photos come out upside down (the camera is turned around in this robot's head)? Change
// CAMERA_UPSIDE_DOWN in that robot's secrets.h. This is the default for robots that don't set it.
#ifndef CAMERA_UPSIDE_DOWN
#define CAMERA_UPSIDE_DOWN false
#endif

// The Wi-Fi networks the robot knows, in order of preference, each with the address of the PC to talk to
// there (see secrets.example.h): WIFI_LIST = { {"place", "name", "password", "url"}, ... }. The robot
// looks around and joins the first one in the list that's in range. url "" = the first network's url.
// Older secrets.h files without WIFI_LIST: WIFI_SSID/WIFI_PASS/STT_URL, then optionally
// WIFI2_SSID/WIFI2_PASS/STT_URL_REMOTE, make the same list.
#ifdef WIFI_LIST
static const WifiNet WIFI_NETS[] = WIFI_LIST;
#else
#ifndef WIFI2_SSID
#define WIFI2_SSID ""
#endif
#ifndef WIFI2_PASS
#define WIFI2_PASS ""
#endif
#ifndef STT_URL_REMOTE
#define STT_URL_REMOTE ""
#endif
static const WifiNet WIFI_NETS[] = { {"", WIFI_SSID, WIFI_PASS, STT_URL}, {"", WIFI2_SSID, WIFI2_PASS, STT_URL_REMOTE} };
#endif

inline void applySecrets(RobotConfig& c) {
  c.name = ROBOT_NAME;
  c.wifiNets = WIFI_NETS;
  c.wifiNetCount = sizeof(WIFI_NETS) / sizeof(WIFI_NETS[0]);
  c.apSsid = AP_SSID;
  c.apPass = AP_PASS;
  c.key = ROBOT_KEY;
#if defined(CF_ACCESS_ID) && defined(CF_ACCESS_SECRET)
  c.cfAccessId = CF_ACCESS_ID;
  c.cfAccessSecret = CF_ACCESS_SECRET;
#endif
  c.cameraUpsideDown = CAMERA_UPSIDE_DOWN;
}
