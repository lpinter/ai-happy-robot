// Speaking, and noticing when you interrupt.
//
// Fluid conversation: micTask reads the mic all the time into a ring buffer, also while the robot thinks
// and speaks. Talking while it thinks: the robot lets you finish, answers, then answers what you said
// (LISTEN_WHILE_THINKING). Talking while it speaks: it stops and listens to you (BARGE_IN).
//
#include "RobotInternal.h"

static I2SClass amp;                    // speaker
uint8_t* reply = nullptr;        // the robot's answer (16 kHz, 16-bit mono) in PSRAM
float echoGain = ECHO_GAIN_START; // the robot's echo at the mic / its playback loudness (learned in playReply)

void ampBegin() {
  amp.setPins(robotConfig.pinAmpBclk, robotConfig.pinAmpLrc, robotConfig.pinAmpDin);
  if (!amp.begin(I2S_MODE_STD, SAMPLE_RATE, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO)) {
    Serial.println("Amp I2S init failed"); while (true) delay(1000);
  }
}

// After the robot stopped for a sound that started at mic block `from`: is it a voice? Looks at the
// CONFIRM_MS from there (waiting for it to arrive) without taking it out of the buffer. A voice = at
// least MIN_SPEECH_MS of it above the level that ends a recording, as listenForSpeech counts it;
// shorter is a noise listenForSpeech would ignore anyway.
static bool voiceFollows(uint32_t from) {
  const int need = max(1, MIN_SPEECH_MS / BLOCK_MS);
  const uint32_t end = from + CONFIRM_MS / BLOCK_MS;
  const float endLevel = levelEndAt();
  int voiced = 0;
  float level, smooth = 0;
  for (uint32_t i = from; (int32_t)(end - i) > 0; i++) {
    while ((int32_t)(micNow() - i) <= 0) delay(2);   // not recorded yet
    if (!micLevelAt(i, level)) continue;             // no longer in the buffer
    smooth += (level - smooth) * 0.5f;               // ~30 ms smoothing, like listenForSpeech
    if (smooth > endLevel && ++voiced >= need) return true;
  }
  if (SHOW_BARGE) Serial.printf("Only %d ms of voice in %d ms.\n", voiced * BLOCK_MS, CONFIRM_MS);
  return false;
}

// Plays the answer in `reply`. Returns true if you interrupted it: then the buffer starts just
// before your voice (or at the touch), for listenForSpeech. An interruption with too little voice
// after it was only a noise: the robot goes on speaking. Otherwise everything heard while the robot
// spoke (its own echo) is thrown away, and ECHO_FLUSH_MS more.
//
// Three ways to interrupt:
// 1. A touch (RobotBody::stopTouched, e.g. a head pat): stops the robot at once.
// 2. Talking in the robot's pauses (BARGE_IN): the server leaves a short pause after every sentence.
//    When the speaker has been quiet for ~240 ms (its echo has died away) and the mic still hears
//    a voice (above BARGE_FLOOR x the level that wakes the robot), the robot holds its speech for
//    PAUSE_HOLD_MS and listens with the speaker quiet. Still talking -> it stops and listens to
//    you; just a noise -> it goes on where it stopped.
// 3. Talking louder than the robot's echo (BARGE_IN): only works if the speaker is far from the mics.
//    The mic level is compared with how loud the robot played the last ~400 ms (the echo arrives a
//    little later than the sound is written, through the amp's buffer and the air). echoGain = how
//    loud the echo usually is for that, learned from the blocks that aren't your voice. Your voice
//    = more than robotConfig.bargeMargin x the expected echo.
bool playReply(size_t bytes) {
  int16_t frame[2 * 256];        // stereo out: same sample to left and right
  const int16_t* in = (const int16_t*)reply;
  size_t samples = bytes / 2;
  const int volume = (int)volumeNow;
  const int HIST = 25;           // ~400 ms of playback loudness, one value per 16 ms chunk
  const int PAUSE_HIST = 15;     // ~240 ms: this long quiet = the robot is in a pause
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
  bool holdArmed = true;         // false after a hold that was only a noise, until the robot speaks again
  bool interrupted = false, touched = false;
  int chunkNo = 0;
  unsigned long lastShow = 0;
  size_t done = 0;
  while (true) {                 // once per stretch of speech: it goes on after an interruption that was only a noise
  for (; done < samples && !interrupted;) {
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

    if (++chunkNo % 3 == 0 && robotBody->stopTouched()) { interrupted = touched = true; break; }
    if (!BARGE_IN) continue;
    float out = 0, outRecent = 0;
    for (int i = 0; i < HIST; i++) {
      out = max(out, outHist[i]);
      if (i < PAUSE_HIST) outRecent = max(outRecent, outHist[(histI + HIST - 1 - i) % HIST]);
    }
    if (outRecent >= PAUSE_OUT_LEVEL) holdArmed = true;
    const float bargeFloor = levelStartAt() * BARGE_FLOOR;
    // the motors are on a big move: the mics hear their whine (in a quiet room several times the level
    // that wakes the robot), so nothing heard now is a voice, nor its echo; a touch still stops it
    const bool motors = robotBody->motorsBusy();
    float level;
    while (micLevelAt(seen, level)) {
      // 3. louder than the echo
      float limit = max(bargeFloor, echoGain * out * robotConfig.bargeMargin);
      bool voice = !motors && level > limit;
      if (!motors && !voice && out > 300) {   // learn the echo (only while the robot is clearly playing something)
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
      // 2. a voice in the robot's pause: hold and listen
      bool loud = !motors && level > bargeFloor;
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
        Serial.printf("speaking: mic %5.0f   playing %5.0f   echo gain %.2f   needs %5.0f%s%s\n",
                      level, out, echoGain, outRecent < PAUSE_OUT_LEVEL ? bargeFloor : limit,
                      outRecent < PAUSE_OUT_LEVEL ? "   (pause)" : "", motors ? "   (motors: not listening)" : "");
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
  if (!interrupted) {
    flushMic(ECHO_FLUSH_MS);
    return false;
  }
  Serial.println(touched ? "Touched - listening." : "Interrupted - listening.");
  robotState = STATE_LISTEN;          // also stops the robot's movements
  dirN = 0;
  if (touched) {                      // listen to what comes after the touch
    micSkipTo(micNow());
    return true;
  }
  // Was it really a voice? If it was only a noise (a servo settling, the room's echo), go on speaking
  // where the robot stopped, instead of dropping the rest of the answer.
  if (voiceFollows(runStart)) {
    micSkipTo(runStart - 6);          // keep ~100 ms before your voice, for listenForSpeech
    return true;
  }
  Serial.println("Only a noise - going on.");
  robotState = STATE_SPEAK;
  interrupted = false;
  run = miss = pauseVoice = holdLeft = 0;
  holdArmed = false;                  // not again in this pause
  for (int i = 0; i < HIST; i++) outHist[i] = 0;
  seen = micNow();
  }
}
