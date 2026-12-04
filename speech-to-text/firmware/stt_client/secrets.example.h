// Copy this file to speech-to-text/robots/<name>/secrets.h (one per robot) and fill in your values.
// `make upload <name>` builds the sketch with that robot's secrets.h.
// secrets.h is gitignored so your Wi-Fi password never ends up in git.
#pragma once
#define WIFI_SSID "your-wifi-name"
#define WIFI_PASS "your-wifi-password"
#define STT_URL   "http://192.168.x.x:8000/talk"  // your PC's IPv4 ( from ipconfig), path /talk

// Which robot this is (lowercase, the same as its folder name). The PC gives each robot its own
// personality, wake word (its name) and memory from robots/<name>/. Leave it out for "happy".
// #define ROBOT_NAME "furby"

// Optional: away from home (e.g. your phone's hotspot). When WIFI_SSID isn't in range, Happy
// joins WIFI2_SSID and sends its recordings over the internet to STT_URL_REMOTE (the Cloudflare
// Tunnel to the home PC, see the README: "Using Happy away from home"). The hotspot must be 2.4 GHz.
// #define WIFI2_SSID     "your-phone-hotspot"
// #define WIFI2_PASS     "hotspot-password"
// #define STT_URL_REMOTE "https://robots.example.org/talk"
// The same secret as in brain/happy_key.txt on the PC. stt_server.py refuses requests that come
// through the tunnel without it.
// #define HAPPY_KEY      "a-long-random-secret"
// Optional: a Cloudflare Access service token (README), checked by Cloudflare before the PC sees anything.
// #define CF_ACCESS_ID     "xxxxxxxx.access"
// #define CF_ACCESS_SECRET "xxxxxxxxxxxxxxxx"

// Optional: Happy's own Wi-Fi network, used when the router can't be reached.
// With several robots, give each its own name here (e.g. "Furby-Robot").
// Join it from the PC; Happy then uses the port and path of STT_URL with the PC's new address.
// The password needs at least 8 characters. Leave these out to use the defaults below.
#define AP_SSID   "Happy-Robot"
#define AP_PASS   "happy1234"
