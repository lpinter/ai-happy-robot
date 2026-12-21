// The microphones: read all the time into a ring buffer, and how loud the room is.
//
// Noise handling: while waiting for "Happy", the ESP32 keeps measuring the room's base noise
// (the typical level of the quiet moments, see learnNoise). A recording starts above
// NOISE_FACTOR x that level and ends when your voice sinks back down to END_FACTOR x that level.
// It also keeps NOISE_CLIP_MS of pure room noise and sends it in front of every recording
// (header X-Robot-Noise); the PC uses it to filter that noise out before Whisper listens.
// In a noisy room the two mics also tell who is talking: only sound from the direction of the
// person who said "Happy" keeps the recording going, so other people talking don't (FOLLOW_SPEAKER_*).
//
#include "RobotInternal.h"
#include <algorithm>

const int    NOISE_BLOCKS = NOISE_WINDOW_MS / BLOCK_MS;

static I2SClass i2s;                    // microphone
int16_t block[BLOCK];            // one mic read
int16_t otherMic[BLOCK];         // the same read from the second mic (the slot that isn't MIC_SLOT)
// The mic ring buffer (see micTask): micTask adds blocks at micHead, readBlock takes them at micTail.
// Both only ever count up; block i is in slot i % MIC_RING_BLOCKS.
struct MicBlock { int16_t a[BLOCK], b[BLOCK]; float level; uint16_t n; };   // a = MIC_SLOT, b = the other mic
const uint32_t MIC_RING_BLOCKS = (uint32_t)MIC_RING_SECONDS * 1000 / BLOCK_MS;
MicBlock* micRing = nullptr;     // in PSRAM
volatile uint32_t micHead = 0, micTail = 0;
portMUX_TYPE micMux = portMUX_INITIALIZER_UNLOCKED;
SemaphoreHandle_t micReady;      // given after every new block
float noise = 100;               // the room's base noise level (a guess until measured, see micAlloc)
float noisePeak = 100;           // how loud the noise's own loud moments get (NOISE_PEAK_PERCENTILE)
float noiseLevels[NOISE_BLOCKS]; // the levels of the last NOISE_WINDOW_MS of waiting (ring buffer)
int noiseLevelHead = 0, noiseLevelCount = 0;
int16_t noiseClip[NOISE_CLIP + 1];   // ring buffer: the latest pure room noise (no speech)
size_t noiseClipHead = 0, noiseClipFilled = 0;

// The buffer (PSRAM), and the first guess of the base noise. False = no PSRAM.
bool micAlloc() {
  noise = noisePeak = robotConfig.minLevel / NOISE_FACTOR;
  micRing = (MicBlock*)ps_malloc(MIC_RING_BLOCKS * sizeof(MicBlock));
  return micRing != nullptr;
}

// What listenForSpeech does with a sound this loud: the levels where yellow and green start.
float levelEndAt()   { return max((float)END_MIN_LEVEL, noise * END_FACTOR); }
float levelStartAt() { return max((float)wakeLevelNow, noise * NOISE_FACTOR); }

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
  robotBody->micLevel(m.level);  // for a robot that shows it
}

// Reads the mic all the time, also while the robot thinks and speaks, into the ring buffer. When the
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

// Measures the room's base noise from the mic level while the robot waits: the level that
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

// Throw away `ms` of mic input (stale audio and the robot's own echo).
// Everything already in the buffer goes, and then the next `ms` as it arrives.
void flushMic(int ms) {
  float level;
  micSkipTo(micNow());
  for (int t = 0; t < ms; t += BLOCK_MS) readBlock(block, level);
  dirN = 0;                      // don't glue old sound to the next measurement
}

// Starts the mics' I2S input and the task that reads it.
void micBegin() {
  i2s.setPins(robotConfig.pinMicSck, robotConfig.pinMicWs, -1, robotConfig.pinMicSd);
  if (!i2s.begin(I2S_MODE_STD, SAMPLE_RATE, I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO)) {
    Serial.println("Mic I2S init failed"); while (true) delay(1000);
  }
  micReady = xSemaphoreCreateBinary();
  // same core as loop(), higher priority: it only wakes for a moment every 16 ms when a block is in
  xTaskCreatePinnedToCore(micTask, "mic", 4096, nullptr, 3, nullptr, 1);
}
