// Wi-Fi: joining a known network, the robot's own network without a router, roaming.
#include "RobotInternal.h"
#include <WiFi.h>
#include <ESPmDNS.h>

// What a display shows while the robot connects (see RobotState.h)
volatile bool     wifiScanning = false;  // looking around for the known networks
volatile int      wifiTrying   = -1;     // the entry of wifiNets being joined now (-1 = none)
volatile uint32_t wifiInRange  = 0;      // bit i = robotConfig.wifiNets[i] was found by the scan
volatile uint32_t wifiFailed   = 0;      // bit i = joining robotConfig.wifiNets[i] failed (red)
volatile bool     wifiProblemShown = false; // the Wi-Fi screen shows the problem text
const unsigned long PROBLEM_SHOW_MS = 3000;
const int MAX_NETS = 32;                 // a bit each in wifiInRange and wifiFailed

// Access point mode: when the router can't be reached, the robot makes its own Wi-Fi network.
// Join it from the PC; the PC gets an address from the robot (e.g. 192.168.4.2), and the robot sends
// its recordings to that address, using the port and path from the first network's url.
// Restart the robot to go back to the router.
volatile bool apMode = false;
volatile uint32_t apClientIp = 0;   // the last computer that joined the robot's network (0 = none yet)

// Joining a network (see tryNetwork): what the router said. authFails = how many times in a row
// it refused the password, lastReason = why it last dropped the robot, staJoined = the robot got in
// (but may still be waiting for an IP address).
volatile int authFails = 0;
volatile uint8_t lastReason = 0;
volatile bool staJoined = false;

bool isAuthReason(uint8_t r) {   // the reasons a wrong password gives (WPA2: the handshake fails, or the auth itself)
  return r == WIFI_REASON_AUTH_FAIL || r == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT ||
         r == WIFI_REASON_HANDSHAKE_TIMEOUT || r == WIFI_REASON_MIC_FAILURE;
}

void onApEvent(arduino_event_id_t event, arduino_event_info_t info) {
  if (event == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
    uint8_t r = info.wifi_sta_disconnected.reason;
    lastReason = r;
    staJoined = false;
    authFails = isAuthReason(r) ? authFails + 1 : 0;
  } else if (event == ARDUINO_EVENT_WIFI_STA_CONNECTED) {
    staJoined = true;
  } else if (event == ARDUINO_EVENT_WIFI_AP_STAIPASSIGNED) {
    apClientIp = info.wifi_ap_staipassigned.ip.addr;
    Serial.printf("Wi-Fi: a computer joined %s's network, IP %s\n", robotTitle(), IPAddress(apClientIp).toString().c_str());
  } else if (event == ARDUINO_EVENT_WIFI_AP_STADISCONNECTED && WiFi.softAPgetStationNum() == 0) {
    apClientIp = 0;
    Serial.println("Wi-Fi: the computer left the robot's network");
  }
}

void startAccessPoint() {
  WiFi.disconnect(true);
  WiFi.mode(WIFI_AP);
  WiFi.setSleep(false);
  if (!WiFi.softAP(robotConfig.apSsid, robotConfig.apPass)) {
    Serial.println("Wi-Fi: could not start the robot's own network (the password must be 8+ characters)");
    return;
  }
  apMode = true;
  Serial.printf("Wi-Fi: started %s's own network \"%s\" (password \"%s\"), its IP %s\n",
                robotTitle(), robotConfig.apSsid, robotConfig.apPass, WiFi.softAPIP().toString().c_str());
  Serial.println("Wi-Fi: join it from the PC and run stt_server.py there.");
}

// The host part of STT_URL: where it starts and ends.
void urlHostSpan(const String& url, int& hostStart, int& hostEnd) {
  hostStart = url.indexOf("://");
  hostStart = hostStart < 0 ? 0 : hostStart + 3;
  hostEnd = hostStart;
  while (hostEnd < (int)url.length() && url[hostEnd] != ':' && url[hostEnd] != '/') hostEnd++;
}

// The PC's address when STT_URL uses its name (e.g. http://MSI.local:8000/talk), found with
// mDNS. Cleared when a request fails, so a PC that got a new address is looked up again.
IPAddress serverIp;

// The Wi-Fi network the robot is on (or trying): an entry of wifiNets.
int wifiNet = 0;
const char* wifiSsid = "";
const char* wifiPass = "";

// The PC's url on a network: its own, or the first network's when it has none.
const char* netUrl(int i) {
  return strlen(robotConfig.wifiNets[i].url) ? robotConfig.wifiNets[i].url : robotConfig.wifiNets[0].url;
}

// The address to send recordings to: the url of the network the robot is on; with a .local name,
// the address the name stands for; in access point mode, the PC that joined the robot's network
// (with the port and path of the first network's url).
String lookupFailed;              // the .local name mDNS couldn't find ("" = none)

String serverUrl() {
  lookupFailed = "";
  String url = netUrl(apMode ? 0 : wifiNet);
  int hostStart, hostEnd;
  urlHostSpan(url, hostStart, hostEnd);
  IPAddress ip;
  if (apMode) {
    ip = IPAddress(apClientIp);
  } else {
    String host = url.substring(hostStart, hostEnd);
    if (!host.endsWith(".local")) return url;
    if (serverIp == IPAddress()) {
      static bool mdnsStarted = false;
      if (!mdnsStarted) mdnsStarted = MDNS.begin(robotConfig.name);
      String name = host.substring(0, host.length() - 6);   // without ".local"
      for (int i = 0; i < 3 && serverIp == IPAddress(); i++) serverIp = MDNS.queryHost(name, 2000);
      if (serverIp == IPAddress()) {
        Serial.printf("Wi-Fi: can't find %s - is the PC on, and its network set to Private?\n", host.c_str());
        lookupFailed = host;     // the display says so if the request fails too
        return url;              // HTTPClient tries the name itself and reports the failure
      }
      Serial.printf("Wi-Fi: %s is %s\n", host.c_str(), serverIp.toString().c_str());
    }
    ip = serverIp;
  }
  return url.substring(0, hostStart) + ip.toString() + url.substring(hostEnd);
}

// A wrong password: two refusals in a row (one alone can be a weak signal), on a network the scan found.
const int WRONG_PASS_FAILS = 2;
const int WEAK_SCAN_DBM = -85;   // a network the scan heard this weakly is probably too far away

// Stops joining a network for good. A plain WiFi.disconnect() isn't enough: the core's
// auto-reconnect starts the same join again, and the next WiFi.begin() is then refused
// ("sta is connecting, cannot set config") - the robot would keep trying the old network.
void stopJoining() {
  WiFi.setAutoReconnect(false);
  WiFi.disconnect();
  for (int i = 0; i < 20 && WiFi.status() != WL_DISCONNECTED && WiFi.status() != WL_IDLE_STATUS; i++) delay(50);
}

// Joining robotConfig.wifiNets[i] failed: red in the list, the reason on the screen for PROBLEM_SHOW_MS.
void networkFailed(int i, const char* line1, const char* line2, const char* hint) {
  Serial.printf("\nWi-Fi: %s: %s %s - %s (router's last reason: %d)\n", robotConfig.wifiNets[i].ssid, line1, line2, hint, lastReason);
  stopJoining();
  if (i < 32) wifiFailed |= 1u << i;
  setProblem(line1, line2, true);
  wifiProblemShown = true;
  delay(PROBLEM_SHOW_MS);        // time to read it
  wifiProblemShown = false;
}

// Tries to join robotConfig.wifiNets[i] for up to ROUTER_WAIT_MS. Returns true when connected.
// inRange / rssi / auth: what the scan saw of it. When it fails, the display says why (networkFailed);
// the clear cases (wrong password, unsupported security, router full) are given up right away.
bool tryNetwork(int i, bool inRange, int rssi, wifi_auth_mode_t auth) {
  wifiNet = i;
  wifiSsid = robotConfig.wifiNets[i].ssid;
  wifiPass = robotConfig.wifiNets[i].pass;
  wifiTrying = i;                // the display shows it in yellow
  if (inRange && (auth == WIFI_AUTH_WPA2_ENTERPRISE || auth == WIFI_AUTH_WPA3_ENTERPRISE ||
                  auth == WIFI_AUTH_WPA2_WPA3_ENTERPRISE)) {
    networkFailed(i, "Network found, needs", "a user login", "enterprise Wi-Fi (user name + password) isn't supported");
    return false;
  }
  stopJoining();                 // whatever join was still going on (see stopJoining)
  delay(100);                    // its "disconnected" event comes now, not counted against this network
  Serial.printf("Wi-Fi: connecting to %s", wifiSsid);
  authFails = 0;
  lastReason = 0;
  staJoined = false;
  WiFi.setAutoReconnect(true);   // retries within ROUTER_WAIT_MS (a refused password is counted twice)
  WiFi.begin(wifiSsid, wifiPass);
  unsigned long t0 = millis();
  while (WiFi.status() != WL_CONNECTED) {
    delay(300); Serial.print(".");
    uint8_t r = lastReason;
    if (inRange && authFails >= WRONG_PASS_FAILS) {
      networkFailed(i, "Network found,", "wrong password", "check it in secrets.h");
      return false;
    }
    if (r == WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY || r == WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD) {
      networkFailed(i, "Network found, its", "security unsupported", "e.g. WPA3-only: allow WPA2 on the router");
      return false;
    }
    if (r == WIFI_REASON_ASSOC_TOOMANY) {
      networkFailed(i, "Network found,", "router is full", "too many devices on it");
      return false;
    }
    if (millis() - t0 > ROUTER_WAIT_MS) {
      if (staJoined)
        networkFailed(i, "Joined, but got", "no IP address", "the router's DHCP didn't answer");
      else if (!inRange || r == WIFI_REASON_NO_AP_FOUND)
        networkFailed(i, "Network not found", "(or 5 GHz only)", "check the name; the ESP32 needs 2.4 GHz");
      else if (rssi < WEAK_SCAN_DBM || r == WIFI_REASON_BEACON_TIMEOUT)
        networkFailed(i, "Network found,", "signal too weak", "move closer to the router");
      else if (isAuthReason(r))
        networkFailed(i, "Network found,", "wrong password?", "check it in secrets.h");
      else
        networkFailed(i, "Network found,", "no answer", "the router didn't let the robot in");
      return false;
    }
  }
  return true;
}

// Joins the first network of wifiNets that's in range (in the list's order). If none of them
// works, the robot starts its own network.
void connectWifi() {
  if (apMode || WiFi.status() == WL_CONNECTED) return;
  wifiInRange = 0;               // the display lists the networks while the robot connects
  wifiFailed = 0;
  wifiTrying = -1;
  wifiScanning = true;
  robotState = STATE_CONNECT;
  static bool eventsHooked = false;
  if (!eventsHooked) { WiFi.onEvent(onApEvent); eventsHooked = true; }
  WiFi.setHostname(robotConfig.name);  // name shown in the router's client list; must come before WiFi.mode()
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  // Mesh (e.g. Deco): several access points share one SSID. The default fast scan joins the
  // first one it hears; scan all channels and join the one with the strongest signal instead.
  WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);
  WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);

  // which of the known networks are in range
  Serial.println("Wi-Fi: looking for known networks...");
  const int count = min(robotConfig.wifiNetCount, MAX_NETS);
  bool inRange[MAX_NETS] = {};
  int rssi[MAX_NETS];                              // its strongest access point, dBm
  wifi_auth_mode_t auth[MAX_NETS];                 // its security
  int seen = 0;
  int found = WiFi.scanNetworks();
  for (int i = 0; i < count; i++) {
    rssi[i] = -127;
    auth[i] = WIFI_AUTH_WPA2_PSK;
    if (!strlen(robotConfig.wifiNets[i].ssid)) continue;            // an unused entry
    for (int j = 0; j < found; j++) {
      if (WiFi.SSID(j) != robotConfig.wifiNets[i].ssid || WiFi.RSSI(j) <= rssi[i]) continue;
      inRange[i] = true;
      rssi[i] = WiFi.RSSI(j);
      auth[i] = WiFi.encryptionType(j);
    }
    if (inRange[i]) { seen++; if (i < 32) wifiInRange |= 1u << i; }
    if (inRange[i]) Serial.printf("  %d. %-24s in range, %d dBm\n", i + 1, robotConfig.wifiNets[i].ssid, rssi[i]);
    else            Serial.printf("  %d. %-24s -\n", i + 1, robotConfig.wifiNets[i].ssid);
  }
  WiFi.scanDelete();
  wifiScanning = false;

  // the ones in range, in the list's order; none in range (or a hidden network): try them all
  for (int i = 0; i < count; i++) {
    if (!strlen(robotConfig.wifiNets[i].ssid) || (seen && !inRange[i])) continue;
    if (tryNetwork(i, inRange[i], rssi[i], auth[i])) {
      serverIp = IPAddress();     // another network: look the PC's .local name up again
      Serial.printf("\nWi-Fi: connected to %s, IP %s, access point %s (channel %d, %d dBm)\n",
                    wifiSsid, WiFi.localIP().toString().c_str(), WiFi.BSSIDstr().c_str(),
                    WiFi.channel(), WiFi.RSSI());
      Serial.printf("Wi-Fi: talking to %s\n", netUrl(i));
      wifiTrying = -1;
      robotState = STATE_IDLE;       // the network list goes, the face comes back
      return;
    }
  }
  wifiTrying = -1;
  startAccessPoint();
  robotState = STATE_IDLE;
}

// Held while the robot talks to the PC, and while roaming, so a switch never cuts off a request.
SemaphoreHandle_t wifiLock = nullptr;

// Scans for the same network name and moves to a clearly stronger access point, if there is one.
// Returns true if the robot switched.
bool roamToStrongerAp(bool weak) {
  int current = WiFi.RSSI();
  String currentBssid = WiFi.BSSIDstr();
  if (weak) Serial.printf("Wi-Fi: weak signal (%d dBm), looking for a closer access point...\n", current);
  int found = WiFi.scanNetworks(false, false, false, 120);   // ~120 ms per channel, stays connected
  int best = -1;
  for (int i = 0; i < found; i++) {
    if (WiFi.SSID(i) != wifiSsid || WiFi.BSSIDstr(i) == currentBssid) continue;
    if (best < 0 || WiFi.RSSI(i) > WiFi.RSSI(best)) best = i;
  }
  if (best < 0 || WiFi.RSSI(best) < current + ROAM_BETTER_DB) {
    if (weak) Serial.println("Wi-Fi: no stronger access point, staying.");
    WiFi.scanDelete();
    return false;
  }
  uint8_t bssid[6];
  memcpy(bssid, WiFi.BSSID(best), 6);
  int channel = WiFi.channel(best);
  Serial.printf("Wi-Fi: switching from %s (%d dBm) to %s (channel %d, %d dBm)\n", currentBssid.c_str(),
                current, WiFi.BSSIDstr(best).c_str(), channel, WiFi.RSSI(best));
  WiFi.scanDelete();
  WiFi.begin(wifiSsid, wifiPass, channel, bssid);
  unsigned long t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 10000) delay(100);
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("Wi-Fi: that access point didn't answer, joining the strongest one again");
    WiFi.begin(wifiSsid, wifiPass);     // falls back to the scan-and-pick-strongest join
    t0 = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - t0 < 10000) delay(100);
  }
  if (WiFi.status() == WL_CONNECTED)
    Serial.printf("Wi-Fi: now on %s (channel %d, %d dBm)\n",
                  WiFi.BSSIDstr().c_str(), WiFi.channel(), WiFi.RSSI());
  return true;
}

// Runs in the background: every ROAM_SCAN_MS, and as soon as the signal turns weak, looks for the
// strongest access point of the same network and moves to it.
void wifiTask(void*) {
  unsigned long lastScanAt = millis();
  int weakCount = 0;
  while (true) {
    vTaskDelay(pdMS_TO_TICKS(ROAM_POLL_MS));
    if (apMode || WiFi.status() != WL_CONNECTED) { weakCount = 0; lastScanAt = millis(); continue; }
    // a few weak readings in a row, so one dip doesn't start a scan
    weakCount = WiFi.RSSI() < ROAM_WEAK_DBM ? weakCount + 1 : 0;
    unsigned long since = millis() - lastScanAt;
    bool weak = weakCount >= ROAM_WEAK_READINGS && since >= ROAM_WEAK_RETRY_MS;
    if (!weak && since < ROAM_SCAN_MS) continue;
    if (xSemaphoreTake(wifiLock, 0) != pdTRUE) continue;   // busy talking to the PC: try again in a second
    roamToStrongerAp(weak);
    xSemaphoreGive(wifiLock);
    weakCount = 0;
    lastScanAt = millis();
  }
}
