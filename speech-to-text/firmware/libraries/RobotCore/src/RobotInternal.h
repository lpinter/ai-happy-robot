// What RobotCore's own files use from each other. Not for the sketches.
#pragma once
#include "RobotCore.h"
#include <HTTPClient.h>
#include <NetworkClientSecure.h>
#include <ESP_I2S.h>

const size_t BLOCK    = 256;                          // mono samples per mic read
const int    BLOCK_MS = BLOCK * 1000 / SAMPLE_RATE;   // = 16 ms
const size_t NOISE_CLIP = (size_t)SAMPLE_RATE * NOISE_CLIP_MS / 1000;
const int    MAX_SECONDS = max(MAX_SECONDS_QUIET, MAX_SECONDS_NOISY);   // the buffer holds the longer one
const size_t MAX_SAMPLES = (size_t)SAMPLE_RATE * MAX_SECONDS;
const size_t MAX_REPLY_BYTES = (size_t)SAMPLE_RATE * 2 * MAX_REPLY_SECONDS;

// RobotMic.cpp
extern float noise, noisePeak;       // the room's base noise level, and how loud its own loud moments get
extern int16_t block[BLOCK];         // one mic read
extern int16_t otherMic[BLOCK];      // the same read from the second mic (the slot that isn't MIC_SLOT)
extern int16_t noiseClip[NOISE_CLIP + 1];   // ring buffer: the latest pure room noise (no speech)
extern size_t noiseClipHead, noiseClipFilled;
bool micAlloc();
void micBegin();                     // the I2S input, then the task that reads it
uint32_t micNow();
uint32_t micBuffered();
void micSkipTo(uint32_t at);
bool micLevelAt(uint32_t i, float& level);
size_t readBlock(int16_t* out, float& level);
bool speechInBuffer();
void learnNoise(float level);
void keepNoise(const int16_t* in, size_t got, float level);
int maxSecondsNow();
void flushMic(int ms);

// RobotDirection.cpp
extern size_t dirN;
extern int dirCount;
extern float dirLast;
extern unsigned long dirAt;
extern unsigned long gazeAt;
void trackSound(const int16_t* mic, size_t got, bool loud);

// RobotListen.cpp
extern int16_t* pcm;                 // recording buffer in PSRAM, with room for the noise clip in front
extern unsigned long speechStartAt;  // when the current recording started
size_t recordWhileHeld();
size_t listenForSpeech(int maxWaitBlocks = -1);

// RobotSpeaker.cpp
extern uint8_t* reply;               // the answer (16 kHz, 16-bit mono) in PSRAM
void ampBegin();
bool playReply(size_t bytes);

// RobotWifi.cpp
extern IPAddress serverIp;
extern String lookupFailed;
extern SemaphoreHandle_t wifiLock;
void urlHostSpan(const String& url, int& hostStart, int& hostEnd);
String serverUrl();
void connectWifi();
void wifiTask(void*);

// RobotServer.cpp
extern size_t pendingSamples;        // pcm holds something you said while the robot was thinking, to send next
void setProblem(const char* line1, const char* line2, bool connecting);
void clearProblem();
String urlDecode(const String& s);
void beginRequest(NetworkClientSecure& tls, HTTPClient& http, const String& url, const char* contentType);
void requestFailed(HTTPClient& http, int code, const String& url);
size_t downloadReply(HTTPClient& http, int len);
bool talkToRobot(size_t samples, bool needName);

// RobotCamera.cpp
bool lookAndTell();
bool lookAround();
