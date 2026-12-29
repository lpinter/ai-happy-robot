// The camera: "what do you see?" and "look around".
// The OV2640/OV3660 on the Freenove ESP32-S3 CAM's ribbon socket (pins fixed by the board, same as
// firmware/tests/cam_snap). It's only on while taking a photo: turned on, its picture shown on the
// display for CAMERA_PREVIEW_MS (time to get into the picture, and for its exposure and white balance
// to settle), one 640x480 JPEG taken, turned off again (saves power and memory, and keeps its clock
// away from the mic).
// The camera's 6 MHz clock (XCLK) comes from LEDC timer 3 / channel 7: the servos' ledcAttach()
// takes the lowest free channels (0, 1, 2 on timers 0 and 1), so the two never share one.
#include "RobotInternal.h"

volatile int  previewPercent = 0;       // how close the photo is (100 = it's taken)
volatile bool previewThinking = false;  // the photo is taken and the PC is looking at it: a preview stays
                                        // up until the robot speaks
volatile bool previewAround = false;    // "look around" instead of "what do you see?"

const int GARBLED_RETRIES = 3;          // a photo the display can't decode is taken again this many times

// The next frame, shown on the display (percent = the bar under it). A frame the display can't decode
// (garbled on its way down the camera cable) is thrown away and the next one taken, up to
// GARBLED_RETRIES times. nullptr = no frame. Give it back with esp_camera_fb_return().
static camera_fb_t* nextShownFrame(int percent) {
  for (int tries = 0;; tries++) {
    camera_fb_t* fb = esp_camera_fb_get();
    if (!fb || !robotBody->showsPreview() || robotBody->preview(fb, percent) || tries >= GARBLED_RETRIES)
      return fb;
    Serial.println("Camera: garbled frame, taking another");
    esp_camera_fb_return(fb);
  }
}

bool cameraOn() {
  camera_config_t c = {};
  c.pin_pwdn = -1;
  c.pin_reset = -1;
  c.pin_xclk = 15;
  c.pin_sccb_sda = 4;
  c.pin_sccb_scl = 5;
  c.pin_d7 = 16;
  c.pin_d6 = 17;
  c.pin_d5 = 18;
  c.pin_d4 = 12;
  c.pin_d3 = 10;
  c.pin_d2 = 8;
  c.pin_d1 = 9;
  c.pin_d0 = 11;
  c.pin_vsync = 6;
  c.pin_href = 7;
  c.pin_pclk = 13;
  c.xclk_freq_hz = 6000000;   // 6 MHz = OV5640 minimum; low clock keeps a long camera cable readable
  c.ledc_timer = LEDC_TIMER_3;
  c.ledc_channel = LEDC_CHANNEL_7;
  c.pixel_format = PIXFORMAT_JPEG;
  c.frame_size = FRAMESIZE_VGA;      // 640x480: plenty for the AI, ~30-60 KB to send
  c.jpeg_quality = 10;               // lower = better quality
  c.fb_count = 1;
  c.fb_location = CAMERA_FB_IN_PSRAM;
  c.grab_mode = CAMERA_GRAB_LATEST;
  esp_err_t err = esp_camera_init(&c);
  if (err != ESP_OK) {
    Serial.printf("Camera init FAILED: 0x%x (%s)\n", err, esp_err_to_name(err));
    return false;
  }
  // This robot's camera gives a mirror image by default, so exactly one direction is always flipped:
  // top-to-bottom when it's mounted upside down, left-to-right when it isn't (the two differ by half
  // a turn; flipping both or neither gives a mirror image). Toggled from what the sensor starts with,
  // as some sensors (OV3660) already start flipped.
  sensor_t* s = esp_camera_sensor_get();
  if (robotConfig.cameraUpsideDown) s->set_vflip(s, !s->status.vflip);
  else                    s->set_hmirror(s, !s->status.hmirror);
  return true;
}

// With the camera already on: shows what it sees on the display for previewMs (with the bar of
// dashes growing to 100%), then takes one photo (nullptr = failed) and leaves it on the display.
// Give it back with esp_camera_fb_return().
camera_fb_t* snapPhoto(int previewMs) {
  previewPercent = 0;
  previewThinking = false;
  robotState = robotBody->showsPreview() ? STATE_PHOTO : STATE_LISTEN;
  unsigned long t0 = millis();
  for (unsigned long gone; (gone = millis() - t0) < (unsigned long)previewMs;) {
    camera_fb_t* fb = esp_camera_fb_get();
    if (!fb) break;
    if (robotBody->showsPreview()) robotBody->preview(fb, gone * 100 / previewMs);
    esp_camera_fb_return(fb);
  }
  camera_fb_t* fb = nextShownFrame(100);        // the photo itself, with the full bar
  if (!fb) {
    Serial.println("Camera: no frame");
    return nullptr;
  }
  if (robotBody->showsPreview()) delay(700);    // long enough to see it
  return fb;
}

// With the camera already on: takes one photo right away, no preview (for "look around"). The first
// dropFrames frames are thrown away: the camera keeps one from before the head turned. percent = how
// full the bar under the photo is. nullptr = failed. Give it back with esp_camera_fb_return().
camera_fb_t* snapNow(int dropFrames, int percent) {
  for (int i = 0; i < dropFrames; i++) {
    camera_fb_t* old = esp_camera_fb_get();
    if (!old) break;
    esp_camera_fb_return(old);
  }
  camera_fb_t* fb = nextShownFrame(percent);    // stays up while the head turns to the next spot
  if (!fb) {
    Serial.println("Camera: no frame");
    return nullptr;
  }
  if (robotBody->showsPreview()) {
    previewThinking = false;
    robotState = STATE_PHOTO;
  }
  return fb;
}

// Turns the camera on and takes one photo after CAMERA_PREVIEW_MS (see snapPhoto). nullptr = failed
// (the camera is off again). Give it back with esp_camera_fb_return() and turn the camera off with
// esp_camera_deinit().
camera_fb_t* takePhoto() {
  if (!cameraOn()) return nullptr;
  camera_fb_t* fb = snapPhoto(CAMERA_PREVIEW_MS);
  if (!fb) esp_camera_deinit();
  return fb;
}

// No camera, or it failed: say so on the display. Always false (= the robot didn't answer).
bool cameraProblem(bool failed) {
  if (!failed) {
    Serial.println("No camera (USE_CAMERA = false)");
    setProblem("No camera:", "USE_CAMERA is false", false);
    robotState = STATE_IDLE;
    return false;
  }
  setProblem("Camera failed:", "see Serial Monitor", false);
  robotState = STATE_SAD;
  delay(1500);
  robotState = STATE_IDLE;
  return false;
}

// The address of another service on the PC: the one of /talk with this path ("/see") at the end.
static String pcUrl(const char* path) {
  String url = serverUrl();
  if (url.endsWith("/talk")) url = url.substring(0, url.length() - 5) + path;
  return url;
}

// Sends photos to the PC's /see (the address of /talk with /see at the end), which answers like
// /talk does, and speaks the answer. One photo: body = the JPEG, photos = "". Several: body = the
// JPEGs one after the other, photos = where each was taken and how long it is ("left=31234,ahead=...").
// done() runs right after the upload (turns the camera off). Returns true if the robot answered.
bool sendToSee(const uint8_t* body, size_t bodyLen, const String& photos, void (*done)()) {
  if (robotBody->showsPreview()) previewThinking = true;   // the (last) photo stays up while the PC looks at it
  else robotState = STATE_THINK;
  NetworkClientSecure tls;
  HTTPClient http;
  String url = pcUrl("/see");
  beginRequest(tls, http, url, "image/jpeg");
  if (photos.length()) http.addHeader("X-Robot-Photos", photos);
  const char* keys[] = {"X-Robot-Reply", "X-Robot-Head"};
  http.collectHeaders(keys, 2);
  int code = http.POST((uint8_t*)body, bodyLen);
  done();
  if (code != 200) {
    requestFailed(http, code, url);
    return false;
  }
  clearProblem();
  Serial.printf("%s: %s\n", robotTitle(), urlDecode(http.header("X-Robot-Reply")).c_str());
  String head = http.header("X-Robot-Head");
  if (head.length()) Serial.printf("Head:  %s\n", head.c_str());
  int len = http.getSize();
  if (len <= 0) {
    Serial.println("(nothing to say)");
    http.end();
    robotState = STATE_IDLE;
    return false;
  }
  size_t got = downloadReply(http, len);
  http.end();
  Serial.printf("Speaking %.1f s...\n", got / 2.0f / SAMPLE_RATE);
  if (head.length()) robotBody->gesture(head);
  robotState = STATE_SPEAK;
  playReply(got);
  robotBody->finishGesture();
  robotState = STATE_IDLE;
  return true;
}

// How far the camera must turn to have something in the middle of the photo that is now `part` of the photo's
// height (or width) away from it. fov = what the camera sees in that direction, in degrees.
static float photoAngle(float part, float fov) {
  return atanf(part * 2 * tanf(radians(fov / 2))) * RAD_TO_DEG;
}

// Asks the PC (/face) if there's a face in this photo that's too close to an edge, or a body
// with its head outside the photo.
enum FaceCheck { FACE_FAILED, FACE_NONE, FACE_OK, FACE_OFF };   // FACE_OFF = look `up` degrees higher (+) and `left` degrees to the left (+)
static FaceCheck checkFace(const uint8_t* jpeg, size_t len, float& up, float& left) {
  NetworkClientSecure tls;
  HTTPClient http;
  beginRequest(tls, http, pcUrl("/face"), "image/jpeg");
  http.setTimeout(FACE_TIMEOUT_MS);
  const char* keys[] = {"X-Robot-Face"};
  http.collectHeaders(keys, 1);
  int code = http.POST((uint8_t*)jpeg, len);
  String face = http.header("X-Robot-Face");
  http.end();
  if (code != 200 || !face.length()) {   // no problem to show: the photos are fine without it
    Serial.printf("Face check failed (%d), keeping the photos as they are\n", code);
    return FACE_FAILED;
  }
  if (face == "none") return FACE_NONE;
  if (face == "ok") return FACE_OK;
  // "+0.60" or "+0.60,-0.55": how far the face is above the middle and to the left of it, as parts of the
  // photo's height and width
  int comma = face.indexOf(',');
  up = photoAngle(face.toFloat(), CAMERA_FOV_V);
  left = comma < 0 ? 0 : photoAngle(face.substring(comma + 1).toFloat(), CAMERA_FOV_H);
  return FACE_OFF;
}

// The photos to send, one after the other (PSRAM, made at the first look).
static uint8_t* photoBuf = nullptr;
static bool photoAlloc() {
  if (!photoBuf) photoBuf = (uint8_t*)ps_malloc(PHOTO_BUF_MAX);
  if (!photoBuf) Serial.println("Camera: no memory for the photos");
  return photoBuf;
}

// Copies a photo into photoBuf at `at` and gives it back to the camera. Returns its length, 0 = no room.
static size_t keepPhoto(camera_fb_t* fb, size_t at) {
  size_t len = at + fb->len <= PHOTO_BUF_MAX ? fb->len : 0;
  if (len) memcpy(photoBuf + at, fb->buf, len);
  esp_camera_fb_return(fb);
  return len;
}

// The photo at photoBuf + at (len bytes) was taken with the head level, turned to pan. If someone's face
// is at an edge, or outside the photo with the body in it, moves the head up, down, left or right to bring the face to the middle and takes the photo again, in the same place. Returns the photo's length. name, percent = for the log and the bar
// under the photo. checkFaces: false = don't check; set to false if the PC can't check.
static size_t centerFace(const char* name, float pan, size_t at, size_t len, int percent, bool& checkFaces) {
  if (!checkFaces) return len;
  float nod = 0, up = 0, left = 0;
  FaceCheck face = checkFace(photoBuf + at, len, up, left);
  for (int move = 0; face == FACE_OFF && move < LOOK_FACE_MOVES; move++) {
    nod += up;
    pan += left;
    Serial.printf("Camera: %s, face near the edge or outside, moving %+.0f deg up, %+.0f deg left\n", name, up, left);
    robotBody->lookAt(pan, nod);
    camera_fb_t* fb = snapNow(LOOK_AROUND_DROP, percent);
    if (!fb) break;                      // keep the photo from before
    // checked before it replaces the photo from before: if the face is gone, that one was better
    face = checkFace(fb->buf, fb->len, up, left);
    if (face == FACE_NONE) {
      Serial.printf("Camera: %s, lost the face, keeping the photo from before\n", name);
      esp_camera_fb_return(fb);
      break;
    }
    size_t newLen = keepPhoto(fb, at);
    if (newLen) len = newLen;
  }
  if (face == FACE_FAILED) checkFaces = false;   // don't wait for the PC again at the next spot
  return len;
}

// After "Let me look.": takes a photo with the head level (again, if a face is at its edge:
// see centerFace) and sends it to /see: the robot says what it sees. Returns true if it answered.
bool lookAndTell() {
  if (!robotConfig.useCamera) return cameraProblem(false);
  if (!photoAlloc()) return cameraProblem(true);
  bool canTurn = robotBody->canTurnHead();
  float pan = robotBody->restPan();
  robotState = STATE_LISTEN;            // eyes wide while looking (takePhoto then shows the camera's picture instead)
  previewAround = false;
  if (canTurn) robotBody->lookAt(pan, 0);   // there before the photo, so it isn't blurred
  Serial.println("Camera: on, taking a photo...");
  camera_fb_t* fb = takePhoto();
  size_t len = fb ? keepPhoto(fb, 0) : 0;
  if (!len) {
    if (fb) esp_camera_deinit();        // too big (takePhoto turned it off itself if it failed)
    robotBody->lookDone();
    return cameraProblem(true);
  }
  bool checkFaces = canTurn && LOOK_FACE_MOVES > 0;
  len = centerFace("photo", pan, 0, len, 100, checkFaces);
  robotBody->lookLevel();        // photo taken: level again, while the PC thinks
  Serial.printf("Camera: %u bytes, sending...\n", (unsigned)len);
  return sendToSee(photoBuf, len, "", [] {
    esp_camera_deinit();         // camera off until the next "what do you see?"
    Serial.println("Camera: off");
    robotBody->lookDone();         // back to moving only while thinking or speaking
  });
}

// "Happy, look around": the head turns left, straight ahead and right with the camera on, one
// photo at each, with the head level. The camera is in the head, so each photo shows that direction.
// If someone's face is at an edge, the head moves there and takes that photo again.

// After "Let me look around.": takes the photos, turns back and sends them all to /see: the robot says
// where it is. A robot that can't turn its head takes one photo straight ahead. Returns true if it answered.
bool lookAround() {
  if (!robotConfig.useCamera) return cameraProblem(false);
  bool canTurn = robotBody->canTurnHead();
  if (!photoAlloc()) return cameraProblem(true);
  robotState = STATE_LISTEN;
  previewAround = true;
  Serial.println("Camera: on, looking around...");
  if (!cameraOn()) {
    previewAround = false;
    return cameraProblem(true);
  }
  const float pan = LOOK_AROUND_PAN;
  struct Spot { const char* name; float pan; };
  const Spot spots[] = {{"left", pan}, {"ahead", 0}, {"right", -pan}};
  int count = canTurn ? 3 : 1;
  bool checkFaces = canTurn && LOOK_FACE_MOVES > 0;
  size_t used = 0;
  String photos;                 // "left=31234,ahead=29876,right=33012"
  for (int i = 0; i < count; i++) {
    const Spot& s = canTurn ? spots[i] : spots[1];
    if (canTurn) robotBody->lookAt(s.pan, 0);   // level; only a face near an edge moves it from here
    int percent = (i + 1) * 100 / count;
    camera_fb_t* fb = snapNow(i == 0 ? LOOK_AROUND_DROP_FIRST : LOOK_AROUND_DROP, percent);
    if (!fb) break;
    size_t len = keepPhoto(fb, used);
    if (!len) {
      Serial.printf("Camera: %s photo too big, left out\n", s.name);
      continue;
    }
    len = centerFace(s.name, s.pan, used, len, percent, checkFaces);
    used += len;
    if (photos.length()) photos += ",";
    photos += String(s.name) + "=" + String((unsigned)len);
    Serial.printf("Camera: %s, %u bytes\n", s.name, (unsigned)len);
  }
  robotBody->lookLevel();        // turn back to where it was looking, and level, while the PC thinks
  if (!used) {
    esp_camera_deinit();
    if (canTurn) robotBody->lookAt(robotBody->restPan(), 0);
    robotBody->lookDone();
    previewAround = false;
    return cameraProblem(true);
  }
  Serial.printf("Camera: sending %s...\n", photos.c_str());
  bool answered = sendToSee(photoBuf, used, photos, [] {
    esp_camera_deinit();         // camera off until the next look
    Serial.println("Camera: off");
    robotBody->lookDone();         // back to moving only while thinking or speaking
  });
  previewAround = false;
  return answered;
}
