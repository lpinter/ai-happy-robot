// Copy this file to speech-to-text/robots/<name>/secrets.h (one per robot) and fill in your values.
// `make upload <name>` builds the sketch with that robot's secrets.h.
// secrets.h is gitignored so your Wi-Fi password never ends up in git.
#pragma once

// The Wi-Fi networks the robot may use, in order of preference: at start-up it looks around and
// joins the FIRST one in this list that's in range. Each line: a place name (only a note for you,
// the robot doesn't use it), the network name, its password, and the address of the PC to talk to
// on that network (path /talk). "" as the address = the first line's.
// Only 2.4 GHz networks work (phone hotspot: "Maximize Compatibility" / AP band 2.4 GHz).
#define WIFI_LIST { \
  {"Home",    "home-wifi",          "home-password",    "http://192.168.x.x:8000/talk"},   /* your PC's IPv4 (ipconfig) or http://PCNAME.local:8000/talk */ \
  {"Phone",   "your-phone-hotspot", "hotspot-password", "https://robots.example.org/talk"}, /* the home PC over the internet (README Step 11) */ \
  {"Friends", "friends-wifi",       "their-password",   "http://192.168.1.20:8000/talk"},  /* a PC at a friend's place */ \
}

// Which robot this is (lowercase, the same as its folder name). The PC gives each robot its own
// personality, wake word (its name) and memory from robots/<name>/. Leave it out for "happy".
// #define ROBOT_NAME "furby"

// Optional: true if the camera is mounted upside down in this robot's head (default false).
// #define CAMERA_UPSIDE_DOWN true

// The same secret as in brain/robot_key.txt on the PC. stt_server.py refuses requests that come
// through the internet (Cloudflare Tunnel) without it.
// #define ROBOT_KEY      "a-long-random-secret"
// Optional: a Cloudflare Access service token (README), checked by Cloudflare before the PC sees anything.
// #define CF_ACCESS_ID     "xxxxxxxx.access"
// #define CF_ACCESS_SECRET "xxxxxxxxxxxxxxxx"

// Optional: the robot's own Wi-Fi network, used when none of the networks above can be reached.
// Join it from the PC; the robot then uses the port and path of the first address above with the
// PC's new address. The password needs at least 8 characters. Leave these out to use the defaults.
// With several robots, give each its own name here (e.g. "Furby-Robot").
#define AP_SSID   "Happy-Robot"
#define AP_PASS   "happy1234"

// Older format, still works instead of WIFI_LIST: WIFI_SSID / WIFI_PASS / STT_URL, and optionally
// WIFI2_SSID / WIFI2_PASS / STT_URL_REMOTE as a second network.
