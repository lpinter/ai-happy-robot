// Sound direction (2 mics). Method from github.com/entron/esp32_sound_direction (MIT).
// Wiring: a second INMP441 next to the first one, on the same SCK (GPIO 42), WS (GPIO 41) and
// SD (GPIO 1) wires, with VDD -> 3V3, GND -> GND and L/R -> 3V3 (the first mic has L/R -> GND).
// Mount the L/R -> GND mic on the robot's LEFT side and the L/R -> 3V3 mic on its RIGHT side
// (seen from the robot), micDistanceM apart, both facing forward.
// A sound from the left reaches the left mic a little earlier (at most ~0.4 ms). Comparing the two
// mics at every possible delay (cross-correlation) finds that delay, and the delay gives the angle.
// It can't tell front from back, and it only looks left/right (2 mics = one axis).
#include "RobotInternal.h"

const int MAX_LAG_LIMIT = 32;          // room for mics up to ~0.65 m apart

// Angles are measured from the head's home position, so they stay right even after the head has
// turned: + = the robot's left, - = its right (degrees).
volatile float gazeAngle = 0;          // where the last sound came from
volatile unsigned long gazeUntil = 0;  // millis() until which the eyes look at gazeAngle
unsigned long gazeAt = 0;              // when gazeAngle was measured (0 = never)
int16_t dirL[DIR_WINDOW], dirR[DIR_WINDOW];   // loud sound collected from both mics
size_t dirN = 0;
int dirCount = 0;                      // how many directions have been measured so far
float dirLast = NAN;                   // the latest one, in degrees from home (NAN = unsure)
unsigned long dirAt = 0;               // when it was measured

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
  static const int MAX_LAG =             // delays checked, in samples
      min((int)(robotConfig.micDistanceM * SAMPLE_RATE / SOUND_SPEED) + 1, MAX_LAG_LIMIT);
  float c[2 * MAX_LAG_LIMIT + 1];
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
  float s = delay / SAMPLE_RATE * SOUND_SPEED / robotConfig.micDistanceM;   // = sin(angle)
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
  if (robotConfig.micsSwapped) a = -a;               // mics swapped: the measured side is the wrong way round
  dirLast = a + (robotConfig.micsOnHead ? robotBody->headPan() : 0);     // for listenForSpeech: who is talking?
  if (fabsf(a) < DEAD_ZONE_DEG) a = 0;
  gazeAngle = a + (robotConfig.micsOnHead ? robotBody->headPan() : 0);   // from the head's angle to the home angle
  gazeAt = millis();
  gazeUntil = gazeAt + GAZE_HOLD_MS;
}

// Feed every mic block here. `mic` is the block from MIC_SLOT, otherMic holds the second mic.
// Only loud blocks in a row are measured; a quiet block ends the measurement.
void trackSound(const int16_t* mic, size_t got, bool loud) {
  if (!robotConfig.twoMics) return;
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
