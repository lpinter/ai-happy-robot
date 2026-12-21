// Furby's touch switches, tilt switch, light sensor and eye LEDs (see FurbySensors.cpp).
#pragma once
#include <Arduino.h>

void sensorsBegin();               // the pins and the task that reads them
bool tummyHeld();                  // the tummy is being pressed: hold to talk
bool touchedWhileSpeaking();       // a touch since Furby started speaking (asking clears it)
void eyesProblem(bool on);         // the eyes blink while something's wrong
