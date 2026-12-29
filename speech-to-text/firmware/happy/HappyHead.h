// Happy's head: three servos (see HappyHead.cpp).
#pragma once
#include <Arduino.h>

extern volatile float facePan;      // where the head rests when it isn't busy
extern volatile float headPanNow;   // where the head is turned right now

void headBegin();
void headFaceVoice(float pan);
void turnHeadTo(float pan, float nod);
void headLevel();
void headLookDone();
void queueHeadMoves(const String& moves);
void finishHeadMoves();
bool headMovingBig();               // a servo is on a big move (or was until ~300 ms ago): it's loud
