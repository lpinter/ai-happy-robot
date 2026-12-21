// Happy: ears + mouth
//
// Hands-free: just say "Happy, ..." - the ESP32 starts recording when it hears speech
// and stops after a short silence. The PC only answers if Whisper heard the name "Happy"
// (or if you reply within FOLLOW_UP_MS of Happy's last answer). Holding the BOOT button
// (GPIO 0) still works as push-to-talk, and then no name is needed.
// The ESP32-S3 records from the INMP441 (same pins as mic_test) and POSTs 16 kHz / 16-bit / mono raw PCM to
// the PC's stt_server.py /talk. The PC runs Whisper -> Gemma -> Kokoro and sends
// back Happy's spoken answer, which plays on the MAX98357A (same pins as amp_test).
// What you said and Happy's answer are also printed on the Serial Monitor (115200).
// Several Wi-Fi networks (WIFI_LIST in secrets.h): Happy joins the first one in the list that's in
// range, and talks to that network's PC address. Away from home (e.g. a phone hotspot) that can be
// the home PC over the internet (HTTPS, through a Cloudflare Tunnel), with the secret HAPPY_KEY.
// No network works? Happy starts its own Wi-Fi network (AP_SSID). Join it from
// the PC and Happy talks to that PC directly; everything runs on the PC, so no internet is needed.
// The 1.5" SSD1351 OLED (same pins and driver code as firmware/tests/oled_face) shows Happy's
// face: it blinks while waiting, opens its eyes wide while listening, looks up while thinking,
// and moves its mouth with the sound while speaking. The face runs in its own task on core 0,
// so drawing never interrupts the microphone or the speaker.
// The three micro servos (same pins and PWM code as firmware/tests/servo_test, servo_test2,
// servo_test3) go to their home position at start-up. Then a neck task (also on core 0) moves
// the head only while Happy thinks (turning toward the voice) or speaks (small nods with the
// speech and the head moves the AI asks for). The rest of the time (waiting, listening) the
// servos get no pulses at all, to save battery and keep the mic quiet.
// With a second INMP441 (L/R -> 3V3, sharing SCK/WS/SD with the first one) Happy hears where a
// sound comes from and looks that way with its eyes: sound from its left -> eyes look left, from
// its right -> eyes look right. Method from github.com/entron/esp32_sound_direction (MIT): the time
// difference between the two mics, found by cross-correlation (see "sound direction" below).
// As soon as you stop talking (while Happy thinks), it also turns its head (servo 1) toward the voice
// and stays facing that way after the answer (TURN_TO_SOUND).
//
// Noise handling: while waiting for "Happy", the ESP32 keeps measuring the room's base noise
// (the typical level of the quiet moments, see learnNoise). A recording starts above
// NOISE_FACTOR x that level and ends when your voice sinks back down to END_FACTOR x that level.
// It also keeps NOISE_CLIP_MS of pure room noise and sends it in front of every recording
// (header X-Happy-Noise); the PC uses it to filter that noise out before Whisper listens.
// In a noisy room the two mics also tell who is talking: only sound from the direction of the
// person who said "Happy" keeps the recording going, so other people talking don't (FOLLOW_SPEAKER_*).
//
// Fluid conversation: micTask reads the mic all the time into a ring buffer, also while Happy thinks
// and speaks. Talking while it thinks: Happy lets you finish, answers, then answers what you said
// (LISTEN_WHILE_THINKING). Talking while it speaks: it stops and listens to you (BARGE_IN).
//
// Settings by voice: "Happy, speak a bit quieter" changes the volume and saves it in the ESP32's
// flash, so it's kept after a restart (see "settings you can change by voice" below).
// "Happy, show settings" lists the setting names and values on the display instead of the face
// (changed ones in orange), each with its range and default, until Happy speaks again.
// "Happy, show wifi signal" puts 10 signal bars along the bottom of the display (red = weak,
// yellow = ok, green = good), updated every second, until "Happy, hide wifi signal".
// "Happy, show voice level" does the same for the mic level, 10 times a second (red = silence,
// yellow = keeps a recording going, green = wakes Happy), until "Happy, hide level".
// "Happy, show what you hear" replaces the face with a scrolling log of what Whisper heard: white =
// not meant for Happy (no "Happy" in it), yellow = taken as a prompt. It stays up (also while Happy
// speaks) until "Happy, hide what you hear".
// "Happy, show help" replaces the face with the list of voice commands Happy reacts to, until
// "Happy, hide help".
// "Happy, clear screen" or "Happy, hide all" hides everything above (help, heard text, settings list,
// signal and level bars, the settings-change notice) and brings back the plain face.
// "Happy, what do you see?" (or "look at this"): Happy says "Let me look." and turns its camera on
// (same camera code as firmware/tests/cam_snap). For 3 seconds the display shows what the camera
// sees, so you can get into the picture, with a bar of dashes that's full when the photo is taken.
// Then the camera goes off again and the photo goes to the PC's /see. Gemma looks at it and Happy
// says what it sees (see "camera" below).
// "Happy, look around and tell me where you are" (or "where are you", "what's around you"): Happy
// says "Let me look around.", turns its camera on, turns its head left, straight ahead and right,
// takes a photo at each (right away, no 3 seconds of preview), then turns back and sends the three photos to /see together. Gemma tells
// where Happy is and what is around it (see lookAround below).
//
// Board: ESP32S3 Dev Module, Flash 16MB, PSRAM "OPI PSRAM" (needed for the buffers).
// Core:  esp32 by Espressif 3.x (uses ESP_I2S.h, same as mic_test and amp_test).

#include <WiFi.h>
#include <ESPmDNS.h>
#include <HTTPClient.h>
#include <NetworkClientSecure.h>
#include <ESP_I2S.h>
#include <SPI.h>
#include <esp_system.h>
#include <Preferences.h>
#include <algorithm>
#include "esp_camera.h"
#include "jpeg_decoder.h"   // esp_jpeg (comes with the camera driver): the small preview of each frame

// Wi-Fi name/password and server URL live in secrets.h (gitignored), one per robot:
// speech-to-text/robots/<name>/secrets.h. `make upload <name>` adds that folder to the include path.
// First time: copy secrets.example.h there and fill in your values.
#if __has_include("secrets.h")
#include "secrets.h"
#else
#error "No secrets.h: upload with 'make upload happy' (or another robot's folder name). In the Arduino IDE, copy robots/<name>/secrets.h next to this sketch first."
#endif

// Happy's own Wi-Fi network, used when the router can't be reached (see startAccessPoint).
// Set these in secrets.h to change them. The password needs at least 8 characters.
#ifndef AP_SSID
#define AP_SSID "Happy-Robot"
#endif
#ifndef AP_PASS
#define AP_PASS "happy1234"
#endif
// Which robot this is. The PC gives every robot its own personality, wake word, memory and
// conversation, chosen by this name (lowercase a-z, 0-9, - or _). It's also the robot's name on the network.
#ifndef ROBOT_NAME
#define ROBOT_NAME "happy"
#endif
// The Wi-Fi networks Happy knows, in order of preference, each with the address of the PC to talk to
// there (see secrets.example.h): WIFI_LIST = { {"place", "name", "password", "url"}, ... }. Happy
// looks around and joins the first one in the list that's in range. url "" = the first network's url.
// place is only a note for you (where that network is); the sketch doesn't use it.
// Older secrets.h files without WIFI_LIST: WIFI_SSID/WIFI_PASS/STT_URL, then optionally
// WIFI2_SSID/WIFI2_PASS/STT_URL_REMOTE, make the same list.
struct WifiNet { const char* place; const char* ssid; const char* pass; const char* url; };
#ifdef WIFI_LIST
const WifiNet WIFI_NETS[] = WIFI_LIST;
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
const WifiNet WIFI_NETS[] = { {"", WIFI_SSID, WIFI_PASS, STT_URL}, {"", WIFI2_SSID, WIFI2_PASS, STT_URL_REMOTE} };
#endif
const int WIFI_NET_COUNT = sizeof(WIFI_NETS) / sizeof(WIFI_NETS[0]);
#ifndef HAPPY_KEY
#define HAPPY_KEY ""
#endif
const unsigned long ROUTER_WAIT_MS = 15000;   // how long to try each network before the next one (and in
                                              // the end Happy's own network)

// Roaming (mesh Wi-Fi such as Deco): the ESP32 stays on the access point it joined, even when
// Happy is carried next to another one. So Happy looks for the strongest access point with the
// same network name every ROAM_SCAN_MS, and right away when the signal turns weak, and moves to it.
const unsigned long ROAM_POLL_MS   = 1000;    // how often to read the signal strength
const unsigned long ROAM_SCAN_MS   = 30000;   // look for a stronger access point this often, whatever the signal
const int ROAM_WEAK_READINGS       = 3;       // this many weak readings in a row (~3 s) start a scan now...
const unsigned long ROAM_WEAK_RETRY_MS = 10000; // ...but at most this often, when no stronger one is around
const int ROAM_WEAK_DBM   = -70;              // below this the signal counts as weak
const int ROAM_BETTER_DB  = 8;                // only switch to an access point at least this much stronger
                                              // (so Happy doesn't hop between two about equal ones)

// INMP441 wiring (from the README / mic_test)
const int PIN_SCK = 42;
const int PIN_WS  = 41;
const int PIN_SD  = 1;
const int PIN_TALK = 0;          // BOOT button, LOW when pressed (shared with servo 3, see below)

const int SAMPLE_RATE = 16000;
// Safety caps only: normally a recording ends at the first SILENCE_MS pause. In a quiet room the
// end of your speech is easy to hear, so longer questions are allowed; in a noisy room the noise
// could keep a recording going, so it's cut off sooner.
const int MAX_SECONDS_QUIET = 20;   // longest recording when the room is quiet
const int MAX_SECONDS_NOISY = 10;   // longest recording when the room is noisy
const int QUIET_ROOM_NOISE  = 100;  // quiet room = base noise below this (SHOW_LEVELS prints it as "noise")
const int MAX_SECONDS = max(MAX_SECONDS_QUIET, MAX_SECONDS_NOISY);   // the buffer holds the longer one
const int MIC_SLOT    = 0;       // L/R tied to GND -> left slot (0). If text is always empty and peak ~0, try 1.
const int GAIN_SHIFT  = 14;      // 32-bit sample >> 16 = plain 16-bit; >> 14 adds ~12 dB (INMP441 is quiet)
const float MIC_LOWCUT_HZ = 100; // removes everything below this from both mics (slow drift, rumble), before the level is measured

// MAX98357A wiring (from the README / amp_test)
const int PIN_AMP_BCLK = 40;
const int PIN_AMP_LRC  = 39;
const int PIN_AMP_DIN  = 38;
const int VOLUME       = 70;     // 0-100 %. Lower it if the speaker distorts or the board resets. All the constants
                                 // in SETTINGS[] (below) are only defaults: the saved settings win
const int MAX_REPLY_SECONDS = 30;

// Hands-free listening. Set SHOW_LEVELS = true to see the mic level and pick MIN_LEVEL.
const bool  HANDS_FREE    = true;   // false = BOOT button only, like before
const bool  SHOW_LEVELS   = false;  // print the mic level twice a second (for tuning)
const int   MIN_LEVEL     = 300;    // never start recording below this loudness...
const float NOISE_FACTOR  = 3.0f;   // ...or below 3x the room's base noise
const int   NOISE_WINDOW_MS = 3000; // the base noise is measured over the last 3 s of waiting...
const float NOISE_PERCENTILE = 0.3f; // ...as the level that 30% of that time was quieter than
const float END_FACTOR    = 2.0f;   // the recording ends when your voice sinks to 2x the base noise...
const int   END_MIN_LEVEL = 200;    // ...or below this loudness, whichever is higher (quiet rooms)
// Noisy rooms (base noise >= QUIET_ROOM_NOISE): the noise goes up and down (talk, TV, music), and its
// loud moments would keep a recording going. So there the recording also ends when you sink below
// the noise's loud moments, and a sound must last longer to count as you talking again.
const float NOISE_PEAK_PERCENTILE = 0.9f; // the noise's loud moments: 90% of the waiting was quieter
const float NOISY_END_FACTOR  = 1.2f;     // noisy room: ends below 1.2x those loud moments...
const float NOISY_END_MAX     = 0.5f;     // ...but never above half your own speaking loudness
const int   NOISY_VOICE_RESET_MS = 150;   // noisy room: a sound must last this long to break a silence
const int   NOISE_CLIP_MS = 500;    // this much pure room noise goes to the PC with each recording (0 = off)
const int   START_MS      = 80;     // this much loud sound in a row starts a recording
const int   SILENCE_MS    = 1200;   // this much quiet ends the recording, and it's sent to the PC right away
const float SILENCE_DROP  = 0.15f;  // > 0: quiet also = below this share of your loudest moment in the
                                    // recording (ignores short room sounds far quieter than your voice)
const int   VOICE_RESET_MS = 50;    // a sound must last this long to break a silence (clicks don't count)
const int   PREROLL_MS    = 300;    // sound kept from just before the start, so the first word isn't cut
const int   MIN_SPEECH_MS = 300;    // shorter sounds (a clap, a door) are ignored
const int   FOLLOW_UP_MS  = 30000;  // after Happy answers, you can reply without saying "Happy" (0 = off)
const int   ECHO_FLUSH_MS = 300;    // after Happy speaks, throw away this much mic input (its own echo)

// Fluid conversation: a separate task (micTask) reads the mic all the time into a ring buffer, so
// nothing you say is lost while Happy is busy.
const int   MIC_RING_SECONDS = 12;  // how much unheard mic input the buffer keeps (PSRAM, ~64 KB per second)
// Talking while Happy thinks: once the answer has arrived, Happy first lets you finish, then speaks,
// then sends what you said (as a follow-up, no name needed).
const bool  LISTEN_WHILE_THINKING = true;
const int   THINKING_START_MS = 200; // this much loud sound in a row while Happy thinks counts as talking
// Interrupting (barge-in): start talking while Happy speaks and it stops and listens to you (at its
// next pause between sentences, see PAUSE_* below), or pat its head (USE_TOUCH).
// While it's speaking, the mic also hears Happy's own voice (the echo), so there your voice must be
// louder than BARGE_MARGIN x the echo Happy expects (it learns how loud its echo is as it speaks).
const bool  BARGE_IN      = true;   // false = Happy always finishes what it's saying
const int   BARGE_MS      = 250;    // this much of your voice in a row interrupts Happy
const float BARGE_MARGIN  = 3.5f;   // Original value:2.5f, 3.0f is too small, 3.5f is OK Happy stops by itself in mid-answer? raise it. Hard to interrupt? lower it
const float BARGE_FLOOR   = 1.0f;   // and always at least 1x the level that wakes Happy
// In Happy's pauses (the server leaves one after every sentence) the echo is gone, so there it hears
// you clearly. The speaker is usually so close to the mics that this is the only way talking works.
const float PAUSE_OUT_LEVEL = 150;  // Happy's playback below this (for ~240 ms) = a pause
const int   PAUSE_START_MS  = 48;   // this much voice in a pause makes Happy hold its speech and listen...
const int   PAUSE_HOLD_MS   = 400;  // ...for this long, with the speaker quiet...
const float PAUSE_VOICE_SHARE = 0.35f; // ...and if this share of it was loud, it stops (else goes on)
// Head pat: the copper pad on top of the head (firmware/tests/touch_test) stops Happy at once.
const bool  USE_TOUCH     = false;  // true once the pad is connected to PIN_TOUCH
const int   PIN_TOUCH     = 3;
const float TOUCH_TRIGGER = 1.3f;   // a touch reads at least 1.3x the untouched level
const float ECHO_GAIN_START = 6.0f; // the first guess of echo loudness / playback loudness: on purpose far too
                                    // high, so right after start-up only a loud voice interrupts. It then sinks
                                    // to the real echo while Happy speaks (after about 5 s of talking)
const float ECHO_LEARN_DOWN = 0.005f; // how fast it sinks (per 16 ms block); higher = sensitive sooner
const bool  SHOW_BARGE    = true;  // print mic level vs. echo while Happy speaks, twice a second (for tuning)

const size_t BLOCK    = 256;                          // mono samples per mic read
const int    BLOCK_MS = BLOCK * 1000 / SAMPLE_RATE;   // = 16 ms
const size_t PREROLL  = (size_t)SAMPLE_RATE * PREROLL_MS / 1000;
const size_t NOISE_CLIP = (size_t)SAMPLE_RATE * NOISE_CLIP_MS / 1000;
const int    NOISE_BLOCKS = NOISE_WINDOW_MS / BLOCK_MS;

I2SClass i2s;                    // microphone
I2SClass amp;                    // speaker
int16_t* pcm = nullptr;          // recording buffer in PSRAM, with room for the noise clip in front
uint8_t* reply = nullptr;        // Happy's answer (16 kHz, 16-bit mono) in PSRAM
const size_t MAX_SAMPLES = (size_t)SAMPLE_RATE * MAX_SECONDS;
const size_t MAX_REPLY_BYTES = (size_t)SAMPLE_RATE * 2 * MAX_REPLY_SECONDS;
int16_t block[BLOCK];            // one mic read
int16_t preroll[PREROLL];        // ring buffer: the last PREROLL_MS while waiting for speech
int16_t otherMic[BLOCK];         // the same read from the second mic (the slot that isn't MIC_SLOT)
// The mic ring buffer (see micTask): micTask adds blocks at micHead, readBlock takes them at micTail.
// Both only ever count up; block i is in slot i % MIC_RING_BLOCKS.
struct MicBlock { int16_t a[BLOCK], b[BLOCK]; float level; uint16_t n; };   // a = MIC_SLOT, b = the other mic
const uint32_t MIC_RING_BLOCKS = (uint32_t)MIC_RING_SECONDS * 1000 / BLOCK_MS;
MicBlock* micRing = nullptr;     // in PSRAM
volatile uint32_t micHead = 0, micTail = 0;
portMUX_TYPE micMux = portMUX_INITIALIZER_UNLOCKED;
SemaphoreHandle_t micReady;      // given after every new block
float echoGain = ECHO_GAIN_START; // Happy's echo at the mic / its playback loudness (learned in playReply)
size_t pendingSamples = 0;       // pcm holds something you said while Happy was thinking, to send next
float noise = MIN_LEVEL / NOISE_FACTOR;   // the room's base noise level (a guess until measured)
float noisePeak = noise;         // how loud the noise's own loud moments get (NOISE_PEAK_PERCENTILE)
float noiseLevels[NOISE_BLOCKS]; // the levels of the last NOISE_WINDOW_MS of waiting (ring buffer)
int noiseLevelHead = 0, noiseLevelCount = 0;
int16_t noiseClip[NOISE_CLIP + 1];   // ring buffer: the latest pure room noise (no speech)
size_t noiseClipHead = 0, noiseClipFilled = 0;
unsigned long lastAnswerAt = 0;  // when Happy last finished speaking (0 = never)
unsigned long speechStartAt = 0; // when the current recording started

// ------------------------------------------------------------------ face (1.5" SSD1351 OLED)
// Wiring (from the README / oled_face): CLK -> GPIO 21, DIN -> GPIO 47, CS -> GPIO 14,
// DC -> GPIO 2, RST -> EN, VCC -> 3V3, GND -> GND.
const bool SHOW_FACE   = true;   // false = no display connected
const int PIN_OLED_SCK  = 21;
const int PIN_OLED_MOSI = 47;
const int PIN_OLED_CS   = 14;
const int PIN_OLED_DC   = 2;

const uint16_t EYES  = 0x07FF;   // cyan (RGB565)
const uint16_t SMILE = 0xFD20;   // orange

const uint16_t TEXT  = 0xFFFF;   // white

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
volatile Face face = FACE_SLEEP; // set by the main loop, drawn by faceTask
volatile float mouthOpen = 0;    // 0..1, how loud Happy is speaking right now
volatile bool settingsShown = false;   // the settings list is up; faceTask shows it for every face but FACE_SPEAK

// The camera preview (FACE_PREVIEW): lookAndTell (core 1) shrinks each camera frame into previewImg,
// faceTask (core 0) draws it. previewLock keeps faceTask from drawing a half-written frame.
const int PREVIEW_W = 128, PREVIEW_H = 96;   // 4:3 like the photo, the top of the display
uint16_t* previewImg = nullptr;        // PREVIEW_W x PREVIEW_H, RGB565 big-endian like fb (in PSRAM)
SemaphoreHandle_t previewLock = nullptr;
volatile uint32_t previewSeq = 0;      // +1 per new frame, so faceTask redraws
volatile int previewPercent = 0;       // how full the bar of dashes is (100 = the photo is taken)
volatile bool previewThinking = false; // the photo is taken and the PC is looking at it: it stays up,
                                       // with "Thinking..." under it, until Happy speaks
volatile bool previewAround = false;   // "look around": the label says so instead of "Look at me"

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
extern volatile bool apMode;           // defined with the Wi-Fi code below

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
extern volatile float wakeLevelNow;    // settings, defined below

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
HeardLine heardLines[HEARD_MAX_LINES];   // ring buffer: written by addHeard (core 1), read by faceTask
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
const unsigned long PROBLEM_SHOW_MS = 3000;
volatile bool     wifiScanning = false;  // looking around for the known networks
volatile int      wifiTrying   = -1;     // the entry of WIFI_NETS being joined now (-1 = none)
volatile uint32_t wifiInRange  = 0;      // bit i = WIFI_NETS[i] was found by the scan
volatile uint32_t wifiFailed   = 0;      // bit i = joining WIFI_NETS[i] failed (red)
volatile bool     wifiProblemShown = false; // the Wi-Fi screen shows the problem text

// Connection problems, in two short lines of red text: on the Wi-Fi screen while joining a network
// fails, and under the face when talking to the PC fails (until an answer comes through again).
char problemText[2][22] = {"", ""};      // written by setProblem (core 1), drawn by faceTask (core 0)
volatile bool problemUp = false;         // a PC problem is shown under the face
volatile uint32_t problemSeq = 0;        // +1 per change, so faceTask redraws
portMUX_TYPE problemMux = portMUX_INITIALIZER_UNLOCKED;

void setProblem(const char* line1, const char* line2, bool underFace) {
  portENTER_CRITICAL(&problemMux);
  snprintf(problemText[0], sizeof(problemText[0]), "%s", line1);
  snprintf(problemText[1], sizeof(problemText[1]), "%s", line2);
  problemUp = underFace;
  problemSeq++;
  portEXIT_CRITICAL(&problemMux);
  Serial.printf("Problem: %s %s\n", line1, line2);
}

void clearProblem() {
  if (!problemUp) return;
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

// The face to go back to when Happy isn't busy: the settings list if it's up, else the normal face.
Face restingFace() { return settingsShown ? FACE_SETTINGS : FACE_IDLE; }

// ------------------------------------------------------------------ sound direction (2 mics)
// Wiring: a second INMP441 next to the first one, on the same SCK (GPIO 42), WS (GPIO 41) and
// SD (GPIO 1) wires, with VDD -> 3V3, GND -> GND and L/R -> 3V3 (the first mic has L/R -> GND).
// Mount the L/R -> GND mic on the robot's LEFT side and the L/R -> 3V3 mic on its RIGHT side
// (seen from the robot), MIC_DISTANCE_M apart, both facing forward.
// A sound from the left reaches the left mic a little earlier (at most ~0.4 ms). Comparing the two
// mics at every possible delay (cross-correlation) finds that delay, and the delay gives the angle.
// It can't tell front from back, and it only looks left/right (2 mics = one axis).
const bool  LOOK_AT_SOUND  = true;    // false = only one mic connected, the eyes stay in the middle
const bool  LOOK_FLIP      = false;  // head and eyes turn AWAY from the sound? flip this (or swap the two mics)
const bool  SHOW_DIRECTION = false;   // print every measured angle on the Serial Monitor (for tuning)
constexpr float MIC_DISTANCE_M = 0.106f;   // distance between the two mic holes, in metres. Measure yours!
constexpr float SOUND_SPEED    = 343.0f;  // m/s
constexpr int   MAX_LAG  = (int)(MIC_DISTANCE_M * SAMPLE_RATE / SOUND_SPEED) + 1;  // delays checked, in samples
const size_t DIR_WINDOW    = 1024;    // samples per measurement (64 ms)
const float  MIN_CORR      = 0.5f;    // how alike the two mics must sound (0..1) to trust the angle
const float  DEAD_ZONE_DEG = 15;      // sounds closer than this to straight ahead: look straight ahead
const float  FULL_LOOK_DEG = 45;      // sounds this far to the side (or more): eyes all the way over
const int    EYE_LOOK_PX   = 18;      // how far the eyes move to the side, in pixels
const int    GAZE_HOLD_MS  = 4000;    // keep looking that way this long after the last sound
// When you stop talking, the neck (servo 1) turns toward where the voice came from (while Happy
// thinks) and stays turned that way after the answer, until someone talks from somewhere else.
const bool   TURN_TO_SOUND = true;    // false = only the eyes look, the head stays where it is
const bool   MICS_ON_HEAD  = false;   // true = the two mics turn with the head (mounted on the face)

// Angles are measured from Happy's home position (servo 1 at SERVO_HOME), so they stay right
// even after the head has turned: + = Happy's left, - = its right (degrees).
volatile float gazeAngle = 0;          // where the last sound came from
volatile unsigned long gazeUntil = 0;  // millis() until which the eyes look at gazeAngle
volatile float facePan = 0;            // where the head rests when it isn't busy (set when Happy answers)
volatile float headPanNow = 0;         // where the head is turned right now (written by neckTask)
// Looking with the camera: while neckLooking, the head may move even though Happy isn't thinking or
// speaking, and goes to lookPan / lookNod (+ = up) instead of facePan / level; neckArrived = it got
// there (written by neckTask)
volatile bool  neckLooking = false;
volatile float lookPan = 0;
volatile float lookNod = 0;
volatile bool  neckArrived = false;
int16_t dirL[DIR_WINDOW], dirR[DIR_WINDOW];   // loud sound collected from both mics
size_t dirN = 0;
int dirCount = 0;                      // how many directions have been measured so far
float dirLast = NAN;                   // the latest one, in degrees from home (NAN = unsure)
unsigned long dirAt = 0;               // when it was measured

// Following the speaker: while recording in a noisy room, only talking from the direction of the
// person who said "Happy" keeps the recording going. Other people talking elsewhere in the room
// count as silence, so the recording ends when YOU stop. Needs the second mic (LOOK_AT_SOUND).
const bool  FOLLOW_SPEAKER_NOISY = true;   // in noisy rooms (base noise >= QUIET_ROOM_NOISE)
const bool  FOLLOW_SPEAKER_QUIET = false;  // in quiet rooms too (usually not needed there)
const float SPEAKER_TOLERANCE_DEG = 180;    // sound within this angle of the speaker = the speaker
const bool  UNSURE_IS_SPEAKER = false;     // a sound with no clear direction (far-away chatter,
                                           // echoes) counts as: true = the speaker, false = others

// How alike the two mics are (-1..1) when the right mic is shifted `lag` samples later.
float corrAtLag(const int16_t* l, const int16_t* r, int n, int lag) {
  int offL = lag < 0 ? -lag : 0, offR = lag > 0 ? lag : 0;
  int pairs = n - abs(lag);
  if (pairs < 2) return 0;
  float meanL = 0, meanR = 0;
  for (int i = 0; i < pairs; i++) { meanL += l[offL + i]; meanR += r[offR + i]; }
  meanL /= pairs; meanR /= pairs;
  float cross = 0, eL = 0, eR = 0;
  for (int i = 0; i < pairs; i++) {
    float a = l[offL + i] - meanL, b = r[offR + i] - meanR;
    cross += a * b; eL += a * a; eR += b * b;
  }
  float d = sqrtf(eL * eR);
  return d > 1.0f ? cross / d : 0;
}

// Angle of the sound in degrees (+ = from the left mic's side), or NAN if the mics don't agree
// well enough (echoes, two sounds at once, only one mic connected).
float soundAngle(const int16_t* l, const int16_t* r, int n) {
  float c[2 * MAX_LAG + 1];
  float best = -2;
  int bestLag = 0;
  for (int lag = -MAX_LAG; lag <= MAX_LAG; lag++) {
    c[lag + MAX_LAG] = corrAtLag(l, r, n, lag);
    if (c[lag + MAX_LAG] > best) { best = c[lag + MAX_LAG]; bestLag = lag; }
  }
  if (best < MIN_CORR) return NAN;
  float delay = bestLag;               // refine between two samples: fit a parabola through the peak
  if (bestLag > -MAX_LAG && bestLag < MAX_LAG) {
    float p = c[bestLag - 1 + MAX_LAG], q = c[bestLag + 1 + MAX_LAG];
    float den = p - 2 * best + q;
    if (fabsf(den) > 1e-6f) delay += constrain(0.5f * (p - q) / den, -1.0f, 1.0f);
  }
  float s = delay / SAMPLE_RATE * SOUND_SPEED / MIC_DISTANCE_M;   // = sin(angle)
  return asinf(constrain(s, -1.0f, 1.0f)) * 57.29578f;
}

void measureDirection() {
  float a = soundAngle(dirL, dirR, dirN);
  if (SHOW_DIRECTION) {
    if (isnan(a)) Serial.println("direction: unsure");
    else Serial.printf("direction: %+5.1f deg (%s)\n", a, fabsf(a) < DEAD_ZONE_DEG ? "ahead" : a > 0 ? "left" : "right");
  }
  dirCount++;
  dirAt = millis();
  dirLast = NAN;
  if (isnan(a)) return;
  if (LOOK_FLIP) a = -a;               // mics swapped: the measured side is the wrong way round
  dirLast = a + (MICS_ON_HEAD ? headPanNow : 0);     // for listenForSpeech: who is talking?
  if (fabsf(a) < DEAD_ZONE_DEG) a = 0;
  gazeAngle = a + (MICS_ON_HEAD ? headPanNow : 0);   // from the head's angle to the home angle
  gazeUntil = millis() + GAZE_HOLD_MS;
}

// Feed every mic block here. `mic` is the block from MIC_SLOT, otherMic holds the second mic.
// Only loud blocks in a row are measured; a quiet block ends the measurement.
void trackSound(const int16_t* mic, size_t got, bool loud) {
  if (!LOOK_AT_SOUND) return;
  if (!loud) {
    if (dirN >= DIR_WINDOW / 2) measureDirection();   // a short sound (a clap) still counts
    dirN = 0;
    return;
  }
  const int16_t* left  = MIC_SLOT == 0 ? mic : otherMic;   // slot 0 = the L/R -> GND mic = left
  const int16_t* right = MIC_SLOT == 0 ? otherMic : mic;
  for (size_t i = 0; i < got && dirN < DIR_WINDOW; i++, dirN++) {
    dirL[dirN] = left[i];
    dirR[dirN] = right[i];
  }
  if (dirN >= DIR_WINDOW) { measureDirection(); dirN = 0; }
}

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
  const int rows = min(WIFI_NET_COUNT, 6);         // room for 6 rows above the two status lines
  int trying = wifiTrying;
  uint32_t inRange = wifiInRange, failed = wifiFailed;
  bool problem = wifiProblemShown;
  char buf[24];
  for (int i = 0; i < rows; i++) {
    if (!strlen(WIFI_NETS[i].ssid)) continue;      // an unused entry (old secrets.h format)
    uint16_t c = (failed >> i) & 1 ? PROBLEM_RED : i == trying ? WIFI_TRYING : (inRange >> i) & 1 ? TEXT : WIFI_MISSING;
    snprintf(buf, sizeof(buf), "%d %.19s", i + 1, WIFI_NETS[i].ssid);   // 21 characters fit a row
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
void addHeard(const String& s, bool prompt) {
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

// What listenForSpeech does with a sound this loud: the levels where yellow and green start.
float levelEndAt()   { return max((float)END_MIN_LEVEL, noise * END_FACTOR); }
float levelStartAt() { return max((float)wakeLevelNow, noise * NOISE_FACTOR); }
uint16_t levelColor(float level) {
  return level >= levelStartAt() ? BAR_GREEN : level >= levelEndAt() ? BAR_YELLOW : BAR_RED;
}

extern const char* wifiSsid;     // the network being used, with the Wi-Fi code below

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
extern volatile uint32_t apClientIp;   // defined with the Wi-Fi code below
bool apHintShown(Face f) {
  return apMode && apClientIp == 0 && f <= FACE_SAD;   // the face screens, not the lists
}
void drawApHint() {
  char buf[24];
  drawText(7, 100, "Connect computer to", TEXT);
  snprintf(buf, sizeof(buf), "%.20s,", AP_SSID);
  drawText(max(0, 64 - 3 * (int)strlen(buf)), 109, buf, EYES);
  snprintf(buf, sizeof(buf), "%.21s", AP_PASS);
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
    Face f = face;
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
    bool gazing = LOOK_AT_SOUND && (long)(gazeUntil - now) > 0;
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

// ------------------------------------------------------------------ servos
// Wiring (from the README / servo_test, servo_test2, servo_test3): red -> 5V, brown -> GND,
// orange -> GPIO 45 (neck), GPIO 46 (servo 2), GPIO 0 (servo 3).
// No library: a 50 Hz PWM signal where the pulse width (0.5-2.5 ms) sets the angle.
// Servo 3 shares GPIO 0 with the BOOT button, so while the servos are on, push-to-talk is off
// (the pin is an output then); hands-free "Happy, ..." still works.
const bool USE_SERVOS = true;    // false = no servos connected, BOOT push-to-talk works again
const int  PIN_SERVOS[] = {45, 46, 0};
const int  NUM_SERVOS   = sizeof(PIN_SERVOS) / sizeof(PIN_SERVOS[0]);
// Start-up ("home") angle of each servo, same order as PIN_SERVOS. 90 = middle.
const int  SERVO_HOME[] = {85, 100, 80};
// true = keep sending the pulse so the servo actively holds its angle (it can buzz/jitter
// under load); false = stop the pulse once it has arrived, so it goes quiet and is held
// only by its gears' friction.
const bool SERVO_HOLD[] = {false, false, false};
// Hard end points (degrees) of each servo, same order as PIN_SERVOS. No move ever goes past
// these, whatever NECK_RANGE or a head move asks for. Servo 2's up end (the max) stops short
// of where the head hits the frame.
const float SERVO_MIN[] = {0, 0, 0};
const float SERVO_MAX[] = {180, 150, 180};
// All directions are from the viewpoint of the robot
// Servo 1 - right (0) to left (180) 
// Servo 2 - down (0) and up (180)
// Servo 3 - bank left (0) to right (180)

// Neck animation (see neckTask). The head moves only while Happy thinks or speaks; any other
// time (waiting, listening) it stops where it is and the pulses stop (unless SERVO_HOLD).
const bool  ANIMATE_NECK = true;     // false = the servos go home at start-up and stay there
const float NECK_RANGE[] = {180, 60, 180};  // how far (degrees) each servo may move away from home, either way
const float SPEAK_SWAY   = 1.0f;     // gentle sway while speaking: 0 = none, 1 = normal, 2 = twice as much
const float SPEAK_NOD    = 8.0f;     // how strongly the head nods with the speech (0 = no nodding)
const float MAX_SPEED    = 60.0f;    // degrees per second, never faster (gentler on the power supply too)

// Head moves the AI asks for ("Happy, turn your head left and right", "look up and down", "tilt
// your head"): the server sends them in X-Happy-Head, e.g. "left,up,tilt left,center", and neckTask
// plays them on servo 1 (left/right), servo 2 (up/down) and servo 3 (tilt) while Happy speaks.
const float HEAD_TURN = 90.0f;       // degrees for "left" / "right"           (stays within NECK_RANGE[0])
const float HEAD_LIFT = NECK_RANGE[1];  // degrees for "up" / "down": as far as servo 2 may go (also capped by SERVO_MIN[1] / SERVO_MAX[1])
const float HEAD_TILT = 45.0f;       // degrees for "tilt left" / "tilt right" (stays within NECK_RANGE[2])

// ------------------------------------------------------------------ settings you can change by voice
// "Happy, speak a bit quieter", "Happy, wait longer before you answer", "Happy, be less sensitive":
// the AI adds [SET: volume=50] to its answer, the server sends it in the X-Happy-Set header, and
// Happy saves the new value in its flash (NVS, via the Preferences library). Saved values are kept
// after a restart and after uploading a new sketch (unless "Erase All Flash Before Sketch Upload" is
// on). "Happy, reset your settings" goes back to the defaults: the constants VOLUME, SILENCE_MS, ...
// Every request tells the server the current values and their ranges (X-Happy-Settings), so the AI
// knows what "a bit louder" means. The server's log and the Serial Monitor show every change.
// To add a setting: a volatile float here, a row in SETTINGS[] (with a label of at most 21 characters
// for the display), and a line in SETTING_HELP in stt_server.py (that's what tells the AI what the
// setting does).
volatile float volumeNow, pauseNow, followUpNow, wakeLevelNow;
struct Setting { const char* name; const char* label; volatile float* value; float def, lo, hi; bool onOff; };
// name: at most 15 characters (NVS key); label: at most 21, for the "show settings" screen
const Setting SETTINGS[] = {
  {"volume",     "volume",     &volumeNow,    VOLUME,                 0,                  100,  false},  // %
  {"pause",      "pause - s wait fr you",      &pauseNow,     SILENCE_MS / 1000.0f,   0.3f,               5,    false},  // s of quiet that end a recording
  {"follow_up",  "follow up - s no wake",  &followUpNow,  FOLLOW_UP_MS / 1000.0f, 0,                  60,   false},  // s to reply without the name
  {"wake_level", "wake level - mic sens", &wakeLevelNow, MIN_LEVEL,              END_MIN_LEVEL + 50, 1500, false},  // loudness that starts a recording
};
Preferences prefs;
bool prefsOk = false;            // false = no flash storage: changes work until the next restart

// Loads the saved settings (or the defaults) at start-up and prints them.
void loadSettings() {
  prefsOk = prefs.begin("happy", false);
  if (!prefsOk) Serial.println("Settings: flash storage not available - using the defaults, changes won't be kept.");
  String list;
  char buf[48];
  for (const Setting& s : SETTINGS) {
    bool saved = prefsOk && prefs.isKey(s.name);
    *s.value = saved ? constrain(prefs.getFloat(s.name, s.def), s.lo, s.hi) : s.def;
    snprintf(buf, sizeof(buf), "  %s %g%s", s.name, (double)*s.value, saved ? "*" : "");
    list += buf;
  }
  Serial.printf("Settings (* = changed by voice):%s\n", list.c_str());
}

// "volume=70/0-100,pause=3/0.3-5,...": the current values and ranges, for the server.
String settingsHeader() {
  String h;
  char buf[64];
  for (const Setting& s : SETTINGS) {
    snprintf(buf, sizeof(buf), "%s%s=%g/%g-%g", h.length() ? "," : "", s.name,
             (double)*s.value, (double)s.lo, (double)s.hi);
    h += buf;
  }
  return h;
}

// A value as the display shows it: "on"/"off", "70", "1.5", "0.33".
void formatValue(char* out, size_t n, bool onOff, float v) {
  if (onOff) snprintf(out, n, "%s", v > 0.5f ? "on" : "off");
  else if (fabsf(v - lroundf(v)) < 0.005f) snprintf(out, n, "%ld", lroundf(v));
  else {
    snprintf(out, n, "%.2f", (double)v);
    char* e = out + strlen(out) - 1;
    while (*e == '0') *e-- = 0;                  // "1.50" -> "1.5"
    if (*e == '.') *e = 0;
  }
}

// Puts "<name> <old> -> <new>" (or just "<name>" for the whole text) on the bottom line for NOTICE_MS.
// The display is 21 characters wide: the spaces around the arrow go first, then the end is cut.
void showNotice(const char* name, const char* oldV, const char* newV) {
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

// Applies and saves "volume=50,pause=1.5" (or "reset") from the server. Values are clamped to
// each setting's range; unknown names and non-numbers are skipped.
void applySettings(const String& list) {
  for (int start = 0; start < (int)list.length();) {
    int comma = list.indexOf(',', start);
    if (comma < 0) comma = list.length();
    String item = list.substring(start, comma);
    item.trim();
    start = comma + 1;
    if (item == "reset") {
      if (prefsOk) prefs.clear();
      for (const Setting& s : SETTINGS) *s.value = s.def;
      Serial.println("Settings: back to the defaults.");
      showNotice("settings reset", nullptr, nullptr);
      continue;
    }
    int eq = item.indexOf('=');
    if (eq < 0) continue;
    String name = item.substring(0, eq), val = item.substring(eq + 1);
    name.trim();
    val.trim();
    const Setting* s = nullptr;
    for (const Setting& c : SETTINGS) if (name == c.name) s = &c;
    if (!s || !val.length() || !(isdigit(val[0]) || val[0] == '.' || val[0] == '-')) {
      Serial.printf("Settings: \"%s\" ignored (unknown setting or not a number)\n", item.c_str());
      continue;
    }
    float v = constrain(val.toFloat(), s->lo, s->hi);
    if (s->onOff) v = v >= 0.5f ? 1 : 0;
    float old = *s->value;
    *s->value = v;
    if (prefsOk) prefs.putFloat(s->name, v);
    Serial.printf("Setting: %s %g -> %g%s\n", s->name, (double)old, (double)v, prefsOk ? " (saved)" : " (not saved)");
    char oldV[16], newV[16];
    formatValue(oldV, sizeof(oldV), s->onOff, old);
    formatValue(newV, sizeof(newV), s->onOff, v);
    showNotice(s->name, oldV, newV);
  }
}

// The "show settings" screen: a title, a grey header row ("now def range"), then two rows per
// setting: its label (cyan, left-aligned), and under it three right-aligned columns: the current
// value (white, or orange if it was changed from the default), the default and the allowed range
// (grey).
const uint16_t SETTING_DETAIL = 0x8410;  // grey
const int SETTINGS_COUNT = sizeof(SETTINGS) / sizeof(SETTINGS[0]);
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

struct HeadStep { float pan, nod, roll; uint16_t ms; float k; };   // where to look, for how long, how quickly
const int MAX_HEAD_STEPS = 32;
HeadStep headSteps[MAX_HEAD_STEPS];  // filled by the main loop, taken by neckTask
volatile int  headCount = 0;
volatile bool headNew = false;
volatile bool headBusy = false;      // head moves are waiting or playing (cleared by neckTask)
portMUX_TYPE headMux = portMUX_INITIALIZER_UNLOCKED;

// Turns "left,up,tilt left,center" into steps for neckTask. Each move changes only its own
// direction, so "up,left" ends up looking up and to the left; "center" brings everything back.
// Unknown words are skipped.
void queueHeadMoves(const String& moves) {
  HeadStep s[MAX_HEAD_STEPS];
  int n = 0;
  float pan = 0, nod = 0, roll = 0;      // where the head is after the previous step
  auto add = [&](float p, float d, float r, uint16_t ms, float k) {
    if (n < MAX_HEAD_STEPS) s[n++] = {p, d, r, ms, k};
  };
  // time for an up/down move: the way there at MAX_SPEED, plus speeding up, slowing down and a short stay
  auto nodMs = [&](float to) { return (uint16_t)fmaxf(1300, fabsf(to - nod) / MAX_SPEED * 1000 + 700); };
  for (int start = 0; start < (int)moves.length();) {
    int comma = moves.indexOf(',', start);
    if (comma < 0) comma = moves.length();
    String m = moves.substring(start, comma);
    m.trim();
    start = comma + 1;
    if      (m == "left")       { pan  =  HEAD_TURN; add(pan, nod, roll, 1300, 0.07f); }
    else if (m == "right")      { pan  = -HEAD_TURN; add(pan, nod, roll, 1300, 0.07f); }
    else if (m == "up")         { uint16_t ms = nodMs( HEAD_LIFT); nod =  HEAD_LIFT; add(pan, nod, roll, ms, 0.07f); }
    else if (m == "down")       { uint16_t ms = nodMs(-HEAD_LIFT); nod = -HEAD_LIFT; add(pan, nod, roll, ms, 0.07f); }
    else if (m == "tilt left")  { roll = -HEAD_TILT; add(pan, nod, roll, 1300, 0.07f); }  // servo 3: 0 = bank left
    else if (m == "tilt right") { roll =  HEAD_TILT; add(pan, nod, roll, 1300, 0.07f); }
    else if (m == "center")     { uint16_t ms = nodMs(0); pan = nod = roll = 0; add(pan, nod, roll, ms, 0.07f); }
    else if (m == "shake") {             // a quick "no-no"
      for (int i = 0; i < 2; i++) { add(pan + 10, nod, roll, 350, 0.15f); add(pan - 10, nod, roll, 350, 0.15f); }
      add(pan, nod, roll, 500, 0.1f);
    } else if (m == "nod") {             // a quick "yes-yes"
      for (int i = 0; i < 2; i++) { add(pan, nod - 10, roll, 350, 0.15f); add(pan, nod + 3, roll, 350, 0.15f); }
      add(pan, nod, roll, 500, 0.1f);
    }
  }
  if (n == 0) return;
  const HeadStep& end = s[n - 1];
  if (end.pan != 0 || end.nod != 0 || end.roll != 0) s[n - 1].ms += 1500;   // left looking somewhere: stay a bit longer
  portENTER_CRITICAL(&headMux);
  memcpy(headSteps, s, n * sizeof(HeadStep));
  headCount = n;
  headNew = true;
  headBusy = true;
  portEXIT_CRITICAL(&headMux);
}

// After a short answer: lets the head finish its moves (at most 10 s) before Happy listens again,
// because neckTask drops them, and stops the head where it is, once the face isn't FACE_SPEAK.
void finishHeadMoves() {
  for (unsigned long t0 = millis(); headBusy && millis() - t0 < 10000;) delay(20);
}

// Sends the pulse for an angle, with fractions of a degree (1 duty step = ~1.2 us = ~0.1 degree),
// so slow moves glide instead of stepping a whole degree at a time. 14-bit duty, 20 ms period.
void servoWriteF(int pin, float deg) {
  float us = 500.0f + constrain(deg, 0.0f, 180.0f) * (2000.0f / 180.0f);
  ledcWrite(pin, (uint32_t)(us * 16384.0f / 20000.0f + 0.5f));
}

// Moves every servo to its home angle, one at a time, so they don't all pull current at once
// (that can brown out the board).
// The PWM is attached once, here, and never detached: attaching a pin again later sets up the
// shared PWM timer again, which glitches the pulses of the other servos and makes them all jump.
// "No pulses" is duty 0 instead (the line just stays LOW).
void servosToMiddle() {
  for (int i = 0; i < NUM_SERVOS; i++) {
    ledcAttach(PIN_SERVOS[i], 50, 14);
    servoWriteF(PIN_SERVOS[i], SERVO_HOME[i]);   // same float math as neckTask, so no step later
    delay(400);
  }
  delay(400);                    // let the last one arrive
  for (int i = 0; i < NUM_SERVOS; i++) {
    if (SERVO_HOLD[i]) continue;
    ledcWrite(PIN_SERVOS[i], 0); // no more pulses: the servo stops correcting (and buzzing)
  }
  Serial.printf("Servos: home position %d / %d / %d degrees.\n", SERVO_HOME[0], SERVO_HOME[1], SERVO_HOME[2]);
}

// Switches the servo pulses on (at the given angles) or off. Off = the servo motor stops
// driving, which saves battery and is silent; the gears' friction holds the head in place.
// Servos with SERVO_HOLD keep their pulse. Only the duty changes; the hardware applies it at
// the start of the next 20 ms period, so the first pulse after "on" is always a whole one.
void servosPower(bool on, const float* pos) {
  for (int i = 0; i < NUM_SERVOS; i++) {
    if (SERVO_HOLD[i]) continue;
    if (on) servoWriteF(PIN_SERVOS[i], pos[i]);
    else    ledcWrite(PIN_SERVOS[i], 0);
  }
}

// Slow, never-repeating sway for one axis (0 = turn, 1 = nod, 2 = tilt), in degrees.
// Sine waves whose periods don't divide into each other, so the pattern never visibly loops.
float neckDrift(int axis, float t) {
  switch (axis) {
    case 0:  return 2.5f * sinf(t * 0.83f)        + 1.2f * sinf(t * 2.03f + 1.3f);
    case 1:  return 1.0f * sinf(t * 1.57f)        + 1.0f * sinf(t * 0.61f + 0.7f);
    default: return 1.2f * sinf(t * 0.47f + 2.1f) + 0.5f * sinf(t * 1.31f);
  }
}

// Runs on core 0 at 50 Hz. The head moves only while Happy thinks (turns toward the voice /
// glides to its resting place) or speaks (nods with the speech, a gentle sway, and the head
// moves the AI asked for). Any other time (waiting, listening) it never moves: leftover head
// moves are dropped and the pulses stop right where the head is, so the servos stay silent.
// The position follows the goal through two smoothing stages, so every move starts and stops
// gently (an S-curve) instead of jumping. Offsets below: turn + = left, nod + = up, tilt + = right.
void neckTask(void*) {
  float pos[3], mid[3];                    // smoothed position, and the stage before it
  for (int i = 0; i < NUM_SERVOS; i++) pos[i] = mid[i] = SERVO_HOME[i];
  float talk = 0, talkSlow = 0;            // speech loudness: quick and slow follower
  HeadStep cmd[MAX_HEAD_STEPS];            // head moves the AI asked for (all three servos)
  int cmdN = 0, cmdI = 0;
  unsigned long cmdEnd = 0;
  bool powered = false;                    // servosToMiddle() left the pulses off
  TickType_t wake = xTaskGetTickCount();

  while (true) {
    Face f = face;
    unsigned long now = millis();
    float t = now / 1000.0f;
    const float maxStep = MAX_SPEED * 0.02f;

    // asked to move the head: these moves take over the servos until they're done
    if (headNew) {
      portENTER_CRITICAL(&headMux);
      cmdN = headCount;
      memcpy(cmd, headSteps, cmdN * sizeof(HeadStep));
      headNew = false;
      portEXIT_CRITICAL(&headMux);
      cmdI = -1;
      cmdEnd = 0;
    }
    // the head moves only while Happy thinks or speaks; any other time (waiting, listening, sad)
    // it stays still with the pulses off, so the servo noise never gets into the microphones
    bool looking = neckLooking;            // looking with the camera: move now, whatever the face
    bool still = f != FACE_THINK && f != FACE_SPEAK && !looking;
    if (still) cmdN = 0;                   // drop leftover head moves
    if (cmdN && now >= cmdEnd) {
      if (++cmdI < cmdN) cmdEnd = now + cmd[cmdI].ms;
      else cmdN = 0;                       // done
    }
    headBusy = cmdN > 0 || headNew;

    bool speaking = f == FACE_SPEAK;
    // the resting place: home, except servo 1 stays turned toward the last person Happy answered
    // (looking with the camera: where it should look right now)
    float rest[3] = {looking ? lookPan : facePan, looking ? lookNod : 0, 0};
    float restDeg[3];
    for (int i = 0; i < NUM_SERVOS; i++)
      restDeg[i] = constrain(SERVO_HOME[i] + constrain(rest[i], -NECK_RANGE[i], NECK_RANGE[i]), SERVO_MIN[i], SERVO_MAX[i]);
    bool atHome = true;
    for (int i = 0; i < NUM_SERVOS; i++)
      if (fabsf(pos[i] - restDeg[i]) > 0.3f || fabsf(mid[i] - restDeg[i]) > 0.3f) atHome = false;
    headPanNow = pos[0] - SERVO_HOME[0];
    neckArrived = atHome;

    // not thinking/speaking, or nothing to do: pulses off, servos silent and drawing no power
    if (still || (!speaking && !cmdN && atHome)) {
      if (powered) { servosPower(false, pos); powered = false; }
      talk = talkSlow = 0;
      vTaskDelayUntil(&wake, pdMS_TO_TICKS(20));
      continue;
    }
    if (!powered) { servosPower(true, pos); powered = true; }

    // speaking: nod on the stressed syllables (loudness above its own average) and sway a little
    talk += (mouthOpen - talk) * 0.08f;
    talkSlow += (talk - talkSlow) * 0.02f;
    float speech[3] = {0, 0, 0};
    float sway = 0;
    if (speaking) {
      speech[1] = SPEAK_NOD * (talk - talkSlow);
      speech[0] = 3.0f * sinf(t * 0.9f);
      sway = 0.8f * SPEAK_SWAY;
    }
    // otherwise: done talking, glide back to the resting place

    for (int i = 0; i < NUM_SERVOS; i++) {
      float off = rest[i] + speech[i] + neckDrift(i, t) * sway;
      float ki = 0.06f;                    // smoothing per stage: bigger = quicker moves
      if (cmdN) {                          // servo 1 = turn, servo 2 = nod, servo 3 = tilt
        float want = i == 0 ? cmd[cmdI].pan : i == 1 ? cmd[cmdI].nod : cmd[cmdI].roll;
        off = want;
        ki = cmd[cmdI].k;
      }
      float goal = SERVO_HOME[i] + constrain(off, -NECK_RANGE[i], NECK_RANGE[i]);
      goal = constrain(goal, SERVO_MIN[i], SERVO_MAX[i]);
      mid[i] += (goal - mid[i]) * ki;
      pos[i] += constrain((mid[i] - pos[i]) * ki * 1.5f, -maxStep, maxStep);
      servoWriteF(PIN_SERVOS[i], pos[i]);
    }
    vTaskDelayUntil(&wake, pdMS_TO_TICKS(20));     // one servo frame
  }
}

// BOOT button held? Always false while servo 3 owns GPIO 0.
bool talkPressed() {
  return !USE_SERVOS && digitalRead(PIN_TALK) == LOW;
}

// Access point mode: when the router can't be reached, Happy makes its own Wi-Fi network.
// Join it from the PC; the PC gets an address from Happy (e.g. 192.168.4.2), and Happy sends
// its recordings to that address, using the port and path from the first network's url.
// Restart Happy to go back to the router.
volatile bool apMode = false;
volatile uint32_t apClientIp = 0;   // the last computer that joined Happy's network (0 = none yet)

// Joining a network (see tryNetwork): what the router said. authFails = how many times in a row
// it refused the password, lastReason = why it last dropped Happy, staJoined = Happy got in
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
    Serial.printf("Wi-Fi: a computer joined Happy's network, IP %s\n", IPAddress(apClientIp).toString().c_str());
  } else if (event == ARDUINO_EVENT_WIFI_AP_STADISCONNECTED && WiFi.softAPgetStationNum() == 0) {
    apClientIp = 0;
    Serial.println("Wi-Fi: the computer left Happy's network");
  }
}

void startAccessPoint() {
  WiFi.disconnect(true);
  WiFi.mode(WIFI_AP);
  WiFi.setSleep(false);
  if (!WiFi.softAP(AP_SSID, AP_PASS)) {
    Serial.println("Wi-Fi: could not start Happy's own network (the password must be 8+ characters)");
    return;
  }
  apMode = true;
  Serial.printf("Wi-Fi: started Happy's own network \"%s\" (password \"%s\"), Happy's IP %s\n",
                AP_SSID, AP_PASS, WiFi.softAPIP().toString().c_str());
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

// The Wi-Fi network Happy is on (or trying): an entry of WIFI_NETS.
int wifiNet = 0;
const char* wifiSsid = WIFI_NETS[0].ssid;
const char* wifiPass = WIFI_NETS[0].pass;

// The PC's url on a network: its own, or the first network's when it has none.
const char* netUrl(int i) {
  return strlen(WIFI_NETS[i].url) ? WIFI_NETS[i].url : WIFI_NETS[0].url;
}

// The address to send recordings to: the url of the network Happy is on; with a .local name,
// the address the name stands for; in access point mode, the PC that joined Happy's network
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
      if (!mdnsStarted) mdnsStarted = MDNS.begin(ROBOT_NAME);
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
// ("sta is connecting, cannot set config") - Happy would keep trying the old network.
void stopJoining() {
  WiFi.setAutoReconnect(false);
  WiFi.disconnect();
  for (int i = 0; i < 20 && WiFi.status() != WL_DISCONNECTED && WiFi.status() != WL_IDLE_STATUS; i++) delay(50);
}

// Joining WIFI_NETS[i] failed: red in the list, the reason on the screen for PROBLEM_SHOW_MS.
void networkFailed(int i, const char* line1, const char* line2, const char* hint) {
  Serial.printf("\nWi-Fi: %s: %s %s - %s (router's last reason: %d)\n", WIFI_NETS[i].ssid, line1, line2, hint, lastReason);
  stopJoining();
  if (i < 32) wifiFailed |= 1u << i;
  setProblem(line1, line2, false);
  wifiProblemShown = true;
  delay(PROBLEM_SHOW_MS);        // time to read it
  wifiProblemShown = false;
}

// Tries to join WIFI_NETS[i] for up to ROUTER_WAIT_MS. Returns true when connected.
// inRange / rssi / auth: what the scan saw of it. When it fails, the display says why (networkFailed);
// the clear cases (wrong password, unsupported security, router full) are given up right away.
bool tryNetwork(int i, bool inRange, int rssi, wifi_auth_mode_t auth) {
  wifiNet = i;
  wifiSsid = WIFI_NETS[i].ssid;
  wifiPass = WIFI_NETS[i].pass;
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
        networkFailed(i, "Network found,", "no answer", "the router didn't let Happy in");
      return false;
    }
  }
  return true;
}

// Joins the first network of WIFI_NETS that's in range (in the list's order). If none of them
// works, Happy starts its own network.
void connectWifi() {
  if (apMode || WiFi.status() == WL_CONNECTED) return;
  wifiInRange = 0;               // the display lists the networks while Happy connects
  wifiFailed = 0;
  wifiTrying = -1;
  wifiScanning = true;
  face = FACE_WIFI;
  static bool eventsHooked = false;
  if (!eventsHooked) { WiFi.onEvent(onApEvent); eventsHooked = true; }
  WiFi.setHostname(ROBOT_NAME);  // name shown in the router's client list; must come before WiFi.mode()
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  // Mesh (e.g. Deco): several access points share one SSID. The default fast scan joins the
  // first one it hears; scan all channels and join the one with the strongest signal instead.
  WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);
  WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);

  // which of the known networks are in range
  Serial.println("Wi-Fi: looking for known networks...");
  bool inRange[WIFI_NET_COUNT] = {};
  int rssi[WIFI_NET_COUNT];                              // its strongest access point, dBm
  wifi_auth_mode_t auth[WIFI_NET_COUNT];                 // its security
  int seen = 0;
  int found = WiFi.scanNetworks();
  for (int i = 0; i < WIFI_NET_COUNT; i++) {
    rssi[i] = -127;
    auth[i] = WIFI_AUTH_WPA2_PSK;
    if (!strlen(WIFI_NETS[i].ssid)) continue;            // an unused entry
    for (int j = 0; j < found; j++) {
      if (WiFi.SSID(j) != WIFI_NETS[i].ssid || WiFi.RSSI(j) <= rssi[i]) continue;
      inRange[i] = true;
      rssi[i] = WiFi.RSSI(j);
      auth[i] = WiFi.encryptionType(j);
    }
    if (inRange[i]) { seen++; if (i < 32) wifiInRange |= 1u << i; }
    if (inRange[i]) Serial.printf("  %d. %-24s in range, %d dBm\n", i + 1, WIFI_NETS[i].ssid, rssi[i]);
    else            Serial.printf("  %d. %-24s -\n", i + 1, WIFI_NETS[i].ssid);
  }
  WiFi.scanDelete();
  wifiScanning = false;

  // the ones in range, in the list's order; none in range (or a hidden network): try them all
  for (int i = 0; i < WIFI_NET_COUNT; i++) {
    if (!strlen(WIFI_NETS[i].ssid) || (seen && !inRange[i])) continue;
    if (tryNetwork(i, inRange[i], rssi[i], auth[i])) {
      serverIp = IPAddress();     // another network: look the PC's .local name up again
      Serial.printf("\nWi-Fi: connected to %s, IP %s, access point %s (channel %d, %d dBm)\n",
                    wifiSsid, WiFi.localIP().toString().c_str(), WiFi.BSSIDstr().c_str(),
                    WiFi.channel(), WiFi.RSSI());
      Serial.printf("Wi-Fi: talking to %s\n", netUrl(i));
      wifiTrying = -1;
      face = restingFace();       // the network list goes, the face comes back
      return;
    }
  }
  wifiTrying = -1;
  startAccessPoint();
  face = restingFace();
}

// Held while Happy talks to the PC, and while roaming, so a switch never cuts off a request.
SemaphoreHandle_t wifiLock = nullptr;

// Scans for the same network name and moves to a clearly stronger access point, if there is one.
// Returns true if Happy switched.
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

// Low-cut filter (2nd-order Butterworth high-pass), one per mic. The INMP441s' signal can drift slowly
// (a few Hz): you can't hear it, but it made the level, the base noise and the sound direction wrong.
struct LowCut {
  float b0, a1, a2, z1 = 0, z2 = 0;
  explicit LowCut(float hz) {
    float k = tanf(PI * hz / SAMPLE_RATE);
    b0 = 1 / (1 + 1.41421356f * k + k * k);
    a1 = 2 * (k * k - 1) * b0;
    a2 = (1 - 1.41421356f * k + k * k) * b0;
  }
  float operator()(float x) {
    float y = b0 * x + z1;
    z1 = -2 * b0 * x - a1 * y + z2;
    z2 = b0 * x - a2 * y;
    return y;
  }
};

// Reads one block from the mic hardware: 16-bit mono of both mics, and the loudness of the main
// one (RMS with the DC offset removed). Only micTask calls this.
void micReadRaw(MicBlock& m) {
  static int32_t frame[2 * BLOCK];   // stereo frames of 32-bit samples
  static LowCut cutA(MIC_LOWCUT_HZ), cutB(MIC_LOWCUT_HZ);   // the same filter for both, so the direction stays right
  size_t got = i2s.readBytes((char*)frame, sizeof(frame)) / sizeof(int32_t);
  size_t n = 0;
  int64_t sum = 0, sumSq = 0;
  for (size_t i = 0; i + 1 < got; i += 2) {
    // filter first, then limit to 16 bits: the drift doesn't use up the range
    int32_t s = constrain((int32_t)cutA(frame[i + MIC_SLOT] >> GAIN_SHIFT), -32768, 32767);
    int32_t o = constrain((int32_t)cutB(frame[i + 1 - MIC_SLOT] >> GAIN_SHIFT), -32768, 32767);
    m.b[n] = (int16_t)o;           // second mic: only used for the sound direction
    m.a[n++] = (int16_t)s;
    sum += s;
    sumSq += (int64_t)s * s;
  }
  m.n = n;
  if (n == 0) { m.level = 0; return; }
  float mean = (float)sum / n;
  float var = (float)sumSq / n - mean * mean;
  m.level = var > 0 ? sqrtf(var) : 0;
  if (levelShown) {              // for the level bars: faceTask takes the loudest block every 1/10 s
    portENTER_CRITICAL(&levelMux);
    if (m.level > levelPeak) levelPeak = m.level;
    portEXIT_CRITICAL(&levelMux);
  }
}

// Reads the mic all the time, also while Happy thinks and speaks, into the ring buffer. When the
// buffer is full (nobody took anything for MIC_RING_SECONDS) the oldest block goes.
void micTask(void*) {
  static MicBlock m;
  while (true) {
    micReadRaw(m);
    if (m.n == 0) { vTaskDelay(1); continue; }
    portENTER_CRITICAL(&micMux);
    if (micHead - micTail >= MIC_RING_BLOCKS) micTail++;
    memcpy(&micRing[micHead % MIC_RING_BLOCKS], &m, sizeof(m));
    micHead++;
    portEXIT_CRITICAL(&micMux);
    xSemaphoreGive(micReady);
  }
}

uint32_t micNow() { return micHead; }                  // the number of the next block micTask adds
uint32_t micBuffered() { return micHead - micTail; }   // blocks waiting to be read

// Drops everything older than block `at` (never past what has arrived).
void micSkipTo(uint32_t at) {
  portENTER_CRITICAL(&micMux);
  if ((int32_t)(at - micHead) > 0) at = micHead;
  if ((int32_t)(at - micTail) > 0) micTail = at;
  portEXIT_CRITICAL(&micMux);
}

// The loudness of block `i`, if it's still in the buffer.
bool micLevelAt(uint32_t i, float& level) {
  bool ok = false;
  portENTER_CRITICAL(&micMux);
  if ((int32_t)(i - micTail) >= 0 && (int32_t)(micHead - i) > 0) {
    level = micRing[i % MIC_RING_BLOCKS].level;
    ok = true;
  }
  portEXIT_CRITICAL(&micMux);
  return ok;
}

// Takes the next block from the ring buffer (waits for it if there's none yet) as 16-bit mono
// into `out`, and the second mic's into otherMic. Returns the sample count; `level` gets the loudness.
size_t readBlock(int16_t* out, float& level) {
  while (micHead == micTail) xSemaphoreTake(micReady, pdMS_TO_TICKS(50));
  portENTER_CRITICAL(&micMux);
  const MicBlock& m = micRing[micTail % MIC_RING_BLOCKS];
  size_t n = m.n;
  memcpy(out, m.a, n * sizeof(int16_t));
  memcpy(otherMic, m.b, n * sizeof(int16_t));
  level = m.level;
  micTail++;
  portEXIT_CRITICAL(&micMux);
  return n;
}

// Did someone start talking in what's waiting in the buffer (THINKING_START_MS of loud sound in a row)?
bool speechInBuffer() {
  const int need = max(1, THINKING_START_MS / BLOCK_MS);
  const float threshold = levelStartAt();
  int loud = 0;
  float level;
  for (uint32_t i = micTail; micLevelAt(i, level); i++) {
    loud = level > threshold ? loud + 1 : 0;
    if (loud >= need) return true;
  }
  return false;
}

// Measures the room's base noise from the mic level while Happy waits: the level that
// NOISE_PERCENTILE of the last NOISE_WINDOW_MS was quieter than. A word, a clap or a door now and
// then hardly moves it, while a fan or music that keeps going becomes the new base level.
void learnNoise(float level) {
  noiseLevels[noiseLevelHead] = level;
  noiseLevelHead = (noiseLevelHead + 1) % NOISE_BLOCKS;
  if (noiseLevelCount < NOISE_BLOCKS) noiseLevelCount++;
  if (noiseLevelCount < 10) return;    // too little yet: keep the guess
  static float sorted[NOISE_BLOCKS];
  memcpy(sorted, noiseLevels, noiseLevelCount * sizeof(float));
  int k = (int)(noiseLevelCount * NOISE_PERCENTILE);
  std::nth_element(sorted, sorted + k, sorted + noiseLevelCount);
  noise = max(sorted[k], 1.0f);
  k = min((int)(noiseLevelCount * NOISE_PEAK_PERCENTILE), noiseLevelCount - 1);
  std::nth_element(sorted, sorted + k, sorted + noiseLevelCount);
  noisePeak = max(sorted[k], noise);
}

// The recording limit for the room as measured right now, in seconds.
int maxSecondsNow() {
  return noise < QUIET_ROOM_NOISE ? MAX_SECONDS_QUIET : MAX_SECONDS_NOISY;
}

// Keeps the latest NOISE_CLIP samples of pure room noise (blocks no louder than the end level),
// for the PC's noise filter.
void keepNoise(const int16_t* in, size_t got, float level) {
  if (NOISE_CLIP == 0 || level > noise * END_FACTOR) return;
  for (size_t i = 0; i < got; i++) {
    noiseClip[noiseClipHead] = in[i];
    noiseClipHead = (noiseClipHead + 1) % NOISE_CLIP;
    if (noiseClipFilled < NOISE_CLIP) noiseClipFilled++;
  }
}

// Throw away `ms` of mic input (stale audio and Happy's own echo).
// Everything already in the buffer goes, and then the next `ms` as it arrives.
void flushMic(int ms) {
  float level;
  micSkipTo(micNow());
  for (int t = 0; t < ms; t += BLOCK_MS) readBlock(block, level);
  dirN = 0;                      // don't glue old sound to the next measurement
}

size_t recordWhileHeld() {
  size_t n = 0;
  float level;
  face = FACE_LISTEN;
  flushMic(100);                 // let the mic settle
  const size_t limit = (size_t)SAMPLE_RATE * maxSecondsNow();
  while (talkPressed() && n < limit) {
    size_t got = readBlock(block, level);
    trackSound(block, got, level > wakeLevelNow);
    for (size_t i = 0; i < got && n < limit; i++) pcm[n++] = block[i];
  }
  return n;
}

// Waits until someone speaks, then records until they stop.
// Returns the number of samples, or 0 if it was only a short noise or the BOOT button was pressed.
// maxWaitBlocks >= 0: give up (return 0) if nobody has started talking after that many blocks.
size_t listenForSpeech(int maxWaitBlocks = -1) {
  const int startBlocks = START_MS / BLOCK_MS;
  const int silenceBlocks = (int)(pauseNow * 1000) / BLOCK_MS;
  size_t head = 0, filled = 0;   // preroll ring buffer
  int loud = 0;
  float level, threshold = wakeLevelNow;
  unsigned long lastShow = 0;

  // 1. wait for a few loud blocks in a row, measuring the room's base noise all the while
  while (true) {
    if (talkPressed()) return 0;
    if (maxWaitBlocks >= 0 && maxWaitBlocks-- == 0) return 0;
    size_t got = readBlock(block, level);
    for (size_t i = 0; i < got; i++) {
      preroll[head] = block[i];
      head = (head + 1) % PREROLL;
      if (filled < PREROLL) filled++;
    }
    learnNoise(level);
    keepNoise(block, got, level);
    threshold = max((float)wakeLevelNow, noise * NOISE_FACTOR);
    trackSound(block, got, level > threshold);   // any loud sound turns the eyes, not only "Happy"
    if (SHOW_LEVELS && millis() - lastShow > 500) {
      Serial.printf("level %5.0f   noise %5.0f   loud moments %5.0f   threshold %5.0f\n",
                    level, noise, noisePeak, threshold);
      lastShow = millis();
    }
    if (level > threshold) {
      if (++loud >= startBlocks) break;
    } else {
      loud = 0;
    }
  }

  // 2. record: first the preroll (it holds the start of the word), then until a silence
  speechStartAt = millis();
  face = FACE_LISTEN;
  Serial.println("Listening...");
  size_t n = 0;
  size_t oldest = (head + PREROLL - filled) % PREROLL;
  for (size_t i = 0; i < filled; i++) pcm[n++] = preroll[(oldest + i) % PREROLL];

  // Silence = the (smoothed) level has sunk back to the room's base noise (END_FACTOR x the noise
  // measured while waiting), or, if SILENCE_DROP is set, far below how loud you were speaking.
  // In a noisy room also: below the noise's own loud moments (see NOISY_END_FACTOR).
  // Only a sound lasting VOICE_RESET_MS breaks a silence, so single clicks don't restart it.
  const bool noisyRoom = noise >= QUIET_ROOM_NOISE;   // decided once, from the noise measured while waiting
  // never wait for quieter than END_MIN_LEVEL: in a very quiet room, breathing or a keyboard
  // would otherwise keep the recording going
  const float baseEnd = max(noise * END_FACTOR, (float)END_MIN_LEVEL);
  const int maxSeconds = maxSecondsNow();
  const size_t limit = (size_t)SAMPLE_RATE * maxSeconds;
  if (noisyRoom)
    Serial.printf("Base noise %.0f, loud moments %.0f (noisy room, up to %d s): started above %.0f, ends below %.0f\n",
                  noise, noisePeak, maxSeconds, threshold, max(baseEnd, noisePeak * NOISY_END_FACTOR));
  else
    Serial.printf("Base noise %.0f (quiet room, up to %d s): started above %.0f, ends below %.0f\n",
                  noise, maxSeconds, threshold, baseEnd);
  const int resetBlocks = max(1, (noisyRoom ? NOISY_VOICE_RESET_MS : VOICE_RESET_MS) / BLOCK_MS);

  // Following the speaker (FOLLOW_SPEAKER_*): the direction measured while "Happy" was said is
  // the speaker's. Each loud stretch after that is checked against it (one measurement every
  // 64 ms of sound), and talking from anywhere else counts as silence.
  const bool follow = LOOK_AT_SOUND && (noisyRoom ? FOLLOW_SPEAKER_NOISY : FOLLOW_SPEAKER_QUIET);
  enum { WHO_PENDING, WHO_SPEAKER, WHO_OTHER, WHO_UNSURE } who = WHO_PENDING;
  bool speakerKnown = follow && !isnan(dirLast) && millis() - dirAt < (unsigned long)START_MS + 200;
  float speakerAngle = speakerKnown ? dirLast : 0;
  int seenDir = dirCount;
  if (speakerKnown) Serial.printf("Speaker at %+.0f deg: only their voice keeps the recording going.\n", speakerAngle);

  int quiet = 0, voiced = loud, loudRun = 0;
  float smooth = level, speechLevel = level, peakLevel = level, endLevel = baseEnd;
  while (n < limit && quiet < silenceBlocks) {
    size_t got = readBlock(block, level);
    for (size_t i = 0; i < got && n < limit; i++) pcm[n++] = block[i];
    smooth += (level - smooth) * 0.5f;                           // ~30 ms smoothing
    if (smooth > speechLevel) speechLevel = smooth;              // follow your voice up quickly...
    else speechLevel += (smooth - speechLevel) * 0.005f;         // ...and down only very slowly
    if (smooth > peakLevel) peakLevel = smooth;                  // your loudest moment (never sinks)
    if (noisyRoom)   // below the noise's loud moments = you stopped; but never cut off your own voice
      endLevel = max(baseEnd, min(noisePeak * NOISY_END_FACTOR, speechLevel * NOISY_END_MAX));
    // SILENCE_DROP compares with your loudest moment, not speechLevel: speechLevel sinks back to
    // the room's short bursts (a clock, a keyboard) within seconds, and then they'd keep it going
    bool isQuiet = smooth < endLevel || (SILENCE_DROP > 0 && smooth < peakLevel * SILENCE_DROP);
    if (!isQuiet && loudRun == 0) who = WHO_PENDING;             // a new loud stretch: whose is it?
    trackSound(block, got, !isQuiet);           // measures the direction of every loud stretch

    if (follow && dirCount != seenDir) {        // a new direction was just measured
      seenDir = dirCount;
      if (isnan(dirLast)) {
        who = WHO_UNSURE;
      } else if (!speakerKnown) {               // first clear direction = the speaker
        speakerKnown = true;
        speakerAngle = dirLast;
        who = WHO_SPEAKER;
        Serial.printf("Speaker at %+.0f deg: only their voice keeps the recording going.\n", speakerAngle);
      } else if (fabsf(dirLast - speakerAngle) <= SPEAKER_TOLERANCE_DEG) {
        who = WHO_SPEAKER;
        speakerAngle += (dirLast - speakerAngle) * 0.2f;         // follow them if they move a little
      } else {
        if (who != WHO_OTHER && (SHOW_LEVELS || SHOW_DIRECTION))
          Serial.printf("Someone else talking at %+.0f deg - doesn't count.\n", dirLast);
        who = WHO_OTHER;
      }
      if (speakerKnown && who != WHO_SPEAKER) {  // the eyes stay on the speaker
        gazeAngle = fabsf(speakerAngle) < DEAD_ZONE_DEG ? 0 : speakerAngle;
      }
    }
    // not knowing the speaker's direction (yet), or not measured yet: go by the level alone
    bool fromSpeaker = !follow || !speakerKnown || who == WHO_PENDING || who == WHO_SPEAKER ||
                       (who == WHO_UNSURE && UNSURE_IS_SPEAKER);

    if (!isQuiet) {
      voiced++;
      if (++loudRun >= resetBlocks && fromSpeaker) quiet = 0;
      else quiet++;                     // too short (yet) to break the silence, or someone else
    } else {
      loudRun = 0;
      quiet++;
    }
    if (SHOW_LEVELS && millis() - lastShow > 500) {
      const char* whoName[] = {"?", "speaker", "other", "unsure"};
      Serial.printf("rec level %5.0f   end %5.0f   speech %5.0f   quiet %4d ms   %s\n",
                    smooth, max(endLevel, peakLevel * SILENCE_DROP), speechLevel, quiet * BLOCK_MS,
                    follow ? whoName[who] : "");
      lastShow = millis();
    }
  }
  if (speakerKnown) {                   // Happy turns toward the speaker, not the last voice it heard
    gazeAngle = fabsf(speakerAngle) < DEAD_ZONE_DEG ? 0 : speakerAngle;
    gazeUntil = millis() + GAZE_HOLD_MS;
  }
  if (quiet >= silenceBlocks) Serial.printf("Silence after %.1f s - sending.\n", (millis() - speechStartAt) / 1000.0f);
  else Serial.printf("Hit the %d s limit - sending.\n", maxSeconds);
  if (voiced * BLOCK_MS < MIN_SPEECH_MS) {
    Serial.println("Just a noise, ignored.");
    face = restingFace();
    return 0;
  }
  // cut the trailing silence down to ~300 ms (less for Whisper to imagine words in)
  size_t extra = quiet > 20 ? (size_t)(quiet - 20) * BLOCK : 0;
  if (extra < n) n -= extra;
  return n;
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

// Head pat (USE_TOUCH): the copper pad on GPIO 3, read by the ESP32-S3's touch sensor (same as
// firmware/tests/touch_test). A touch reads at least TOUCH_TRIGGER x the untouched level.
uint32_t touchBase = 0;          // the untouched level, measured at start-up, then followed slowly

void touchInit() {
  if (!USE_TOUCH) return;
  uint64_t sum = 0;
  for (int i = 0; i < 20; i++) { sum += touchRead(PIN_TOUCH); delay(20); }
  touchBase = max((uint64_t)1, sum / 20);
  Serial.printf("Head pat: untouched level %u (a touch reads above %.0f)\n", touchBase, touchBase * TOUCH_TRIGGER);
}

// True once the pad has read as touched twice in a row.
bool headPatted() {
  static int hits = 0;
  uint32_t v = touchRead(PIN_TOUCH);
  bool touched = v > touchBase * TOUCH_TRIGGER;
  if (!touched) touchBase += ((int32_t)v - (int32_t)touchBase) / 32;   // follow slow drift (humidity, temperature)
  hits = touched ? hits + 1 : 0;
  return hits >= 2;
}

// Plays the answer in `reply`. Returns true if you interrupted it: then the buffer starts just
// before your voice (or at the head pat), for listenForSpeech. Otherwise everything heard while
// Happy spoke (its own echo) is thrown away, and ECHO_FLUSH_MS more.
//
// Three ways to interrupt:
// 1. A head pat (USE_TOUCH): stops Happy at once.
// 2. Talking in Happy's pauses (BARGE_IN): the server leaves a short pause after every sentence.
//    When the speaker has been quiet for ~240 ms (its echo has died away) and the mic still hears
//    a voice (above BARGE_FLOOR x the level that wakes Happy), Happy holds its speech for
//    PAUSE_HOLD_MS and listens with the speaker quiet. Still talking -> it stops and listens to
//    you; just a noise -> it goes on where it stopped.
// 3. Talking louder than Happy's echo (BARGE_IN): only works if the speaker is far from the mics.
//    The mic level is compared with how loud Happy played the last ~400 ms (the echo arrives a
//    little later than the sound is written, through the amp's buffer and the air). echoGain = how
//    loud the echo usually is for that, learned from the blocks that aren't your voice. Your voice
//    = more than BARGE_MARGIN x the expected echo.
bool playReply(size_t bytes) {
  int16_t frame[2 * 256];        // stereo out: same sample to left and right
  const int16_t* in = (const int16_t*)reply;
  size_t samples = bytes / 2;
  const int volume = (int)volumeNow;
  const int HIST = 25;           // ~400 ms of playback loudness, one value per 16 ms chunk
  const int PAUSE_HIST = 15;     // ~240 ms: this long quiet = Happy is in a pause
  float outHist[HIST] = {0};
  int histI = 0;
  uint32_t seen = micNow();      // the first mic block not checked yet
  const int bargeBlocks = max(1, BARGE_MS / BLOCK_MS);
  const int pauseStartBlocks = max(1, PAUSE_START_MS / BLOCK_MS);
  int run = 0, miss = 0;         // 3. voice above the echo
  uint32_t runStart = 0;
  int pauseVoice = 0;            // 2. voice blocks in a row heard in a pause
  uint32_t pauseStart = 0;
  int holdLeft = 0, holdBlocks = 0, holdVoice = 0;   // 2. holding the speech to listen
  bool holdArmed = true;         // false after a hold that was only a noise, until Happy speaks again
  bool interrupted = false, patted = false;
  int chunkNo = 0;
  unsigned long lastShow = 0;
  for (size_t done = 0; done < samples && !interrupted;) {
    bool holding = holdLeft > 0;
    size_t n = holding ? 256 : min((size_t)256, samples - done);
    int peak = 0;
    float sumSq = 0;
    if (holding) {
      memset(frame, 0, sizeof(frame));                // silence keeps the amp's timing
      holdLeft--;
    } else {
      for (size_t i = 0; i < n; i++) {
        int16_t s = (int32_t)in[done + i] * volume / 100;
        frame[2 * i] = frame[2 * i + 1] = s;
        peak = max(peak, abs((int)in[done + i]));
        sumSq += (float)s * s;
      }
      done += n;
    }
    outHist[histI] = sqrtf(sumSq / n);
    histI = (histI + 1) % HIST;
    // the server normalises speech to ~90% of full scale, so ~20000 is a fully open mouth
    float target = min(1.0f, peak / 20000.0f);
    mouthOpen = mouthOpen + (target - mouthOpen) * (target > mouthOpen ? 0.6f : 0.25f);
    amp.write((uint8_t*)frame, n * 4);

    if (USE_TOUCH && ++chunkNo % 3 == 0 && headPatted()) { interrupted = patted = true; break; }
    if (!BARGE_IN) continue;
    float out = 0, outRecent = 0;
    for (int i = 0; i < HIST; i++) {
      out = max(out, outHist[i]);
      if (i < PAUSE_HIST) outRecent = max(outRecent, outHist[(histI + HIST - 1 - i) % HIST]);
    }
    if (outRecent >= PAUSE_OUT_LEVEL) holdArmed = true;
    const float bargeFloor = levelStartAt() * BARGE_FLOOR;
    float level;
    while (micLevelAt(seen, level)) {
      // 3. louder than the echo
      float limit = max(bargeFloor, echoGain * out * BARGE_MARGIN);
      bool voice = level > limit;
      if (!voice && out > 300) {   // learn the echo (only while Happy is clearly playing something)
        float r = level / out;     // up quickly, down slowly: echoGain stays near the loud end of the echo
        echoGain += (r - echoGain) * (r > echoGain ? 0.05f : ECHO_LEARN_DOWN);
      }
      if (voice) {
        if (run == 0) runStart = seen;
        run++;
        miss = 0;
      } else if (run && ++miss > 3) {   // short dips (between syllables) don't end the run
        run = miss = 0;
      }
      // 2. a voice in Happy's pause: hold and listen
      bool loud = level > bargeFloor;
      if (holding) {
        holdBlocks++;
        if (loud) holdVoice++;
      } else if (holdArmed && outRecent < PAUSE_OUT_LEVEL) {
        if (loud) {
          if (pauseVoice++ == 0) pauseStart = seen;
          if (pauseVoice >= pauseStartBlocks) {
            holdLeft = PAUSE_HOLD_MS / BLOCK_MS;
            holdBlocks = holdVoice = 0;
            holding = true;
            if (SHOW_BARGE) Serial.printf("Voice in a pause (mic %.0f, needs %.0f) - holding to listen.\n", level, bargeFloor);
          }
        } else {
          pauseVoice = 0;
        }
      } else {
        pauseVoice = 0;
      }
      if (SHOW_BARGE && millis() - lastShow > 500) {
        Serial.printf("speaking: mic %5.0f   playing %5.0f   echo gain %.2f   needs %5.0f%s\n",
                      level, out, echoGain, outRecent < PAUSE_OUT_LEVEL ? bargeFloor : limit,
                      outRecent < PAUSE_OUT_LEVEL ? "   (pause)" : "");
        lastShow = millis();
      }
      seen++;
      if (run >= bargeBlocks) { interrupted = true; break; }
    }
    if (holding && holdLeft == 0) {   // the hold is over: was it you?
      if (holdBlocks && holdVoice >= holdBlocks * PAUSE_VOICE_SHARE) {
        interrupted = true;
        runStart = pauseStart;
      } else {
        if (SHOW_BARGE) Serial.printf("Only a noise (%d of %d blocks loud) - going on.\n", holdVoice, holdBlocks);
        holdArmed = false;
        pauseVoice = 0;
      }
    }
  }
  mouthOpen = 0;
  memset(frame, 0, sizeof(frame));                  // a little silence so the amp doesn't pop
  for (int i = 0; i < 8; i++) amp.write((uint8_t*)frame, sizeof(frame));
  if (interrupted) {
    Serial.println(patted ? "Head pat - listening." : "Interrupted - listening.");
    face = FACE_LISTEN;          // also stops the head moves (neckTask)
    if (patted) micSkipTo(micNow());   // listen to what comes after the pat
    else micSkipTo(runStart - 6);      // keep ~100 ms before your voice
    dirN = 0;
  } else {
    flushMic(ECHO_FLUSH_MS);
  }
  return interrupted;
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
    setProblem("Can't find the PC", buf, true);
  } else if (code == HTTPC_ERROR_CONNECTION_REFUSED) {       // -1: couldn't connect at all
    IPAddress ip;
    if (https && !WiFi.hostByName(host.c_str(), ip))
      setProblem("No internet, or", "server name unknown", true);
    else if (https)
      setProblem("Can't connect to", "the server (https)", true);
    else
      setProblem("PC doesn't answer:", "server off? firewall?", true);
  } else if (code == HTTPC_ERROR_READ_TIMEOUT) {             // -11
    setProblem("No answer in 60 s:", "PC busy or too slow", true);
  } else if (code == HTTPC_ERROR_SEND_HEADER_FAILED || code == HTTPC_ERROR_SEND_PAYLOAD_FAILED ||
             code == HTTPC_ERROR_NOT_CONNECTED || code == HTTPC_ERROR_CONNECTION_LOST ||
             code == HTTPC_ERROR_STREAM_WRITE) {
    setProblem("Connection lost:", "Wi-Fi signal weak?", true);
  } else if (code == 401 || code == 403) {
    setProblem("Server refused:", "wrong HAPPY_KEY", true);
  } else if (code == 502 || code == 503 || code == 504 || code == 530) {
    setProblem(https ? "Tunnel can't reach" : "Server can't answer", https ? "the PC: is it on?" : "(is it starting?)", true);
  } else if (code == 404) {
    setProblem("Wrong server path:", "url must end in /talk", true);
  } else if (code >= 500) {
    snprintf(buf, sizeof(buf), "error %d", code);
    setProblem("The server failed:", buf, true);
  } else {
    snprintf(buf, sizeof(buf), "%d", code);
    setProblem("Request failed, code", buf, true);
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
  if (strlen(HAPPY_KEY)) http.addHeader("X-Happy-Key", HAPPY_KEY);
#if defined(CF_ACCESS_ID) && defined(CF_ACCESS_SECRET)
  if (url.startsWith("https://")) {   // Cloudflare Access service token: checked before the PC sees anything
    http.addHeader("CF-Access-Client-Id", CF_ACCESS_ID);
    http.addHeader("CF-Access-Client-Secret", CF_ACCESS_SECRET);
  }
#endif
  http.addHeader("Content-Type", contentType);
  http.addHeader("X-Happy-Robot", ROBOT_NAME);              // which robot: its own personality and memory
  http.addHeader("X-Happy-Settings", settingsHeader());   // so the AI knows the current settings
}

// A request to the PC failed (code = HTTP status, negative = HTTPClient's own errors): says why on
// the Serial Monitor and under the face, shows the sad face for a moment.
void requestFailed(HTTPClient& http, int code, const String& url) {
  Serial.printf("HTTP error %d: %s (%s)\n", code, http.errorToString(code).c_str(), url.c_str());
  if (code == 401 || code == 403)
    Serial.println("Refused: HAPPY_KEY in secrets.h must match brain/happy_key.txt (or check the Cloudflare Access token)");
  else if (code == 502 || code == 530)
    Serial.println("Cloudflare can't reach the PC: is it on, with cloudflared and stt_server.py running?");
  // -1/-3 (can't connect / upload cut off) with a weak signal = Wi-Fi range, not the server
  if (!apMode) Serial.printf("Wi-Fi signal: %d dBm (below -75 is weak)\n", WiFi.RSSI());
  http.end();
  showRequestProblem(code, url);          // under the face until an answer comes through
  if (code < 0) serverIp = IPAddress();   // look the PC's name up again next time
  face = FACE_SAD;
  delay(1500);                 // show the sad face for a moment
  face = restingFace();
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

// ------------------------------------------------------------------ camera ("what do you see?")
// The OV2640/OV3660 on the Freenove ESP32-S3 CAM's ribbon socket (pins fixed by the board, same as
// firmware/tests/cam_snap). It's only on while taking a photo: turned on, its picture shown on the
// display for CAMERA_PREVIEW_MS (time to get into the picture, and for its exposure and white balance
// to settle), one 640x480 JPEG taken, turned off again (saves power and memory, and keeps its clock
// away from the mic).
// The camera's 6 MHz clock (XCLK) comes from LEDC timer 3 / channel 7: the servos' ledcAttach()
// takes the lowest free channels (0, 1, 2 on timers 0 and 1), so the two never share one.
const bool USE_CAMERA       = true;   // false = no camera connected ("what do you see" then says so)
const int  CAMERA_PREVIEW_MS = 3000;  // how long the display shows what the camera sees before the photo,
                                      // so you can get into the picture (also lets the exposure settle)
const bool PREVIEW_MIRROR = true;     // show the preview like a mirror (move left, it moves left);
                                      // the photo itself isn't mirrored
// Photos come out upside down (the camera is turned around in this robot's head)? Change
// CAMERA_UPSIDE_DOWN in that robot's secrets.h. This is the default for robots that don't set it.
#ifndef CAMERA_UPSIDE_DOWN
#define CAMERA_UPSIDE_DOWN false
#endif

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
  if (CAMERA_UPSIDE_DOWN) s->set_vflip(s, !s->status.vflip);
  else                    s->set_hmirror(s, !s->status.hmirror);
  return true;
}

// Shrinks a 640x480 camera JPEG into previewImg for the display: decoded at 1/4 size (160x120),
// then every 5th pixel left out (128x96). percent = how full the bar under it is.
void showPreview(const camera_fb_t* photo, int percent) {
  static uint16_t* small = nullptr;      // the 160x120 decoded frame (PSRAM, kept for the next time)
  const int SW = 160, SH = 120;
  if (!small) small = (uint16_t*)ps_malloc(SW * SH * sizeof(uint16_t));
  if (!previewImg) previewImg = (uint16_t*)ps_malloc(PREVIEW_W * PREVIEW_H * sizeof(uint16_t));
  if (!previewLock) previewLock = xSemaphoreCreateMutex();
  if (!small || !previewImg || !previewLock) return;
  esp_jpeg_image_cfg_t cfg = {};
  cfg.indata = photo->buf;
  cfg.indata_size = photo->len;
  cfg.outbuf = (uint8_t*)small;
  cfg.outbuf_size = SW * SH * sizeof(uint16_t);
  cfg.out_format = JPEG_IMAGE_FORMAT_RGB565;
  cfg.out_scale = JPEG_IMAGE_SCALE_1_4;
  cfg.flags.swap_color_bytes = 1;        // big-endian, the way the display takes it
  esp_jpeg_image_output_t out;
  if (esp_jpeg_decode(&cfg, &out) == ESP_OK && out.width == SW && out.height == SH) {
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
}

// With the camera already on: shows what it sees on the display for previewMs (with the bar of
// dashes growing to 100%), then takes one photo (nullptr = failed) and leaves it on the display.
// Give it back with esp_camera_fb_return().
camera_fb_t* snapPhoto(int previewMs) {
  previewPercent = 0;
  previewThinking = false;
  face = SHOW_FACE ? FACE_PREVIEW : FACE_LISTEN;
  unsigned long t0 = millis();
  for (unsigned long gone; (gone = millis() - t0) < (unsigned long)previewMs;) {
    camera_fb_t* fb = esp_camera_fb_get();
    if (!fb) break;
    if (SHOW_FACE) showPreview(fb, gone * 100 / previewMs);
    esp_camera_fb_return(fb);
  }
  camera_fb_t* fb = esp_camera_fb_get();
  if (!fb) {
    Serial.println("Camera: no frame");
    return nullptr;
  }
  if (SHOW_FACE) {
    showPreview(fb, 100);                // the photo itself, with the full bar
    delay(700);                          // long enough to see it
  }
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
  camera_fb_t* fb = esp_camera_fb_get();
  if (!fb) {
    Serial.println("Camera: no frame");
    return nullptr;
  }
  if (SHOW_FACE) {
    showPreview(fb, percent);            // stays up while the head turns to the next spot
    previewThinking = false;
    face = FACE_PREVIEW;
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

// No camera, or it failed: say so on the display. Always false (= Happy didn't answer).
bool cameraProblem(bool failed) {
  if (!failed) {
    Serial.println("No camera (USE_CAMERA = false)");
    setProblem("No camera:", "USE_CAMERA is false", true);
    face = restingFace();
    return false;
  }
  setProblem("Camera failed:", "see Serial Monitor", true);
  face = FACE_SAD;
  delay(1500);
  face = restingFace();
  return false;
}

// Sends photos to the PC's /see (the address of /talk with /see at the end), which answers like
// /talk does, and speaks the answer. One photo: body = the JPEG, photos = "". Several: body = the
// JPEGs one after the other, photos = where each was taken and how long it is ("left=31234,ahead=...").
// done() runs right after the upload (turns the camera off). Returns true if Happy answered.
bool sendToSee(const uint8_t* body, size_t bodyLen, const String& photos, void (*done)()) {
  if (SHOW_FACE) previewThinking = true;   // the (last) photo stays up while the PC looks at it
  else face = FACE_THINK;
  NetworkClientSecure tls;
  HTTPClient http;
  String url = serverUrl();
  if (url.endsWith("/talk")) url = url.substring(0, url.length() - 5) + "/see";
  beginRequest(tls, http, url, "image/jpeg");
  if (photos.length()) http.addHeader("X-Happy-Photos", photos);
  const char* keys[] = {"X-Happy-Reply", "X-Happy-Head"};
  http.collectHeaders(keys, 2);
  int code = http.POST((uint8_t*)body, bodyLen);
  done();
  if (code != 200) {
    requestFailed(http, code, url);
    return false;
  }
  clearProblem();
  Serial.printf("Happy: %s\n", urlDecode(http.header("X-Happy-Reply")).c_str());
  String head = http.header("X-Happy-Head");
  if (head.length()) Serial.printf("Head:  %s\n", head.c_str());
  int len = http.getSize();
  if (len <= 0) {
    Serial.println("(nothing to say)");
    http.end();
    face = restingFace();
    return false;
  }
  size_t got = downloadReply(http, len);
  http.end();
  Serial.printf("Speaking %.1f s...\n", got / 2.0f / SAMPLE_RATE);
  if (USE_SERVOS && ANIMATE_NECK && head.length()) queueHeadMoves(head);
  face = FACE_SPEAK;
  playReply(got);
  finishHeadMoves();
  face = restingFace();
  return true;
}

// Looking with the camera ("what do you see?" and "look around"): the head tilts up this much for
// the photos, then goes level again.
const float LOOK_UP = 20;        // degrees (20 is the most NECK_RANGE[1] and SERVO_MAX[1] allow; 0 = look level)

// Moves the head to pan (+ = Happy's left) and nod (+ = up), in degrees from home, and waits until
// it's there (at most 4 s). The head moves even though Happy isn't thinking or speaking, until
// neckLooking is false again.
void turnHeadTo(float pan, float nod) {
  lookPan = pan;
  lookNod = nod;
  neckLooking = true;
  delay(100);                    // a few neckTask frames, so neckArrived is about the new goal
  for (unsigned long t0 = millis(); !neckArrived && millis() - t0 < 4000;) delay(20);
}

// After "Let me look.": tilts the head up a bit (LOOK_UP), takes a photo and sends it to /see:
// Happy says what it sees.
// Returns true if it answered.
camera_fb_t* seeFb = nullptr;    // the photo being sent (given back once it's uploaded)
bool lookAndTell() {
  if (!USE_CAMERA) return cameraProblem(false);
  bool canTurn = USE_SERVOS && ANIMATE_NECK;
  face = FACE_LISTEN;            // eyes wide while looking (takePhoto then shows the camera's picture instead)
  previewAround = false;
  if (canTurn) turnHeadTo(facePan, LOOK_UP);   // there before the photo, so it isn't blurred
  Serial.println("Camera: on, taking a photo...");
  seeFb = takePhoto();
  if (!seeFb) {
    if (canTurn) turnHeadTo(facePan, 0);
    neckLooking = false;
    return cameraProblem(true);
  }
  lookNod = 0;                   // photo taken: level again, while the PC thinks
  Serial.printf("Camera: %ux%u photo, %u bytes, sending...\n", seeFb->width, seeFb->height, seeFb->len);
  return sendToSee(seeFb->buf, seeFb->len, "", [] {
    esp_camera_fb_return(seeFb);
    seeFb = nullptr;
    esp_camera_deinit();         // camera off until the next "what do you see?"
    Serial.println("Camera: off");
    neckLooking = false;         // back to moving only while thinking or speaking
  });
}

// "Happy, look around": the head turns left, straight ahead and right with the camera on, one
// photo at each, tilted up by LOOK_UP. The camera is in the head, so each photo shows that direction.
const float  LOOK_AROUND_PAN = 70;          // degrees to each side (at most NECK_RANGE[0]). The camera sees
                                            // ~73 degrees wide, so neighbouring photos overlap ~15%
const int    LOOK_AROUND_DROP_FIRST = 5;    // no preview or waiting before these photos, only frames thrown
const int    LOOK_AROUND_DROP = 2;          // away: 1st photo = the exposure settles after turning the camera
                                            // on, the others = frames from before the head stopped
const size_t LOOK_AROUND_MAX = 600 * 1024;  // room for the three JPEGs (PSRAM; ~30-80 KB each)
uint8_t* aroundBuf = nullptr;

// After "Let me look around.": takes the photos, turns back and sends them all to /see: Happy says
// where it is. Without servos it takes one photo straight ahead. Returns true if it answered.
bool lookAround() {
  if (!USE_CAMERA) return cameraProblem(false);
  bool canTurn = USE_SERVOS && ANIMATE_NECK;
  if (!aroundBuf) aroundBuf = (uint8_t*)ps_malloc(LOOK_AROUND_MAX);
  if (!aroundBuf) {
    Serial.println("Look around: no memory for the photos");
    return cameraProblem(true);
  }
  face = FACE_LISTEN;
  previewAround = true;
  Serial.println("Camera: on, looking around...");
  if (!cameraOn()) {
    previewAround = false;
    return cameraProblem(true);
  }
  float pan = fminf(LOOK_AROUND_PAN, NECK_RANGE[0]);
  struct Spot { const char* name; float pan; };
  const Spot spots[] = {{"left", pan}, {"ahead", 0}, {"right", -pan}};
  int count = canTurn ? 3 : 1;
  size_t used = 0;
  String photos;                 // "left=31234,ahead=29876,right=33012"
  for (int i = 0; i < count; i++) {
    const Spot& s = canTurn ? spots[i] : spots[1];
    if (canTurn) turnHeadTo(s.pan, LOOK_UP);
    camera_fb_t* fb = snapNow(i == 0 ? LOOK_AROUND_DROP_FIRST : LOOK_AROUND_DROP, (i + 1) * 100 / count);
    if (!fb) break;
    if (used + fb->len <= LOOK_AROUND_MAX) {
      memcpy(aroundBuf + used, fb->buf, fb->len);
      used += fb->len;
      if (photos.length()) photos += ",";
      photos += String(s.name) + "=" + String((unsigned)fb->len);
      Serial.printf("Camera: %s, %u bytes\n", s.name, fb->len);
    } else {
      Serial.printf("Camera: %s photo too big (%u bytes), left out\n", s.name, fb->len);
    }
    esp_camera_fb_return(fb);
  }
  lookPan = facePan;             // turn back to where it was looking, and level, while the PC thinks
  lookNod = 0;
  if (!used) {
    esp_camera_deinit();
    if (canTurn) turnHeadTo(facePan, 0);
    neckLooking = false;
    previewAround = false;
    return cameraProblem(true);
  }
  Serial.printf("Camera: sending %s...\n", photos.c_str());
  bool answered = sendToSee(aroundBuf, used, photos, [] {
    esp_camera_deinit();         // camera off until the next look
    Serial.println("Camera: off");
    neckLooking = false;         // back to moving only while thinking or speaking
  });
  previewAround = false;
  return answered;
}

// Sends the recording. needName = the server should only answer if it hears "Happy".
// Returns true if Happy answered.
bool talkToHappyLocked(size_t samples, bool needName);
bool talkToHappy(size_t samples, bool needName) {
  xSemaphoreTake(wifiLock, portMAX_DELAY);   // waits if a roam is in progress
  bool answered = talkToHappyLocked(samples, needName);
  xSemaphoreGive(wifiLock);
  return answered;
}

bool talkToHappyLocked(size_t samples, bool needName) {
  connectWifi();
  if (apMode && apClientIp == 0) {
    Serial.printf("No computer has joined \"%s\" yet - nobody to send this to.\n", AP_SSID);
    face = FACE_SAD;
    delay(1500);
    face = restingFace();
    return false;
  }
  // remember where the voice came from now: thinking can take longer than GAZE_HOLD_MS
  // and start turning toward it right away, while Happy thinks (neckTask glides there)
  bool heardSide = LOOK_AT_SOUND && (long)(gazeUntil - millis()) > 0;
  float voicePan = constrain(gazeAngle, -NECK_RANGE[0], NECK_RANGE[0]);
  bool turnToVoice = USE_SERVOS && ANIMATE_NECK && TURN_TO_SOUND && heardSide;
  // Waiting for "Happy": turn only once the PC says the words were for Happy, so room sounds
  // that start a recording don't make the head turn there and back. A follow-up is always
  // answered: turn right away, while Happy thinks.
  if (turnToVoice && !needName) {
    facePan = voicePan;
    Serial.printf("Turning to the voice: %+.0f deg\n", facePan);
  }
  face = FACE_THINK;
  NetworkClientSecure tls;       // only for https:// (the Cloudflare Tunnel); declared first, so it outlives http
  HTTPClient http;
  String url = serverUrl();
  beginRequest(tls, http, url, "application/octet-stream");
  http.addHeader("X-Happy-Wake", needName ? "1" : "0");
  // the room noise goes just in front of the recording (pcm has room for it there)
  size_t noiseN = noiseClipFilled;
  int16_t* body = pcm - noiseN;
  for (size_t i = 0; i < noiseN; i++)    // oldest first
    body[i] = noiseClip[(noiseClipHead + NOISE_CLIP - noiseN + i) % NOISE_CLIP];
  http.addHeader("X-Happy-Noise", String(noiseN));   // samples of room noise before the speech
  const char* keys[] = {"X-Happy-Text", "X-Happy-Reply", "X-Happy-Ignored", "X-Happy-Head", "X-Happy-Set", "X-Happy-Show"};
  http.collectHeaders(keys, 6);

  int code = http.POST((uint8_t*)body, (noiseN + samples) * sizeof(int16_t));
  if (code != 200) {
    requestFailed(http, code, url);
    return false;
  }
  clearProblem();                // the PC answered: any old problem is gone
  String heard = urlDecode(http.header("X-Happy-Text"));
  Serial.printf("You:   %s\n", heard.c_str());
  bool ignored = http.header("X-Happy-Ignored") == "1";
  if (heard.length()) addHeard(heard, !ignored);   // "show what you hear": yellow = a prompt
  if (ignored) {
    Serial.println("(not talking to Happy - say \"Happy\" to wake it)");
    http.end();
    face = restingFace();        // it wasn't for Happy: the head never turned
    return false;
  }
  if (turnToVoice && needName) {
    facePan = voicePan;
    Serial.printf("Turning to the voice: %+.0f deg\n", facePan);
  }
  // Happy heard words meant for it: hide the settings list now, before the answer downloads and plays
  if (http.header("X-Happy-Text").length()) settingsShown = false;
  Serial.printf("Happy: %s\n", urlDecode(http.header("X-Happy-Reply")).c_str());
  String head = http.header("X-Happy-Head");
  if (head.length()) Serial.printf("Head:  %s\n", head.c_str());
  String set = http.header("X-Happy-Set");
  if (set.length()) applySettings(set);   // before playing, so "is this quieter?" already is
  // "Happy, show settings": after the answer, the display lists the settings instead of the face
  String show = http.header("X-Happy-Show");
  bool showSettings = show == "settings";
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
    if (showSettings) settingsShown = true;
    face = restingFace();
    return showSettings;
  }
  size_t got = downloadReply(http, len);
  http.end();
  // Talking while Happy was thinking: let them finish first (the mic buffer has it all), then
  // answer, and send what they said next (loop). The PC already got the recording, so pcm is free.
  if (LISTEN_WHILE_THINKING && speechInBuffer()) {
    Serial.println("You're talking - Happy waits until you're done.");
    pendingSamples = listenForSpeech(micBuffered() + 10);
    if (pendingSamples) Serial.printf("Heard %.1f s while thinking, sending it after the answer.\n",
                                      pendingSamples / (float)SAMPLE_RATE);
  }
  Serial.printf("Speaking %.1f s...\n", got / 2.0f / SAMPLE_RATE);
  if (USE_SERVOS && ANIMATE_NECK && head.length()) queueHeadMoves(head);   // turn while speaking
  face = FACE_SPEAK;
  bool interrupted = playReply(got);
  finishHeadMoves();
  settingsShown = showSettings;  // any other answer brings the face back
  face = restingFace();
  if (interrupted) return true;  // you're talking: listen to you instead of looking
  if (look) lookAndTell();
  if (around) lookAround();
  return true;
}

void setup() {
  Serial.begin(115200);
  delay(500);
  esp_reset_reason_t why = esp_reset_reason();
  if (why == ESP_RST_BROWNOUT) Serial.println("Started after a BROWN-OUT: the servos or the speaker pulled the power down!");
  loadSettings();                // before the tasks start: they use the settings
  if (USE_SERVOS) servosToMiddle();
  else            pinMode(PIN_TALK, INPUT_PULLUP);
  if (USE_SERVOS && ANIMATE_NECK) xTaskCreatePinnedToCore(neckTask, "neck", 4096, nullptr, 2, nullptr, 0);
  if (SHOW_FACE) xTaskCreatePinnedToCore(faceTask, "face", 4096, nullptr, 1, nullptr, 0);

  pcm = (int16_t*)ps_malloc((NOISE_CLIP + MAX_SAMPLES) * sizeof(int16_t));
  if (pcm) pcm += NOISE_CLIP;    // the noise clip is copied in front of the recording when sending
  reply = (uint8_t*)ps_malloc(MAX_REPLY_BYTES);
  micRing = (MicBlock*)ps_malloc(MIC_RING_BLOCKS * sizeof(MicBlock));
  if (!pcm || !reply || !micRing) { Serial.println("No PSRAM! Set Tools > PSRAM > OPI PSRAM."); while (true) delay(1000); }

  i2s.setPins(PIN_SCK, PIN_WS, -1, PIN_SD);
  if (!i2s.begin(I2S_MODE_STD, SAMPLE_RATE, I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO)) {
    Serial.println("Mic I2S init failed"); while (true) delay(1000);
  }
  touchInit();                   // before the mic task: nobody touching the pad yet
  micReady = xSemaphoreCreateBinary();
  // same core as loop(), higher priority: it only wakes for a moment every 16 ms when a block is in
  xTaskCreatePinnedToCore(micTask, "mic", 4096, nullptr, 3, nullptr, 1);
  amp.setPins(PIN_AMP_BCLK, PIN_AMP_LRC, PIN_AMP_DIN);
  if (!amp.begin(I2S_MODE_STD, SAMPLE_RATE, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO)) {
    Serial.println("Amp I2S init failed"); while (true) delay(1000);
  }

  wifiLock = xSemaphoreCreateMutex();
  connectWifi();
  xTaskCreatePinnedToCore(wifiTask, "wifi", 4096, nullptr, 1, nullptr, 0);
  flushMic(ECHO_FLUSH_MS);       // drop what the mics picked up during start-up (servos, the mics settling)

  Serial.printf("Robot: %s (the PC answers with this robot's personality and memory)\n", ROBOT_NAME);
  if (USE_SERVOS) Serial.printf("Ready. Say \"%s, ...\" (BOOT push-to-talk is off: servo 3 uses GPIO 0).\n", ROBOT_NAME);
  else if (HANDS_FREE) Serial.printf("Ready. Say \"%s, ...\" (or hold BOOT, talk, release).\n", ROBOT_NAME);
  else            Serial.println("Ready. Hold BOOT, talk, release.");
}

void loop() {
  size_t n = 0;
  bool needName = false;

  if (pendingSamples) {                // said while Happy was thinking: a follow-up, no name needed
    n = pendingSamples;
    pendingSamples = 0;
  } else if (talkPressed()) {          // push-to-talk: no name needed
    Serial.println("Listening...");
    n = recordWhileHeld();
    while (talkPressed()) delay(10);   // wait for release
    if (n < SAMPLE_RATE / 4) { Serial.println("Too short, ignored."); face = restingFace(); return; }
  } else if (HANDS_FREE) {
    n = listenForSpeech();
    if (n == 0) return;
    bool followUp = lastAnswerAt != 0 && speechStartAt - lastAnswerAt < (unsigned long)(followUpNow * 1000);
    needName = !followUp;
  } else {
    delay(10);
    return;
  }

  Serial.printf("Recorded %.1f s, sending...\n", n / (float)SAMPLE_RATE);
  if (talkToHappy(n, needName)) lastAnswerAt = millis();
  // No flushMic here: what you said while Happy was thinking is still in the mic buffer, and
  // playReply already dropped Happy's own echo (or kept your voice if you interrupted it).
}
