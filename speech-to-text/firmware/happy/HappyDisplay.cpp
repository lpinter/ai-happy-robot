// Happy's display (1.5" SSD1351 OLED): the face, the lists and the bars.
// Wiring (from the README / oled_face): CLK -> GPIO 21, DIN -> GPIO 47, CS -> GPIO 14,
// DC -> GPIO 2, RST -> EN, VCC -> 3V3, GND -> GND.
#include "HappyDisplay.h"
#include <RobotCore.h>
#include <SPI.h>
#include <WiFi.h>
#include "jpeg_decoder.h"   // esp_jpeg (comes with the camera driver): the small preview of each frame
#include "HappyConfig.h"
#include "HappyHead.h"

const uint16_t EYES  = 0x07FF;   // cyan (RGB565)
const uint16_t SMILE = 0xFD20;   // orange

const uint16_t TEXT  = 0xFFFF;   // white

// What the display shows: the face for what Happy is doing (robotState), or one of the screens.
// FACE_SETTINGS = "Happy, show settings": the setting names, values, ranges and defaults instead of the face,
// until Happy knows you talked to it (the server's answer comes back, just before it speaks):
// listening, thinking, errors and talk without "Happy" all keep the list up
// FACE_HEARD = "Happy, show what you hear": the heard text instead of the face (see "heard text" below)
// FACE_WIFI = connecting: the known Wi-Fi networks, the one being tried in yellow (see connectWifi)
// FACE_HELP = "Happy, show help": the voice commands instead of the face (see drawHelpScreen)
// FACE_PREVIEW = "Happy, what do you see?": what the camera sees, with a bar of dashes that's full
// when the photo is taken (see drawPreviewScreen)
enum Face { FACE_SLEEP, FACE_IDLE, FACE_LISTEN, FACE_THINK, FACE_SPEAK, FACE_SAD, FACE_SETTINGS, FACE_HEARD,
            FACE_WIFI, FACE_HELP, FACE_PREVIEW };
static Face faceNow() {                 // the face for robotState
  switch (robotState) {
    case STATE_CONNECT: return FACE_WIFI;
    case STATE_IDLE:    return FACE_IDLE;
    case STATE_LISTEN:  return FACE_LISTEN;
    case STATE_THINK:   return FACE_THINK;
    case STATE_SPEAK:   return FACE_SPEAK;
    case STATE_SAD:     return FACE_SAD;
    case STATE_PHOTO:   return FACE_PREVIEW;
    default:            return FACE_SLEEP;
  }
}
volatile bool settingsShown = false;   // the settings list is up; faceTask shows it for every face but FACE_SPEAK

// The camera preview (FACE_PREVIEW): lookAndTell (core 1) shrinks each camera frame into previewImg,
// faceTask (core 0) draws it. previewLock keeps faceTask from drawing a half-written frame.
const int PREVIEW_W = 128, PREVIEW_H = 96;   // 4:3 like the photo, the top of the display
uint16_t* previewImg = nullptr;        // PREVIEW_W x PREVIEW_H, RGB565 big-endian like fb (in PSRAM)
SemaphoreHandle_t previewLock = nullptr;
volatile uint32_t previewSeq = 0;      // +1 per new frame, so faceTask redraws

// When a voice command changes a setting, the bottom line of the display shows e.g. "volume 70 -> 50"
// for NOTICE_MS (over every face but the settings list, which shows the new value itself).
const unsigned long NOTICE_MS = 30000;
char noticeText[40] = "";              // written by applySettings (core 1), drawn by faceTask (core 0)
int  noticeSplit = 0;                  // noticeText[0..noticeSplit) = the name (cyan), the rest = values
volatile unsigned long noticeUntil = 0;
volatile uint32_t noticeSeq = 0;       // +1 per change, so faceTask redraws
portMUX_TYPE noticeMux = portMUX_INITIALIZER_UNLOCKED;

// "Happy, show (wifi) signal": 10 bars along the bottom edge show the router's signal strength,
// re-measured every second, over every face, until "Happy, hide (wifi) signal". Weak = red,
// ok = yellow, good = green. Happy's own network (AP mode) has no router signal: all bars grey.
const int SIGNAL_DBM_EMPTY = -90;      // this weak (or weaker) = 0 bars
const int SIGNAL_DBM_FULL  = -40;      // this strong (or stronger) = 10 bars
const int SIGNAL_DBM_OK    = -75;      // below this = weak (red), the same limit the Serial Monitor warns at
const int SIGNAL_DBM_GOOD  = -60;      // from this up = good (green); in between = ok (yellow)
volatile bool signalShown = false;     // asked for by voice
volatile int  signalDbm = 0;           // latest reading (0 = not connected to a router), set by faceTask
// The bars also come up by themselves when the signal is weak (below SIGNAL_DBM_OK) for WEAK_SHOW_MS,
// and go away again once it has been good (SIGNAL_DBM_GOOD or better) for GOOD_HIDE_MS in a row.
const unsigned long WEAK_SHOW_MS = 3000;    // one short dip doesn't count
const unsigned long GOOD_HIDE_MS = 60000;
volatile bool signalAuto = false;      // shown because the signal is weak
bool signalBarsUp() { return signalShown || signalAuto; }

// "Happy, show (voice/sound) level": 10 bars show how loud the mic hears it, the loudest moment of
// every 1/10 s, until "Happy, hide level". Red = quiet enough to count as silence (ends a recording),
// yellow = keeps a recording going but doesn't start one, green = loud enough to start one (wake Happy).
// A small white tick above the bars marks where green starts. While Happy thinks or speaks the
// mic isn't read, so the bars drop to nothing. With the signal bars up too, these go above them.
const float LEVEL_BAR_MIN = 20;        // this quiet (or quieter) = 0 bars
const float LEVEL_BAR_MAX = 5000;      // this loud (or louder) = 10 bars (log scale in between)
const int   LEVEL_REFRESH_MS = 100;
volatile bool levelShown = false;
volatile float levelPeak = 0;          // loudest mic block since faceTask last looked (readBlock, core 1)
portMUX_TYPE levelMux = portMUX_INITIALIZER_UNLOCKED;

// The bar rows along the bottom edge: row 0 (the bottom one) is the signal if it's up, else the
// level. Each row is 16 px: a 1 px gap, the 8 px label, a 1 px gap, room for the level's threshold
// tick (2 px), a 1 px gap and the 3 px bars.
const int BAR_ROW_H = 16;
int barRows() { return (signalBarsUp() ? 1 : 0) + (levelShown ? 1 : 0); }
int barsTop() { return 128 - BAR_ROW_H * barRows(); }   // the first row the bars use (128 = none)

// Heard text. "Happy, show what you hear": instead of the face, the display shows what Whisper
// heard, newest at the bottom; new text scrolls in from below and pushes the older lines up.
// Yellow = Happy took it as a prompt (it had "Happy" in it, or it was a follow-up), white = ignored.
// The log is kept even while hidden, so showing it also shows what was heard just before.
const uint16_t HEARD_PROMPT = 0xFFE0;    // yellow
const uint16_t HEARD_HINT   = 0x8410;    // grey: "Say something..." while the log is empty
const int HEARD_COLS      = 21;          // characters per line (6 px each)
const int HEARD_LINE_H    = 10;          // 8 px font + 2 px gap
const int HEARD_GAP       = 4;           // extra space between two things you said
const int HEARD_MAX_LINES = 32;          // lines kept (the display shows about 12)
const int HEARD_SCROLL_PX = 2;           // scroll speed: at least this many px per frame (30 ms)
struct HeardLine { char text[HEARD_COLS + 1]; bool prompt; bool first; };   // first = starts an utterance
HeardLine heardLines[HEARD_MAX_LINES];   // ring buffer: written by displayHeard (core 1), read by faceTask
int heardHead = 0, heardCount = 0;
volatile uint32_t heardSeq = 0;          // +1 per utterance, so faceTask redraws
int heardAdded = 0;                      // px of new text faceTask hasn't scrolled in yet
volatile bool heardShown = false;
volatile bool helpShown = false;         // "Happy, show help": the command list instead of the face
portMUX_TYPE heardMux = portMUX_INITIALIZER_UNLOCKED;

// The Wi-Fi screen while Happy connects: the networks of WIFI_LIST, one per row. Yellow = the one
// being tried now, white = in range, grey = not in range (or not looked for yet). Set by connectWifi.
// Red = joining it failed; the problem (e.g. "Network found, wrong password") shows at the bottom
// for PROBLEM_SHOW_MS before the next network is tried.
const uint16_t WIFI_TRYING  = 0xFFE0;    // yellow
const uint16_t WIFI_MISSING = 0x8410;    // grey
const uint16_t PROBLEM_RED  = 0xF800;    // red

// Connection problems, in two short lines of red text: on the Wi-Fi screen while joining a network
// fails, and under the face when talking to the PC fails (until an answer comes through again).
char problemText[2][22] = {"", ""};      // written by displayProblem (core 1), drawn by faceTask (core 0)
volatile bool problemUp = false;         // a PC problem is shown under the face
volatile uint32_t problemSeq = 0;        // +1 per change, so faceTask redraws
portMUX_TYPE problemMux = portMUX_INITIALIZER_UNLOCKED;

void displayProblem(const char* line1, const char* line2, bool connecting) {
  portENTER_CRITICAL(&problemMux);
  snprintf(problemText[0], sizeof(problemText[0]), "%s", line1);
  snprintf(problemText[1], sizeof(problemText[1]), "%s", line2);
  problemUp = !connecting;             // under the face; while connecting, the Wi-Fi screen shows it
  problemSeq++;
  portEXIT_CRITICAL(&problemMux);
}

void displayProblemGone() {
  problemUp = false;
  problemSeq++;
}

int drawText(int x, int y, const char* s, uint16_t c, int scale);   // with the display code below

// The two lines, centred, from y; the copy is taken under the lock (core 1 may be writing).
void drawProblem(int y) {
  char lines[2][22];
  portENTER_CRITICAL(&problemMux);
  memcpy(lines, problemText, sizeof(lines));
  portEXIT_CRITICAL(&problemMux);
  for (int i = 0; i < 2; i++)
    drawText(max(0, 64 - 3 * (int)strlen(lines[i])), y + 10 * i, lines[i], PROBLEM_RED, 1);
}

// The eyes look toward the last sound (gazeAngle)
const float  FULL_LOOK_DEG = 45;      // sounds this far to the side (or more): eyes all the way over
const int    EYE_LOOK_PX   = 18;      // how far the eyes move to the side, in pixels

uint16_t fb[128 * 128];          // RGB565, stored big-endian for the panel

void oledSend(bool data, uint8_t b) {
  digitalWrite(PIN_OLED_DC, data ? HIGH : LOW);
  digitalWrite(PIN_OLED_CS, LOW);
  SPI.transfer(b);
  digitalWrite(PIN_OLED_CS, HIGH);
}

// SSD1351 takes command parameters with DC high: {command, param count, params...}.
void oledCmds(const uint8_t* seq, size_t len) {
  for (size_t i = 0; i < len;) {
    oledSend(false, seq[i]);
    uint8_t n = seq[i + 1];
    for (uint8_t k = 0; k < n; k++) oledSend(true, seq[i + 2 + k]);
    i += 2 + n;
  }
}

void oledInit() {
  const uint8_t seq[] = {
    0xFD, 1, 0x12, 0xFD, 1, 0xB1,  // unlock
    0xAE, 0,                       // display off
    0xB3, 1, 0xF1,                 // clock
    0xCA, 1, 0x7F,                 // 128 rows
    0xA0, 1, 0x74,                 // remap: 65k colour, COM split
    0xA1, 1, 0x00, 0xA2, 1, 0x00,  // start line, offset
    0xB5, 1, 0x00, 0xAB, 1, 0x01,  // GPIO off, internal regulator on
    0xB1, 1, 0x32, 0xBE, 1, 0x05,  // precharge, VCOMH
    0xC1, 3, 0xC8, 0x80, 0xC8,     // contrast A/B/C
    0xC7, 1, 0x0F,                 // master contrast
    0xB4, 3, 0xA0, 0xB5, 0x55,     // segment low voltage
    0xB6, 1, 0x01,                 // second precharge
    0xA6, 0,                       // normal display
    0xAF, 0,                       // display on
  };
  oledCmds(seq, sizeof(seq));
}

void oledShow() {
  const uint8_t win[] = {0x15, 2, 0x00, 0x7F, 0x75, 2, 0x00, 0x7F};
  oledCmds(win, sizeof(win));
  oledSend(false, 0x5C);         // write RAM
  digitalWrite(PIN_OLED_DC, HIGH);
  digitalWrite(PIN_OLED_CS, LOW);
  SPI.writeBytes((uint8_t*)fb, sizeof(fb));
  digitalWrite(PIN_OLED_CS, HIGH);
}

int clipBottom = 127;            // px() draws nothing below this row (keeps the heard text above the bars)

void px(int x, int y, uint16_t c) {
  if (x < 0 || x > 127 || y < 0 || y > clipBottom) return;
  fb[y * 128 + x] = (c >> 8) | (c << 8);  // swap to big-endian
}

void ellipse(int cx, int cy, int rx, int ry, uint16_t c) {
  for (int y = -ry; y <= ry; y++)
    for (int x = -rx; x <= rx; x++)
      if ((float)x * x / (rx * rx) + (float)y * y / (ry * ry) <= 1.0f) px(cx + x, cy + y, c);
}

// A 4-pixel-thick curve: bend > 0 = smile (ends up), bend < 0 = frown, 0 = flat line.
void mouthCurve(int cy, int halfWidth, int bend) {
  for (int x = -halfWidth; x <= halfWidth; x++) {
    int y = cy - bend * (x * x) / (halfWidth * halfWidth);
    for (int t = 0; t < 4; t++) px(64 + x, y + t, SMILE);
  }
}

// Two lips that meet at the corners and part in the middle by `open` pixels, on a slight smile.
void lips(int cy, int halfWidth, int open) {
  for (int x = -halfWidth; x <= halfWidth; x++) {
    float t = (float)(x * x) / (halfWidth * halfWidth);  // 0 in the middle, 1 at the corners
    int base = cy - (int)(8 * t);                        // corners curve up
    int gap = (int)(open / 2.0f * (1 - t));
    for (int k = 0; k < 3; k++) {
      px(64 + x, base - gap + k - 1, SMILE);             // upper lip
      px(64 + x, base + gap + k - 1, SMILE);             // lower lip
    }
  }
}

// Classic 5x7 font, ASCII 32-126. 5 columns per character, bit 0 = top row.
const uint8_t FONT5x7[95][5] = {
  {0x00,0x00,0x00,0x00,0x00},{0x00,0x00,0x5F,0x00,0x00},{0x00,0x07,0x00,0x07,0x00},{0x14,0x7F,0x14,0x7F,0x14},
  {0x24,0x2A,0x7F,0x2A,0x12},{0x23,0x13,0x08,0x64,0x62},{0x36,0x49,0x56,0x20,0x50},{0x00,0x08,0x07,0x03,0x00},
  {0x00,0x1C,0x22,0x41,0x00},{0x00,0x41,0x22,0x1C,0x00},{0x2A,0x1C,0x7F,0x1C,0x2A},{0x08,0x08,0x3E,0x08,0x08},
  {0x00,0x80,0x70,0x30,0x00},{0x08,0x08,0x08,0x08,0x08},{0x00,0x00,0x60,0x60,0x00},{0x20,0x10,0x08,0x04,0x02},
  {0x3E,0x51,0x49,0x45,0x3E},{0x00,0x42,0x7F,0x40,0x00},{0x72,0x49,0x49,0x49,0x46},{0x21,0x41,0x49,0x4D,0x33},
  {0x18,0x14,0x12,0x7F,0x10},{0x27,0x45,0x45,0x45,0x39},{0x3C,0x4A,0x49,0x49,0x31},{0x41,0x21,0x11,0x09,0x07},
  {0x36,0x49,0x49,0x49,0x36},{0x46,0x49,0x49,0x29,0x1E},{0x00,0x00,0x14,0x00,0x00},{0x00,0x40,0x34,0x00,0x00},
  {0x00,0x08,0x14,0x22,0x41},{0x14,0x14,0x14,0x14,0x14},{0x00,0x41,0x22,0x14,0x08},{0x02,0x01,0x59,0x09,0x06},
  {0x3E,0x41,0x5D,0x59,0x4E},{0x7C,0x12,0x11,0x12,0x7C},{0x7F,0x49,0x49,0x49,0x36},{0x3E,0x41,0x41,0x41,0x22},
  {0x7F,0x41,0x41,0x41,0x3E},{0x7F,0x49,0x49,0x49,0x41},{0x7F,0x09,0x09,0x09,0x01},{0x3E,0x41,0x41,0x51,0x73},
  {0x7F,0x08,0x08,0x08,0x7F},{0x00,0x41,0x7F,0x41,0x00},{0x20,0x40,0x41,0x3F,0x01},{0x7F,0x08,0x14,0x22,0x41},
  {0x7F,0x40,0x40,0x40,0x40},{0x7F,0x02,0x1C,0x02,0x7F},{0x7F,0x04,0x08,0x10,0x7F},{0x3E,0x41,0x41,0x41,0x3E},
  {0x7F,0x09,0x09,0x09,0x06},{0x3E,0x41,0x51,0x21,0x5E},{0x7F,0x09,0x19,0x29,0x46},{0x26,0x49,0x49,0x49,0x32},
  {0x03,0x01,0x7F,0x01,0x03},{0x3F,0x40,0x40,0x40,0x3F},{0x1F,0x20,0x40,0x20,0x1F},{0x3F,0x40,0x38,0x40,0x3F},
  {0x63,0x14,0x08,0x14,0x63},{0x03,0x04,0x78,0x04,0x03},{0x61,0x59,0x49,0x4D,0x43},{0x00,0x7F,0x41,0x41,0x41},
  {0x02,0x04,0x08,0x10,0x20},{0x00,0x41,0x41,0x41,0x7F},{0x04,0x02,0x01,0x02,0x04},{0x40,0x40,0x40,0x40,0x40},
  {0x00,0x03,0x07,0x08,0x00},{0x20,0x54,0x54,0x78,0x40},{0x7F,0x28,0x44,0x44,0x38},{0x38,0x44,0x44,0x44,0x28},
  {0x38,0x44,0x44,0x28,0x7F},{0x38,0x54,0x54,0x54,0x18},{0x00,0x08,0x7E,0x09,0x02},{0x18,0xA4,0xA4,0x9C,0x78},
  {0x7F,0x08,0x04,0x04,0x78},{0x00,0x44,0x7D,0x40,0x00},{0x20,0x40,0x40,0x3D,0x00},{0x7F,0x10,0x28,0x44,0x00},
  {0x00,0x41,0x7F,0x40,0x00},{0x7C,0x04,0x78,0x04,0x78},{0x7C,0x08,0x04,0x04,0x78},{0x38,0x44,0x44,0x44,0x38},
  {0xFC,0x18,0x24,0x24,0x18},{0x18,0x24,0x24,0x18,0xFC},{0x7C,0x08,0x04,0x04,0x08},{0x48,0x54,0x54,0x54,0x24},
  {0x04,0x04,0x3F,0x44,0x24},{0x3C,0x40,0x40,0x20,0x7C},{0x1C,0x20,0x40,0x20,0x1C},{0x3C,0x40,0x30,0x40,0x3C},
  {0x44,0x28,0x10,0x28,0x44},{0x4C,0x90,0x90,0x90,0x7C},{0x44,0x64,0x54,0x4C,0x44},{0x00,0x08,0x36,0x41,0x00},
  {0x00,0x00,0x77,0x00,0x00},{0x00,0x41,0x36,0x08,0x00},{0x02,0x01,0x02,0x04,0x02},
};

// Draws text with its top-left corner at (x, y). Each character is 6 x 8 pixels times `scale`.
// Returns the x just after the text.
int drawText(int x, int y, const char* s, uint16_t c, int scale = 1) {
  for (; *s; s++, x += 6 * scale) {
    char ch = *s < 32 || *s > 126 ? '?' : *s;
    for (int col = 0; col < 5; col++) {
      uint8_t bits = FONT5x7[ch - 32][col];
      for (int row = 0; row < 8; row++)
        if (bits & (1 << row))
          for (int dy = 0; dy < scale; dy++)
            for (int dx = 0; dx < scale; dx++) px(x + col * scale + dx, y + row * scale + dy, c);
    }
  }
  return x;
}

void drawSettingsScreen();       // below SETTINGS[]

// The Wi-Fi screen (FACE_WIFI): a title, the networks in the list's order, and what's happening.
// dots = 0..3, the animation after the network being tried.
void drawWifiScreen(int dots) {
  drawText(34, 2, "Wi-Fi", SMILE, 2);
  const int top = 24;
  const int rows = min(robotConfig.wifiNetCount, 6);         // room for 6 rows above the two status lines
  int trying = wifiTrying;
  uint32_t inRange = wifiInRange, failed = wifiFailed;
  bool problem = wifiProblemShown;
  char buf[24];
  for (int i = 0; i < rows; i++) {
    if (!strlen(robotConfig.wifiNets[i].ssid)) continue;      // an unused entry (old secrets.h format)
    uint16_t c = (failed >> i) & 1 ? PROBLEM_RED : i == trying ? WIFI_TRYING : (inRange >> i) & 1 ? TEXT : WIFI_MISSING;
    snprintf(buf, sizeof(buf), "%d %.19s", i + 1, robotConfig.wifiNets[i].ssid);   // 21 characters fit a row
    int x = drawText(2, top + i * 12, buf, c);
    if (i == trying && !problem)
      for (int d = 0; d < dots && x + 6 * d < 122; d++) drawText(x + 6 * d, top + i * 12, ".", c);
  }
  if (problem) {                                   // why the last network failed
    drawProblem(106);
    return;
  }
  const char* status = wifiScanning ? "Searching..." : trying >= 0 ? "Connecting..." : "";
  drawText(64 - 3 * (int)strlen(status), 116, status, EYES);
}

// Adds what Whisper heard to the heard-text log, word-wrapped to the display's width.
// prompt = Happy took it as meant for it (drawn yellow). The text comes as UTF-8; the font only
// has ASCII, so curly quotes, dashes and "..." become their plain versions, anything else a '?'.
void displayHeard(const String& s, bool prompt) {
  String plain;
  for (size_t i = 0; i < s.length(); i++) {
    uint8_t c = s[i];
    if (c < 0x80) { plain += c < 32 ? ' ' : (char)c; continue; }
    if (c == 0xE2 && i + 2 < s.length() && (uint8_t)s[i + 1] == 0x80) {
      uint8_t d = s[i + 2];
      plain += (d == 0x98 || d == 0x99) ? "'" : (d == 0x9C || d == 0x9D) ? "\"" :
               (d == 0x93 || d == 0x94) ? "-" : d == 0xA6 ? "..." : "?";
      i += 2;
      continue;
    }
    plain += '?';
    while (i + 1 < s.length() && ((uint8_t)s[i + 1] & 0xC0) == 0x80) i++;   // rest of the character
  }
  plain.trim();
  HeardLine out[HEARD_MAX_LINES];
  int n = 0;
  for (const char* p = plain.c_str(); *p && n < HEARD_MAX_LINES;) {
    while (*p == ' ') p++;
    if (!*p) break;
    int len = strlen(p), take = min(len, HEARD_COLS);
    if (take < len) {                    // break at the last space that fits (long words: anywhere)
      int sp = take;
      while (sp > 0 && p[sp] != ' ') sp--;
      if (sp > 0) take = sp;
    }
    memcpy(out[n].text, p, take);
    out[n].text[take] = 0;
    out[n].prompt = prompt;
    out[n].first = n == 0;
    n++;
    p += take;
  }
  if (n == 0) return;
  portENTER_CRITICAL(&heardMux);
  int added = n * HEARD_LINE_H + (heardCount ? HEARD_GAP : 0);
  for (int i = 0; i < n; i++) {
    heardLines[heardHead] = out[i];
    heardHead = (heardHead + 1) % HEARD_MAX_LINES;
    if (heardCount < HEARD_MAX_LINES) heardCount++;
  }
  heardAdded = min(heardAdded + added, 128);
  portEXIT_CRITICAL(&heardMux);
  heardSeq = heardSeq + 1;
}

// The heard-text screen: the newest line ends at row `bottom`, older ones above it, everything
// pushed `scroll` px down (new text that is still scrolling in from below).
void drawHeardScreen(int bottom, int scroll) {
  static HeardLine lines[HEARD_MAX_LINES];   // a copy, so the main loop never waits for the drawing
  int head, count;
  portENTER_CRITICAL(&heardMux);
  memcpy(lines, heardLines, sizeof(lines));
  head = heardHead;
  count = heardCount;
  portEXIT_CRITICAL(&heardMux);
  if (count == 0) {
    drawText(16, bottom / 2 - 4, "Say something...", HEARD_HINT);
    return;
  }
  clipBottom = bottom;
  int y = bottom + 1 - HEARD_LINE_H + scroll;  // top of the newest line
  for (int i = 0; i < count && y > -HEARD_LINE_H; i++) {
    const HeardLine& l = lines[(head - 1 - i + HEARD_MAX_LINES) % HEARD_MAX_LINES];
    drawText(1, y + 1, l.text, l.prompt ? HEARD_PROMPT : TEXT);
    y -= HEARD_LINE_H + (l.first ? HEARD_GAP : 0);
  }
  clipBottom = 127;
}

// The help screen (FACE_HELP, "Happy, show help"): the voice commands Happy reacts to, one per
// line (at most 21 characters). The fixed ones (show / hide / clear) skip the AI; the rest are
// examples of what the AI understands (settings and head moves).
const char* const HELP_LINES[] = {
  "Say \"Happy,\" then:",
  "show settings",
  "show wifi signal",
  "show sound level",
  "show what you hear",
  "what do you see",
  "look around",
  "hide help/signal/...",
  "clear screen",
  "louder / quieter",
  "wait longer/shorter",
  "look left/right/up",
  "nod, shake, tilt",
  "reset settings",
};
const int HELP_COUNT = sizeof(HELP_LINES) / sizeof(HELP_LINES[0]);

// Lines 9 px apart, down to 8 px if the bars or the notice take room; what still doesn't fit
// (the last lines) is left out. `bottom` = the last row it may use.
void drawHelpScreen(int bottom) {
  drawText(40, 1, "Help", SMILE, 2);
  const int top = 20;
  const int lineH = constrain((bottom + 1 - top) / HELP_COUNT, 8, 9);
  clipBottom = bottom;
  for (int i = 0; i < HELP_COUNT && top + i * lineH + 7 <= bottom; i++)
    drawText(1, top + i * lineH, HELP_LINES[i], i == 0 ? HEARD_HINT : TEXT);
  clipBottom = 127;
}

// How many of the 10 bars a reading fills (0 = not connected).
int signalBars(int dbm) {
  if (dbm == 0) return 0;
  return constrain((dbm - SIGNAL_DBM_EMPTY) * 10 / (SIGNAL_DBM_FULL - SIGNAL_DBM_EMPTY), 0, 10);
}

const uint16_t BAR_RED = 0xF800, BAR_YELLOW = 0xFFE0, BAR_GREEN = 0x07E0, BAR_OFF = 0x2104;   // OFF = dark grey

// 10 bars standing on row `base`, rising from left to right like a phone's signal icon. The first
// `bars` are filled with colour c, the rest are dark grey. tick >= 0: a white mark above bar `tick`.
void drawBars(int base, const char* label, int bars, uint16_t c, int tick = -1) {
  drawText(5, base - 14, label, TEXT);
  for (int i = 0; i < 10; i++) {
    int x0 = 5 + i * 12, h = 3;                    // 10 px wide, 2 px apart, 3 px high
    for (int y = base - h + 1; y <= base; y++)
      for (int x = x0; x < x0 + 10; x++) px(x, y, i < bars ? c : BAR_OFF);
  }
  if (tick >= 0)
    for (int y = base - 5; y <= base - 4; y++)
      for (int x = 5 + tick * 12; x < 15 + tick * 12; x++) px(x, y, TEXT);
}

uint16_t signalColor(int dbm) { return dbm < SIGNAL_DBM_OK ? BAR_RED : dbm < SIGNAL_DBM_GOOD ? BAR_YELLOW : BAR_GREEN; }

// How many of the 10 bars a mic level fills (log scale: each bar = the same step in loudness).
int levelBars(float level) {
  if (level <= LEVEL_BAR_MIN) return 0;
  return constrain((int)lroundf(10 * logf(level / LEVEL_BAR_MIN) / logf(LEVEL_BAR_MAX / LEVEL_BAR_MIN)), 0, 10);
}

uint16_t levelColor(float level) {
  return level >= levelStartAt() ? BAR_GREEN : level >= levelEndAt() ? BAR_YELLOW : BAR_RED;
}

// The signal row's title: "Wi-Fi signal" on the left, the network's name right-aligned over the
// last bar. If both don't fit with a space between them, "signal" is dropped; a name still too
// long is cut short.
void drawSignalRow(int base) {
  const char* label = signalShown ? "Wi-Fi signal" : "Weak Wi-Fi signal";
  const int maxChars = (124 - 5) / 6;             // the row is 19 characters wide (x 5..123)
  int ssidLen = strlen(wifiSsid);
  if ((int)strlen(label) + 1 + ssidLen > maxChars) label = signalShown ? "Wi-Fi" : "Weak Wi-Fi";
  int n = min(ssidLen, maxChars - (int)strlen(label) - 1);
  char ssid[20];
  snprintf(ssid, sizeof(ssid), "%.*s", n, wifiSsid);
  drawBars(base, label, signalBars(signalDbm), signalColor(signalDbm));
  drawText(124 - 6 * n, base - 14, ssid, TEXT);
}

// The bar rows: the signal on the bottom row, the level on the bottom row or just above the signal.
void drawBarRows(float level) {
  int base = 127;
  if (signalBarsUp()) {
    drawSignalRow(base);
    base -= BAR_ROW_H;
  }
  if (levelShown)
    drawBars(base, "Sound level", levelBars(level), levelColor(level), constrain(levelBars(levelStartAt()) - 1, 0, 9));
}

// The "volume 70 -> 50" line along the bottom edge (rows 119-126), centred. With the signal or
// level bars up, it sits just above them instead.
void drawNotice() {
  char buf[sizeof(noticeText)];
  int split;
  portENTER_CRITICAL(&noticeMux);
  memcpy(buf, noticeText, sizeof(buf));
  split = noticeSplit;
  portEXIT_CRITICAL(&noticeMux);
  int len = strlen(buf);
  int x = max(0, (128 - 6 * len) / 2);
  char rest[sizeof(buf)];
  strcpy(rest, buf + split);
  buf[split] = 0;
  int y = barRows() ? barsTop() - 9 : 119;
  x = drawText(x, y, buf, EYES);
  drawText(x, y, rest, SMILE);
}

// mouth = 0..18 (how open while speaking), dots = 0..3 (thinking animation),
// look = how many pixels the eyes are moved sideways (toward a sound)
// level = the mic level for the level bars (if shown), scroll = the heard text's scroll-in (px)
// Happy's own network is up (no router) and no computer has joined yet: under the face, how to
// join it. It goes away as soon as a computer joins.
bool apHintShown(Face f) {
  return apMode && apClientIp == 0 && f <= FACE_SAD;   // the face screens, not the lists
}
void drawApHint() {
  char buf[24];
  drawText(7, 100, "Connect computer to", TEXT);
  snprintf(buf, sizeof(buf), "%.20s,", robotConfig.apSsid);
  drawText(max(0, 64 - 3 * (int)strlen(buf)), 109, buf, EYES);
  snprintf(buf, sizeof(buf), "%.21s", robotConfig.apPass);
  drawText(max(0, 64 - 3 * (int)strlen(buf)), 118, buf, SMILE);
}

// A problem talking to the PC (setProblem): in red under the waiting and the sad face, until an
// answer comes through again. Not while listening, thinking or speaking (the mouth and dots are there).
bool problemShown(Face f) {
  return problemUp && (f == FACE_IDLE || f == FACE_SAD);
}

// The camera preview: the latest frame on top, under it a bar of dashes growing from left to right
// (full = the photo is taken) and how far along it is. Once the PC is looking at the photo, the photo
// stays with "Thinking" and 0-3 animated dots (`dots`) under it.
void drawPreviewScreen(int dots) {
  if (previewImg && xSemaphoreTake(previewLock, pdMS_TO_TICKS(50))) {
    memcpy(fb, previewImg, PREVIEW_W * PREVIEW_H * sizeof(uint16_t));   // already big-endian
    xSemaphoreGive(previewLock);
  }
  const int DASHES = 21;                 // 21 x 6 px = the display's width
  int pct = constrain((int)previewPercent, 0, 100);
  int n = (pct * DASHES + 50) / 100;
  char bar[DASHES + 1];
  memset(bar, '-', n);
  bar[n] = 0;
  drawText(1, 100, bar, pct >= 100 ? EYES : SMILE);
  char label[24];
  if (previewThinking) snprintf(label, sizeof(label), "Thinking%.*s", dots, "...");
  else if (pct >= 100) snprintf(label, sizeof(label), "Got it! 100%%");
  else if (previewAround) snprintf(label, sizeof(label), "Looking around %d%%", pct);
  else            snprintf(label, sizeof(label), "Look at me... %d%%", pct);
  drawText(1, 115, label, TEXT);
}

void drawFace(Face f, bool blink, int mouth, int dots, int look, bool notice, float level, int scroll) {
  memset(fb, 0, sizeof(fb));
  int eyeH = blink ? 2 : 18;
  switch (f) {
    case FACE_SLEEP:                               // eyes closed, waiting for Wi-Fi
      ellipse(40, 54, 14, 2, EYES);
      ellipse(88, 54, 14, 2, EYES);
      mouthCurve(94, 12, 0);
      break;
    case FACE_IDLE:                                // the oled_face test face
      ellipse(40 + look, 52, 14, eyeH, EYES);
      ellipse(88 + look, 52, 14, eyeH, EYES);
      mouthCurve(92, 24, 14);
      break;
    case FACE_LISTEN:                              // big eyes, lips slightly parted
      ellipse(40 + look, 50, 16, blink ? 2 : 22, EYES);
      ellipse(88 + look, 50, 16, blink ? 2 : 22, EYES);
      lips(96, 16, 4);
      break;
    case FACE_THINK:                               // looking up and to the side, small smile, "..." below
      ellipse(48, 44, 12, blink ? 2 : 14, EYES);
      ellipse(96, 44, 12, blink ? 2 : 14, EYES);
      mouthCurve(92, 14, 5);
      for (int i = 0; i < dots; i++) ellipse(52 + i * 12, 112, 3, 3, SMILE);
      break;
    case FACE_SPEAK:                               // lips part with the sound
      ellipse(40 + look, 52, 14, 18, EYES);
      ellipse(88 + look, 52, 14, 18, EYES);
      lips(94, 24, mouth);
      break;
    case FACE_SAD:                                 // something went wrong
      ellipse(40 + look, 56, 14, 10, EYES);
      ellipse(88 + look, 56, 14, 10, EYES);
      mouthCurve(92, 20, -10);
      break;
    case FACE_SETTINGS:                            // "Happy, show settings"
      drawSettingsScreen();
      break;
    case FACE_HEARD: {                             // "Happy, show what you hear"
      int bottom = barRows() ? barsTop() - 1 : 127;                 // above the bars...
      if (notice) bottom = (barRows() ? barsTop() - 9 : 119) - 2;   // ...and the notice line
      drawHeardScreen(bottom, scroll);
      break;
    }
    case FACE_WIFI:                                // connecting: the known networks
      drawWifiScreen(dots);
      break;
    case FACE_HELP: {                              // "Happy, show help"
      int bottom = barRows() ? barsTop() - 1 : 127;                 // above the bars...
      if (notice) bottom = (barRows() ? barsTop() - 9 : 119) - 2;   // ...and the notice line
      drawHelpScreen(bottom);
      break;
    }
    case FACE_PREVIEW:                             // "Happy, what do you see?": the camera's picture
      drawPreviewScreen(dots);
      oledShow();
      return;                                      // nothing on top of it
  }
  if (apHintShown(f)) {
    drawApHint();                // instead of the notice and the bars, which would sit on top of it
  } else if (problemShown(f)) {
    drawProblem(108);            // the same: instead of the notice and the bars
  } else {
    if (notice && f != FACE_SETTINGS) drawNotice();
    drawBarRows(level);
  }
  oledShow();
}

// Runs on core 0 and redraws only when the picture changes, so the mic loop on core 1
// never waits for the display (a full frame takes ~33 ms at 8 MHz).
void faceTask(void*) {
  pinMode(PIN_OLED_CS, OUTPUT);
  pinMode(PIN_OLED_DC, OUTPUT);
  digitalWrite(PIN_OLED_CS, HIGH);
  SPI.begin(PIN_OLED_SCK, -1, PIN_OLED_MOSI, PIN_OLED_CS);
  SPI.beginTransaction(SPISettings(8000000, MSBFIRST, SPI_MODE0));
  vTaskDelay(pdMS_TO_TICKS(200)); // RST is tied to EN, so the panel resets with the board
  oledInit();

  unsigned long nextBlink = millis() + random(2000, 4500);
  int lastKey = -1;
  uint32_t lastSeq = 0;            // noticeSeq last drawn (0 = no notice on screen)
  int lastSignal = -1000;          // signal reading last drawn (-1000 = bars not on screen)
  unsigned long nextSignalAt = 0;  // when to measure the signal again
  unsigned long weakSince = 0;     // since when the signal is weak (0 = it isn't)
  unsigned long goodSince = 0;     // since when the signal is good (0 = it isn't)
  int lastLevel = -1;              // level bars last drawn (bars, colour, tick; -1 = not on screen)
  unsigned long nextLevelAt = 0;   // when to take the next mic level
  float level = 0;                 // the loudest mic block of the last LEVEL_REFRESH_MS
  float lookX = 0;                // smoothed eye shift in pixels, so the eyes glide over
  int heardScroll = 0;             // px the heard text still has to scroll up
  uint32_t lastHeard = 0;          // heardSeq last drawn (0 = heard text not on screen)
  int lastScroll = 0;
  uint64_t lastWifi = 0;           // the Wi-Fi screen's state last drawn (0 = not on screen)
  bool lastApHint = false;         // "Connect computer to ..." last drawn
  uint32_t lastProblem = 0;        // the problem text last drawn (0 = none on screen)
  uint32_t lastPreview = 0;        // the camera frame and bar last drawn (0 = preview not on screen)
  while (true) {
    Face f = faceNow();
    if (f == FACE_WIFI || f == FACE_PREVIEW) {}                // connecting / taking a photo: always that screen
    else if (settingsShown && f != FACE_SPEAK) f = FACE_SETTINGS;   // the list stays until Happy speaks
    else if (helpShown) f = FACE_HELP;                         // the command list, even while speaking
    else if (heardShown) f = FACE_HEARD;                       // the heard text, even while speaking
    unsigned long now = millis();
    portENTER_CRITICAL(&heardMux);                             // new heard text: scroll it in
    int added = heardAdded;
    heardAdded = 0;
    portEXIT_CRITICAL(&heardMux);
    if (f != FACE_HEARD) heardScroll = 0;                      // not on screen: no animation
    else {
      heardScroll = min(heardScroll + added, 128);
      if (heardScroll > 0) heardScroll -= min(heardScroll, max(HEARD_SCROLL_PX, heardScroll / 6));
    }
    if ((long)(now - nextSignalAt) >= 0) {                     // measure once a second, always:
      int dbm = (!apMode && WiFi.status() == WL_CONNECTED) ? WiFi.RSSI() : 0;   // a weak signal shows the bars
      signalDbm = dbm;
      nextSignalAt = now + 1000;
      bool weak = dbm != 0 && dbm < SIGNAL_DBM_OK;
      bool good = dbm != 0 && dbm >= SIGNAL_DBM_GOOD;
      if (!weak) weakSince = 0;
      else if (!weakSince) weakSince = now;
      if (!good) goodSince = 0;
      else if (!goodSince) goodSince = now;
      if (!signalAuto && weakSince && now - weakSince >= WEAK_SHOW_MS) {
        signalAuto = true;
        Serial.printf("Wi-Fi: weak signal (%d dBm) - showing the signal bars\n", dbm);
      } else if (signalAuto && goodSince && now - goodSince >= GOOD_HIDE_MS) {
        signalAuto = false;
        Serial.println("Wi-Fi: the signal has been good for a minute - hiding the signal bars");
      }
    }
    if ((long)(now - nextLevelAt) >= 0) {                      // the loudest moment of the last 1/10 s
      portENTER_CRITICAL(&levelMux);
      level = levelPeak;
      levelPeak = 0;
      portEXIT_CRITICAL(&levelMux);
      nextLevelAt = now + LEVEL_REFRESH_MS;
    }
    bool blink = false;
    if (f == FACE_IDLE || f == FACE_LISTEN || f == FACE_THINK) {
      if (now >= nextBlink + 140) nextBlink = now + random(2000, 4500);
      else if (now >= nextBlink) blink = true;
    }
    int mouth = f == FACE_SPEAK ? (int)(mouthOpen * 18) : 0;
    int dots = f == FACE_THINK || f == FACE_WIFI || (f == FACE_PREVIEW && previewThinking) ? (now / 300) % 4 : 0;

    // Look toward the last sound. While Happy thinks and answers, it keeps looking at you
    // (the mic isn't read then); GAZE_HOLD_MS after that, the eyes glide back to the middle.
    bool gazing = robotConfig.twoMics && (long)(gazeUntil - now) > 0;
    if (gazing && (f == FACE_THINK || f == FACE_SPEAK)) gazeUntil = now + GAZE_HOLD_MS;
    float want = 0;
    if (gazing) {
      // only the part the head hasn't turned yet: once the head faces the sound, eyes go to the middle
      float a = gazeAngle - headPanNow;
      if (fabsf(a) < DEAD_ZONE_DEG) a = 0;
      // Happy's left is the viewer's right, i.e. the right side (+x) of the display
      want = constrain(a / FULL_LOOK_DEG, -1.0f, 1.0f) * EYE_LOOK_PX;
    }
    lookX += (want - lookX) * 0.3f;
    int look = (int)lroundf(lookX);

    bool notice = (long)(noticeUntil - now) > 0;
    uint32_t seq = notice ? noticeSeq : 0;
    int sig = signalBarsUp() ? signalDbm * 2 + signalShown : -1000;   // the label changes with signalShown
    uint16_t lc = levelColor(level);
    int lvl = levelShown ? (levelBars(level) * 3 + (lc == BAR_GREEN ? 2 : lc == BAR_YELLOW)) * 16
                           + levelBars(levelStartAt()) : -1;
    int key = ((f * 2 + blink) * 64 + look + 32) * 1000 + mouth * 10 + dots;
    // the Wi-Fi screen also changes with the scan's result and the network being tried
    uint64_t wifiNow = f == FACE_WIFI ? ((uint64_t)wifiInRange << 32) | ((uint64_t)wifiFailed << 8) |
                                        ((uint32_t)(wifiTrying + 1) << 2) | (wifiProblemShown << 1) | wifiScanning | 1ull << 63 : 0;
    uint32_t heardNow = f == FACE_HEARD ? heardSeq : 0;
    uint32_t previewNow = f == FACE_PREVIEW ? previewSeq * 128 + previewPercent : 0;
    // the problem text (on the Wi-Fi screen or under the face): redraw when it changes or comes and goes
    uint32_t problemNow = (f == FACE_WIFI && wifiProblemShown) || problemShown(f) ? problemSeq * 2 + 1 : 0;
    if (key != lastKey || seq != lastSeq || sig != lastSignal || lvl != lastLevel ||
        heardNow != lastHeard || heardScroll != lastScroll || wifiNow != lastWifi ||
        apHintShown(f) != lastApHint || problemNow != lastProblem || previewNow != lastPreview) {
      drawFace(f, blink, mouth, dots, look, notice, level, heardScroll);
      lastPreview = previewNow;
      lastWifi = wifiNow;
      lastApHint = apHintShown(f);
      lastProblem = problemNow;
      lastHeard = heardNow;
      lastScroll = heardScroll;
      lastKey = key;
      lastSeq = seq;
      lastSignal = sig;
      lastLevel = lvl;
    }
    vTaskDelay(pdMS_TO_TICKS(30));
  }
}

// Puts "<name> <old> -> <new>" (or just "<name>" for the whole text) on the bottom line for NOTICE_MS.
// The display is 21 characters wide: the spaces around the arrow go first, then the end is cut.
void displayNotice(const char* name, const char* oldV, const char* newV) {
  char text[sizeof(noticeText)];
  int split = snprintf(text, sizeof(text), "%s", name);
  for (char* p = text; *p; p++) if (*p == '_') *p = ' ';
  if (oldV) {
    const char* arrow = split + strlen(oldV) + strlen(newV) + 5 <= 21 ? " -> " : "->";
    snprintf(text + split, sizeof(text) - split, " %s%s%s", oldV, arrow, newV);
  }
  text[21] = 0;
  split = min(split, 21);
  portENTER_CRITICAL(&noticeMux);
  memcpy(noticeText, text, sizeof(text));
  noticeSplit = split;
  portEXIT_CRITICAL(&noticeMux);
  noticeUntil = millis() + NOTICE_MS;
  noticeSeq = noticeSeq + 1;
}

// The "show settings" screen: a title, a grey header row ("now def range"), then two rows per
// setting: its label (cyan, left-aligned), and under it three right-aligned columns: the current
// value (white, or orange if it was changed from the default), the default and the allowed range
// (grey).
const uint16_t SETTING_DETAIL = 0x8410;  // grey
// The columns are right-aligned to these x, 2 characters apart at their widest: "1500" in now and
// def, "250-1500" in range (from x 80).
const int SET_COL_GAP     = 2 * 6;
const int SET_RANGE_RIGHT = 128;
const int SET_DEF_RIGHT   = SET_RANGE_RIGHT - 8 * 6 - SET_COL_GAP;   // 68
const int SET_NOW_RIGHT   = SET_DEF_RIGHT - 4 * 6 - SET_COL_GAP;     // 32

void drawSettingsScreen() {
  drawText(16, 2, "Settings", SMILE, 2);
  const int head = 20, top = 30;
  const int bottom = barRows() ? barsTop() - 1 : 127;   // leave room for the signal / level bars
  // a setting = label + values, 9 px apart; 20 px per setting, closer if the bars take room
  const int blockH = SETTINGS_COUNT > 1 ? min(20, (bottom - top - 16) / (SETTINGS_COUNT - 1)) : 20;
  drawText(SET_NOW_RIGHT - 18, head, "now", SETTING_DETAIL);
  drawText(SET_DEF_RIGHT - 18, head, "def", SETTING_DETAIL);
  drawText(SET_RANGE_RIGHT - 30, head, "range", SETTING_DETAIL);
  char buf[24], lo[12], hi[12];
  for (int i = 0; i < SETTINGS_COUNT; i++) {
    const Setting& s = SETTINGS[i];
    int y = top + i * blockH;
    drawText(0, y, s.label, EYES);
    y += 9;
    formatValue(buf, sizeof(buf), s.onOff, *s.value);
    bool changed = fabsf(*s.value - s.def) > 0.001f;
    drawText(SET_NOW_RIGHT - 6 * (int)strlen(buf), y, buf, changed ? SMILE : TEXT);
    formatValue(buf, sizeof(buf), s.onOff, s.def);
    drawText(SET_DEF_RIGHT - 6 * (int)strlen(buf), y, buf, SETTING_DETAIL);
    if (s.onOff) snprintf(buf, sizeof(buf), "on/off");          // "0.3-5", "250-1500"
    else {
      formatValue(lo, sizeof(lo), false, s.lo);
      formatValue(hi, sizeof(hi), false, s.hi);
      snprintf(buf, sizeof(buf), "%s-%s", lo, hi);
    }
    drawText(SET_RANGE_RIGHT - 6 * (int)strlen(buf), y, buf, SETTING_DETAIL);
  }
}

// Shrinks a 640x480 camera JPEG into previewImg for the display: decoded at 1/4 size (160x120),
// then every 5th pixel left out (128x96). percent = how full the bar under it is. false = the JPEG
// couldn't be decoded (garbled by the camera cable): the display keeps the frame from before.
bool displayPreview(const camera_fb_t* photo, int percent) {
  static uint16_t* small = nullptr;      // the 160x120 decoded frame (PSRAM, kept for the next time)
  const int SW = 160, SH = 120;
  if (!small) small = (uint16_t*)ps_malloc(SW * SH * sizeof(uint16_t));
  if (!previewImg) {
    // black until the first frame is decoded: fresh PSRAM is random, and shows as a scrambled picture
    previewImg = (uint16_t*)ps_calloc(PREVIEW_W * PREVIEW_H, sizeof(uint16_t));
  }
  if (!previewLock) previewLock = xSemaphoreCreateMutex();
  if (!small || !previewImg || !previewLock) return true;   // no preview, but the photo may be fine
  esp_jpeg_image_cfg_t cfg = {};
  cfg.indata = photo->buf;
  cfg.indata_size = photo->len;
  cfg.outbuf = (uint8_t*)small;
  cfg.outbuf_size = SW * SH * sizeof(uint16_t);
  cfg.out_format = JPEG_IMAGE_FORMAT_RGB565;
  cfg.out_scale = JPEG_IMAGE_SCALE_1_4;
  cfg.flags.swap_color_bytes = 1;        // big-endian, the way the display takes it
  esp_jpeg_image_output_t out = {};
  esp_err_t err = esp_jpeg_decode(&cfg, &out);
  bool ok = err == ESP_OK && out.width == SW && out.height == SH;
  if (!ok) Serial.printf("Camera: frame can't be decoded (%s, %ux%u, %u bytes)\n",
                         esp_err_to_name(err), out.width, out.height, (unsigned)photo->len);
  if (ok) {
    xSemaphoreTake(previewLock, portMAX_DELAY);
    for (int y = 0; y < PREVIEW_H; y++) {
      const uint16_t* row = small + (y * SH / PREVIEW_H) * SW;
      for (int x = 0; x < PREVIEW_W; x++) {
        int sx = x * SW / PREVIEW_W;
        previewImg[y * PREVIEW_W + x] = row[PREVIEW_MIRROR ? SW - 1 - sx : sx];
      }
    }
    xSemaphoreGive(previewLock);
    previewSeq++;
  }
  previewPercent = percent;
  return ok;
}

// For the level bars: faceTask takes the loudest block every 1/10 s.
void displayMicLevel(float level) {
  if (!levelShown) return;
  portENTER_CRITICAL(&levelMux);
  if (level > levelPeak) levelPeak = level;
  portEXIT_CRITICAL(&levelMux);
}

// "Happy, show ..." / "hide ...", right when the command arrives. The bars and lists stay that way
// through any other answers until the opposite command.
void displayShow(const String& show) {
  // "Happy, show / hide (wifi) signal": the bars go up (or away) right now, and stay that way
  // through any other answers until the opposite command
  if (show == "signal" || show == "hide_signal") {
    signalShown = show == "signal";
    Serial.println(signalShown ? "Signal bars: on" : "Signal bars: off");
  }
  // "Happy, show / hide (voice/sound) level": the same for the mic level bars
  if (show == "level" || show == "hide_level") {
    levelShown = show == "level";
    Serial.println(levelShown ? "Level bars: on" : "Level bars: off");
  }

  // "Happy, show / hide what you hear": the heard text instead of the face, or the face again.
  if (show == "hear" || show == "hide_hear") {
    heardShown = show == "hear";
    if (heardShown) helpShown = false;       // one full screen at a time
    Serial.println(heardShown ? "Heard text: on" : "Heard text: off");
  }
  // "Happy, show / hide help": the list of voice commands instead of the face, or the face again
  if (show == "help" || show == "hide_help") {
    helpShown = show == "help";
    if (helpShown) heardShown = false;
    Serial.println(helpShown ? "Help: on" : "Help: off");
  }
  // "Happy, clear screen" / "hide all": everything off, the plain face again (the settings list
  // goes too, as showSettings is false)
  if (show == "clear") {
    heardShown = helpShown = signalShown = levelShown = false;
    noticeUntil = millis();
    Serial.println("Display cleared: help, heard text, bars and notice off");
  }
}

// Happy heard words meant for it: hide the settings list now, before the answer downloads and plays.
void displayAddressed() { settingsShown = false; }

// "Happy, show settings": after the answer, the display lists the settings instead of the face. Any
// other answer brings the face back; if there was nothing to say, the list (if shown) stays.
void displayAnswered(const String& show, bool spoke) {
  if (show == "settings") settingsShown = true;
  else if (spoke) settingsShown = false;
}

void displayBegin() {
  xTaskCreatePinnedToCore(faceTask, "face", 4096, nullptr, 1, nullptr, 0);
}
