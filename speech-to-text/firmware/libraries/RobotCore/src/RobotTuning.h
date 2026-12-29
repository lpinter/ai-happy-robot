// How the robots listen, interrupt, look and roam: the same for every robot. What differs per robot
// (pins, microphones, volume...) is in RobotConfig.h and in the robot's own sketch.
#pragma once
#include <Arduino.h>

const unsigned long ROUTER_WAIT_MS = 15000;   // how long to try each network before the next one (and in
                                              // the end the robot's own network)

// Roaming (mesh Wi-Fi such as Deco): the ESP32 stays on the access point it joined, even when
// the robot is carried next to another one. So the robot looks for the strongest access point with the
// same network name every ROAM_SCAN_MS, and right away when the signal turns weak, and moves to it.
const unsigned long ROAM_POLL_MS   = 1000;    // how often to read the signal strength
const unsigned long ROAM_SCAN_MS   = 30000;   // look for a stronger access point this often, whatever the signal
const int ROAM_WEAK_READINGS       = 3;       // this many weak readings in a row (~3 s) start a scan now...
const unsigned long ROAM_WEAK_RETRY_MS = 10000; // ...but at most this often, when no stronger one is around
const int ROAM_WEAK_DBM   = -70;              // below this the signal counts as weak
const int ROAM_BETTER_DB  = 8;                // only switch to an access point at least this much stronger
                                              // (so the robot doesn't hop between two about equal ones)

const int SAMPLE_RATE = 16000;
// Safety caps only: normally a recording ends at the first SILENCE_MS pause. In a quiet room the
// end of your speech is easy to hear, so longer questions are allowed; in a noisy room the noise
// could keep a recording going, so it's cut off sooner.
const int MAX_SECONDS_QUIET = 20;   // longest recording when the room is quiet
const int MAX_SECONDS_NOISY = 10;   // longest recording when the room is noisy
const int QUIET_ROOM_NOISE  = 100;  // quiet room = base noise below this (SHOW_LEVELS prints it as "noise")
const int MIC_SLOT    = 0;       // L/R tied to GND -> left slot (0). If text is always empty and peak ~0, try 1.
const int GAIN_SHIFT  = 14;      // 32-bit sample >> 16 = plain 16-bit; >> 14 adds ~12 dB (INMP441 is quiet)
const float MIC_LOWCUT_HZ = 100; // removes everything below this from both mics (slow drift, rumble), before the level is measured
const int MAX_REPLY_SECONDS = 30;

// Hands-free listening. Set SHOW_LEVELS = true to see the mic level and pick the robot's MIN_LEVEL.
const bool  HANDS_FREE    = true;   // false = BOOT button only, like before
const bool  SHOW_LEVELS   = false;  // print the mic level twice a second (for tuning)
// Never start recording below the setting "wake_level" (RobotConfig::minLevel)...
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
const int   FOLLOW_UP_MS  = 30000;  // after the robot answers, you can reply without saying "Happy" (0 = off)
const int   ECHO_FLUSH_MS = 300;    // after the robot speaks, throw away this much mic input (its own echo)

// Fluid conversation: a separate task (micTask) reads the mic all the time into a ring buffer, so
// nothing you say is lost while the robot is busy.
const int   MIC_RING_SECONDS = 12;  // how much unheard mic input the buffer keeps (PSRAM, ~64 KB per second)
// Talking while the robot thinks: once the answer has arrived, the robot first lets you finish, then speaks,
// then sends what you said (as a follow-up, no name needed).
const bool  LISTEN_WHILE_THINKING = true;
const int   THINKING_START_MS = 200; // this much loud sound in a row while the robot thinks counts as talking
// Interrupting (barge-in): start talking while the robot speaks and it stops and listens to you (at its
// next pause between sentences, see PAUSE_* below), or touch it (RobotBody::stopTouched).
// While it's speaking, the mic also hears the robot's own voice (the echo), so there your voice must be
// louder than bargeMargin x the echo the robot expects (it learns how loud its echo is as it speaks).
const bool  BARGE_IN      = true;   // false = the robot always finishes what it's saying
const int   BARGE_MS      = 250;    // this much of your voice in a row interrupts the robot
// (the echo margin, bargeMargin, is per robot: RobotConfig.h)
const float BARGE_FLOOR   = 1.0f;   // and always at least 1x the level that wakes the robot
// In the robot's pauses (the server leaves one after every sentence) the echo is gone, so there it hears
// you clearly. The speaker is usually so close to the mics that this is the only way talking works.
const float PAUSE_OUT_LEVEL = 150;  // the robot's playback below this (for ~240 ms) = a pause
const int   PAUSE_START_MS  = 48;   // this much voice in a pause makes the robot hold its speech and listen...
const int   PAUSE_HOLD_MS   = 400;  // ...for this long, with the speaker quiet...
const float PAUSE_VOICE_SHARE = 0.35f; // ...and if this share of it was loud, it stops (else goes on)
const int   CONFIRM_MS = 800;       // after stopping, less than MIN_SPEECH_MS of voice in this much (from
                                    // where the sound started) = only a noise, and it goes on speaking
const float ECHO_GAIN_START = 6.0f; // the first guess of echo loudness / playback loudness: on purpose far too
                                    // high, so right after start-up only a loud voice interrupts. It then sinks
                                    // to the real echo while the robot speaks (after about 5 s of talking)
const float ECHO_LEARN_DOWN = 0.005f; // how fast it sinks (per 16 ms block); higher = sensitive sooner
const bool  SHOW_BARGE    = true;  // print mic level vs. echo while the robot speaks, twice a second (for tuning)

// Sound direction (robots with two mics, see RobotDirection.cpp)
const bool  SHOW_DIRECTION = false;   // print every measured angle on the Serial Monitor (for tuning)
constexpr float SOUND_SPEED    = 343.0f;  // m/s
const size_t DIR_WINDOW    = 1024;    // samples per measurement (64 ms)
const float  MIN_CORR      = 0.5f;    // how alike the two mics must sound (0..1) to trust the angle
const float  DEAD_ZONE_DEG = 15;      // sounds closer than this to straight ahead: look straight ahead
const int    GAZE_HOLD_MS  = 4000;    // keep looking that way this long after the last sound

// Following the speaker: while recording in a noisy room, only talking from the direction of the
// person who said "Happy" keeps the recording going. Other people talking elsewhere in the room
// count as silence, so the recording ends when YOU stop. Needs the second mic (RobotConfig::twoMics).
const bool  FOLLOW_SPEAKER_NOISY = true;   // in noisy rooms (base noise >= QUIET_ROOM_NOISE)
const bool  FOLLOW_SPEAKER_QUIET = false;  // in quiet rooms too (usually not needed there)
const float SPEAKER_TOLERANCE_DEG = 180;    // sound within this angle of the speaker = the speaker
const bool  UNSURE_IS_SPEAKER = false;     // a sound with no clear direction (far-away chatter,
                                           // echoes) counts as: true = the speaker, false = others

// Camera
const int  CAMERA_PREVIEW_MS = 3000;  // how long the display shows what the camera sees before the photo,
                                      // so you can get into the picture (also lets the exposure settle)
const float  LOOK_AROUND_PAN = 70;          // degrees to each side. The camera sees
                                            // ~73 degrees wide, so neighbouring photos overlap ~15%
const int    LOOK_AROUND_DROP_FIRST = 5;    // no preview or waiting before these photos, only frames thrown
const int    LOOK_AROUND_DROP = 2;          // away: 1st photo = the exposure settles after turning the camera
                                            // on, the others = frames from before the head stopped
// "What do you see?" and "look around" take their photos with the head level. A face at an edge
// of a photo, or partly outside it, is brought to the middle: the PC finds it (/face), the head moves up, down, left or right and the photo
// is taken again. With only a body in the photo the PC works out where its head must be.
const int    LOOK_FACE_MOVES = 2;           // at most this many times per photo (0 = never). The 2nd one corrects
                                            // the 1st: how far a half-visible face is off is a rough guess
const float  CAMERA_FOV_V = 58;             // degrees the camera sees from top to bottom...
const float  CAMERA_FOV_H = 73;             // ...and from left to right (4:3)
const int    FACE_TIMEOUT_MS = 10000;       // the PC doesn't answer in time: keep the photos as they are
const size_t PHOTO_BUF_MAX = 600 * 1024;    // room for the three JPEGs (PSRAM; ~30-80 KB each)
