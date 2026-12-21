// Start-up and the main loop.
#include "RobotInternal.h"
#include <WiFi.h>
#include <esp_system.h>

RobotConfig robotConfig;
RobotBody* robotBody = nullptr;
volatile RobotState robotState = STATE_SLEEP;   // set by the main loop, followed by the robot's own tasks
volatile float mouthOpen = 0;    // 0..1, how loud the robot is speaking right now
unsigned long lastAnswerAt = 0;  // when the robot last finished speaking (0 = never)

// "happy" -> "Happy"
const char* robotTitle() {
  static char title[33] = "";
  if (!title[0]) {
    snprintf(title, sizeof(title), "%s", robotConfig.name);
    title[0] = toupper(title[0]);
  }
  return title;
}

void robotSetup(const RobotConfig& config, RobotBody& body) {
  robotConfig = config;
  robotBody = &body;
  Serial.begin(115200);
  delay(500);
  esp_reset_reason_t why = esp_reset_reason();
  if (why == ESP_RST_BROWNOUT) Serial.println("Started after a BROWN-OUT: the motors or the speaker pulled the power down!");
  loadSettings();                // before the tasks start: they use the settings
  robotBody->begin();            // this robot's own hardware

  pcm = (int16_t*)ps_malloc((NOISE_CLIP + MAX_SAMPLES) * sizeof(int16_t));
  if (pcm) pcm += NOISE_CLIP;    // the noise clip is copied in front of the recording when sending
  reply = (uint8_t*)ps_malloc(MAX_REPLY_BYTES);
  if (!pcm || !reply || !micAlloc()) { Serial.println("No PSRAM! Set Tools > PSRAM > OPI PSRAM."); while (true) delay(1000); }

  micBegin();
  ampBegin();

  wifiLock = xSemaphoreCreateMutex();
  connectWifi();
  xTaskCreatePinnedToCore(wifiTask, "wifi", 4096, nullptr, 1, nullptr, 0);
  flushMic(ECHO_FLUSH_MS);       // drop what the mics picked up during start-up (servos, the mics settling)

  Serial.printf("Robot: %s (the PC answers with this robot's personality and memory)\n", robotConfig.name);
  if (HANDS_FREE) Serial.printf("Ready. Say \"%s, ...\"%s.\n", robotConfig.name, robotBody->readyHint());
  else            Serial.printf("Ready%s.\n", robotBody->readyHint());
}

void robotLoop() {
  size_t n = 0;
  bool needName = false;

  if (pendingSamples) {                // said while the robot was thinking: a follow-up, no name needed
    n = pendingSamples;
    pendingSamples = 0;
  } else if (robotBody->talkPressed()) {          // push-to-talk: no name needed
    Serial.println("Listening...");
    n = recordWhileHeld();
    while (robotBody->talkPressed()) delay(10);   // wait for release
    if (n < SAMPLE_RATE / 4) { Serial.println("Too short, ignored."); robotState = STATE_IDLE; return; }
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
  if (talkToRobot(n, needName)) lastAnswerAt = millis();
  // No flushMic here: what you said while the robot was thinking is still in the mic buffer, and
  // playReply already dropped the robot's own echo (or kept your voice if you interrupted it).
}
