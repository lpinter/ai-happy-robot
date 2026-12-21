// The talk with the PC: sending a recording, getting the answer, and what comes with it.
#include "RobotInternal.h"
#include <WiFi.h>

size_t pendingSamples = 0;       // pcm holds something you said while the robot was thinking, to send next

// Something's wrong, in two short lines: on the Serial Monitor, and on the robot if it can show it.
// connecting = while joining a network, else talking to the PC failed (until an answer comes through again).
static bool problemUp = false;
void setProblem(const char* line1, const char* line2, bool connecting) {
  problemUp = !connecting;
  robotBody->problem(line1, line2, connecting);
  Serial.printf("Problem: %s %s\n", line1, line2);
}

void clearProblem() {
  if (!problemUp) return;
  problemUp = false;
  robotBody->problemGone();
}

// The server URL-encodes the text headers; turn "%C3%A9" etc. back into characters.
String urlDecode(const String& s) {
  String out;
  for (size_t i = 0; i < s.length(); i++) {
    if (s[i] == '%' && i + 2 < s.length()) {
      out += (char)strtol(s.substring(i + 1, i + 3).c_str(), nullptr, 16);
      i += 2;
    } else {
      out += s[i];
    }
  }
  return out;
}

// A request to the PC failed with this HTTP code (negative = HTTPClient's own errors): puts the
// likely reason under the face (setProblem), in two lines of up to 21 characters.
void showRequestProblem(int code, const String& url) {
  char buf[24];
  bool https = url.startsWith("https://");
  int hostStart, hostEnd;
  urlHostSpan(url, hostStart, hostEnd);
  String host = url.substring(hostStart, hostEnd);
  if (lookupFailed.length()) {                               // mDNS didn't find PCNAME.local
    snprintf(buf, sizeof(buf), "%.21s", lookupFailed.c_str());
    setProblem("Can't find the PC", buf, false);
  } else if (code == HTTPC_ERROR_CONNECTION_REFUSED) {       // -1: couldn't connect at all
    IPAddress ip;
    if (https && !WiFi.hostByName(host.c_str(), ip))
      setProblem("No internet, or", "server name unknown", false);
    else if (https)
      setProblem("Can't connect to", "the server (https)", false);
    else
      setProblem("PC doesn't answer:", "server off? firewall?", false);
  } else if (code == HTTPC_ERROR_READ_TIMEOUT) {             // -11
    setProblem("No answer in 60 s:", "PC busy or too slow", false);
  } else if (code == HTTPC_ERROR_SEND_HEADER_FAILED || code == HTTPC_ERROR_SEND_PAYLOAD_FAILED ||
             code == HTTPC_ERROR_NOT_CONNECTED || code == HTTPC_ERROR_CONNECTION_LOST ||
             code == HTTPC_ERROR_STREAM_WRITE) {
    setProblem("Connection lost:", "Wi-Fi signal weak?", false);
  } else if (code == 401 || code == 403) {
    setProblem("Server refused:", "wrong ROBOT_KEY", false);
  } else if (code == 502 || code == 503 || code == 504 || code == 530) {
    setProblem(https ? "Tunnel can't reach" : "Server can't answer", https ? "the PC: is it on?" : "(is it starting?)", false);
  } else if (code == 404) {
    setProblem("Wrong server path:", "url must end in /talk", false);
  } else if (code >= 500) {
    snprintf(buf, sizeof(buf), "error %d", code);
    setProblem("The server failed:", buf, false);
  } else {
    snprintf(buf, sizeof(buf), "%d", code);
    setProblem("Request failed, code", buf, false);
  }
}

// Starts a request to the PC: the address, the secrets and what every request tells it (which
// robot, its settings). Waits up to 60 s for the answer: Whisper + Gemma + Kokoro, and the first
// request after a restart is slower. tls is only used for https:// (the Cloudflare Tunnel); declare
// it before http, so it outlives it.
void beginRequest(NetworkClientSecure& tls, HTTPClient& http, const String& url, const char* contentType) {
  http.setTimeout(60000);
  if (url.startsWith("https://")) {
    tls.useBuiltinCACertBundle();  // checks the server's certificate against the usual root CAs
    http.begin(tls, url);
  } else {
    http.begin(url);
  }
  // the secret stt_server.py asks for on requests through the tunnel (sent on the home network too, harmless)
  if (strlen(robotConfig.key)) http.addHeader("X-Robot-Key", robotConfig.key);
  if (url.startsWith("https://") && strlen(robotConfig.cfAccessId)) {   // Cloudflare Access service token: checked before the PC sees anything
    http.addHeader("CF-Access-Client-Id", robotConfig.cfAccessId);
    http.addHeader("CF-Access-Client-Secret", robotConfig.cfAccessSecret);
  }
  http.addHeader("Content-Type", contentType);
  http.addHeader("X-Robot-Name", robotConfig.name);              // which robot: its own personality and memory
  String body = robotBody->abilities();                     // so the AI knows what this robot can do
  if (robotConfig.useCamera) body += body.length() ? ",camera" : "camera";
  http.addHeader("X-Robot-Body", body.length() ? body : String("none"));
  http.addHeader("X-Robot-Settings", settingsHeader());   // so the AI knows the current settings
}

// A request to the PC failed (code = HTTP status, negative = HTTPClient's own errors): says why on
// the Serial Monitor and under the face, shows the sad face for a moment.
void requestFailed(HTTPClient& http, int code, const String& url) {
  Serial.printf("HTTP error %d: %s (%s)\n", code, http.errorToString(code).c_str(), url.c_str());
  if (code == 401 || code == 403)
    Serial.println("Refused: ROBOT_KEY in secrets.h must match brain/robot_key.txt (or check the Cloudflare Access token)");
  else if (code == 502 || code == 530)
    Serial.println("Cloudflare can't reach the PC: is it on, with cloudflared and stt_server.py running?");
  // -1/-3 (can't connect / upload cut off) with a weak signal = Wi-Fi range, not the server
  if (!apMode) Serial.printf("Wi-Fi signal: %d dBm (below -75 is weak)\n", WiFi.RSSI());
  http.end();
  showRequestProblem(code, url);          // under the face until an answer comes through
  if (code < 0) serverIp = IPAddress();   // look the PC's name up again next time
  robotState = STATE_SAD;
  delay(1500);                 // show the sad face for a moment
  robotState = STATE_IDLE;
}

// Downloads the spoken answer (len bytes) into `reply`. Returns how many bytes arrived.
size_t downloadReply(HTTPClient& http, int len) {
  size_t want = min((size_t)len, MAX_REPLY_BYTES) & ~(size_t)1;
  WiFiClient* stream = http.getStreamPtr();
  size_t got = 0;
  unsigned long t0 = millis();
  while (got < want && millis() - t0 < 20000) {
    size_t avail = stream->available();
    if (avail) got += stream->readBytes(reply + got, min(avail, want - got));
    else delay(1);
  }
  return got;
}

// Sends the recording. needName = the server should only answer if it hears "Happy".
// Returns true if the robot answered.
bool talkToRobotLocked(size_t samples, bool needName);
bool talkToRobot(size_t samples, bool needName) {
  xSemaphoreTake(wifiLock, portMAX_DELAY);   // waits if a roam is in progress
  bool answered = talkToRobotLocked(samples, needName);
  xSemaphoreGive(wifiLock);
  return answered;
}

bool talkToRobotLocked(size_t samples, bool needName) {
  connectWifi();
  if (apMode && apClientIp == 0) {
    Serial.printf("No computer has joined \"%s\" yet - nobody to send this to.\n", robotConfig.apSsid);
    robotState = STATE_SAD;
    delay(1500);
    robotState = STATE_IDLE;
    return false;
  }
  // remember where the voice came from now: thinking can take longer than GAZE_HOLD_MS
  // and start turning toward it right away, while the robot thinks (if it can turn its head)
  bool heardSide = robotConfig.twoMics && (long)(gazeUntil - millis()) > 0;
  float voicePan = gazeAngle;
  if (robotConfig.twoMics && !heardSide) Serial.println("Couldn't tell where the voice came from: not turning.");
  // Waiting for "Happy": turn only once the PC says the words were for Happy, so room sounds
  // that start a recording don't make the head turn there and back. A follow-up is always
  // answered: turn right away, while the robot thinks.
  if (heardSide && !needName) robotBody->faceVoice(voicePan);
  robotState = STATE_THINK;
  NetworkClientSecure tls;       // only for https:// (the Cloudflare Tunnel); declared first, so it outlives http
  HTTPClient http;
  String url = serverUrl();
  beginRequest(tls, http, url, "application/octet-stream");
  http.addHeader("X-Robot-Wake", needName ? "1" : "0");
  // the room noise goes just in front of the recording (pcm has room for it there)
  size_t noiseN = noiseClipFilled;
  int16_t* body = pcm - noiseN;
  for (size_t i = 0; i < noiseN; i++)    // oldest first
    body[i] = noiseClip[(noiseClipHead + NOISE_CLIP - noiseN + i) % NOISE_CLIP];
  http.addHeader("X-Robot-Noise", String(noiseN));   // samples of room noise before the speech
  const char* keys[] = {"X-Robot-Text", "X-Robot-Reply", "X-Robot-Ignored", "X-Robot-Head", "X-Robot-Set", "X-Robot-Show"};
  http.collectHeaders(keys, 6);

  int code = http.POST((uint8_t*)body, (noiseN + samples) * sizeof(int16_t));
  if (code != 200) {
    requestFailed(http, code, url);
    return false;
  }
  clearProblem();                // the PC answered: any old problem is gone
  String heard = urlDecode(http.header("X-Robot-Text"));
  Serial.printf("You:   %s\n", heard.c_str());
  bool ignored = http.header("X-Robot-Ignored") == "1";
  if (heard.length()) robotBody->heard(heard, !ignored);
  if (ignored) {
    Serial.printf("(not talking to %s - say its name to wake it)\n", robotTitle());
    http.end();
    robotState = STATE_IDLE;        // it wasn't for the robot: the head never turned
    return false;
  }
  if (heardSide && needName) robotBody->faceVoice(voicePan);
  if (http.header("X-Robot-Text").length()) robotBody->addressed();
  Serial.printf("%s: %s\n", robotTitle(), urlDecode(http.header("X-Robot-Reply")).c_str());
  String head = http.header("X-Robot-Head");
  if (head.length()) Serial.printf("Head:  %s\n", head.c_str());
  String set = http.header("X-Robot-Set");
  if (set.length()) applySettings(set);   // before playing, so "is this quieter?" already is
  // "Happy, show / hide ...": something on the robot's display (what: see RobotBody::show). It goes up
  // (or away) right now; the settings list only after the answer (see answered)
  String show = http.header("X-Robot-Show");
  bool showSettings = show == "settings";
  if (show.length()) robotBody->show(show);

  // "Happy, what do you see?": after "Let me look." it takes a photo and sends it to /see
  bool look = show == "see";
  // "Happy, look around (and tell me where you are)": after "Let me look around." it turns its head
  // left, ahead and right, takes a photo at each and sends them to /see
  bool around = show == "look_around";

  // download the whole answer first, then play it (no gaps if Wi-Fi stutters)
  int len = http.getSize();
  if (len <= 0) {                // nothing heard: the list (if shown) stays
    Serial.println("(nothing to say)");
    http.end();
    if (look) return lookAndTell();
    if (around) return lookAround();
    robotBody->answered(show, false);
    robotState = STATE_IDLE;
    return showSettings;
  }
  size_t got = downloadReply(http, len);
  http.end();
  // Talking while the robot was thinking: let them finish first (the mic buffer has it all), then
  // answer, and send what they said next (loop). The PC already got the recording, so pcm is free.
  if (LISTEN_WHILE_THINKING && speechInBuffer()) {
    Serial.println("You're talking - waiting until you're done.");
    pendingSamples = listenForSpeech(micBuffered() + 10);
    if (pendingSamples) Serial.printf("Heard %.1f s while thinking, sending it after the answer.\n",
                                      pendingSamples / (float)SAMPLE_RATE);
  }
  Serial.printf("Speaking %.1f s...\n", got / 2.0f / SAMPLE_RATE);
  if (head.length()) robotBody->gesture(head);   // move while speaking
  robotState = STATE_SPEAK;
  bool interrupted = playReply(got);
  robotBody->finishGesture();
  robotBody->answered(show, true);
  robotState = STATE_IDLE;
  if (interrupted) return true;  // you're talking: listen to you instead of looking
  if (look) lookAndTell();
  if (around) lookAround();
  return true;
}
