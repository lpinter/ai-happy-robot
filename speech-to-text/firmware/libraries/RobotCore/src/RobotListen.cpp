// Recording what you say: hands-free (listenForSpeech) or push-to-talk (recordWhileHeld).
#include "RobotInternal.h"

const size_t PREROLL  = (size_t)SAMPLE_RATE * PREROLL_MS / 1000;
int16_t* pcm = nullptr;          // recording buffer in PSRAM, with room for the noise clip in front
int16_t preroll[PREROLL];        // ring buffer: the last PREROLL_MS while waiting for speech
unsigned long speechStartAt = 0; // when the current recording started

size_t recordWhileHeld() {
  size_t n = 0;
  float level;
  robotState = STATE_LISTEN;
  flushMic(100);                 // let the mic settle
  const size_t limit = (size_t)SAMPLE_RATE * maxSecondsNow();
  while (robotBody->talkPressed() && n < limit) {
    size_t got = readBlock(block, level);
    trackSound(block, got, level > wakeLevelNow);
    for (size_t i = 0; i < got && n < limit; i++) pcm[n++] = block[i];
  }
  return n;
}

// Waits until someone speaks, then records until they stop.
// Returns the number of samples, or 0 if it was only a short noise or push-to-talk was pressed.
// maxWaitBlocks >= 0: give up (return 0) if nobody has started talking after that many blocks.
size_t listenForSpeech(int maxWaitBlocks) {
  const int startBlocks = START_MS / BLOCK_MS;
  const int silenceBlocks = (int)(pauseNow * 1000) / BLOCK_MS;
  size_t head = 0, filled = 0;   // preroll ring buffer
  int loud = 0;
  float level, threshold = wakeLevelNow;
  unsigned long lastShow = 0;

  // 1. wait for a few loud blocks in a row, measuring the room's base noise all the while
  while (true) {
    if (robotBody->talkPressed()) return 0;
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
  robotState = STATE_LISTEN;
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
  const bool follow = robotConfig.twoMics && (noisyRoom ? FOLLOW_SPEAKER_NOISY : FOLLOW_SPEAKER_QUIET);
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
  if (speakerKnown) {                   // the robot turns toward the speaker, not the last voice it heard
    gazeAngle = fabsf(speakerAngle) < DEAD_ZONE_DEG ? 0 : speakerAngle;
    gazeUntil = millis() + GAZE_HOLD_MS;
  } else if (gazeAt != 0 && (long)(gazeAt - (speechStartAt - START_MS - 200)) >= 0) {
    // heard where you are during this recording: still know it now. The silence that ends a recording
    // (the setting "pause") plus a quiet end of your sentence can be longer than GAZE_HOLD_MS.
    gazeUntil = millis() + GAZE_HOLD_MS;
  }
  if (quiet >= silenceBlocks) Serial.printf("Silence after %.1f s - sending.\n", (millis() - speechStartAt) / 1000.0f);
  else Serial.printf("Hit the %d s limit - sending.\n", maxSeconds);
  if (voiced * BLOCK_MS < MIN_SPEECH_MS) {
    Serial.println("Just a noise, ignored.");
    robotState = STATE_IDLE;
    return 0;
  }
  // cut the trailing silence down to ~300 ms (less for Whisper to imagine words in)
  size_t extra = quiet > 20 ? (size_t)(quiet - 20) * BLOCK : 0;
  if (extra < n) n -= extra;
  return n;
}
