// Furby's one motor and its camshaft (see FurbyMotor.cpp).
#pragma once
#include <Arduino.h>

void motorBegin();                 // pins, finding the home position, the task that moves it
bool motorReady();                 // it knows its home position, so it can move (not switched off by a jam)
void motorDance(int turns);        // whole turns of the camshaft (everything moves), while Furby speaks
void motorFinish();                // the answer is over: finish the move and go to the idle pose (waits, at most 4 s)
