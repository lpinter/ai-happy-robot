// Happy's display (see HappyDisplay.cpp).
#pragma once
#include <Arduino.h>
#include "esp_camera.h"

void displayBegin();                                                      // starts the drawing task
void displayProblem(const char* line1, const char* line2, bool connecting);
void displayProblemGone();
void displayHeard(const String& s, bool prompt);
void displayNotice(const char* name, const char* oldV, const char* newV);
void displayPreview(const camera_fb_t* photo, int percent);
void displayMicLevel(float level);
void displayShow(const String& show);
void displayAddressed();
void displayAnswered(const String& show, bool spoke);
