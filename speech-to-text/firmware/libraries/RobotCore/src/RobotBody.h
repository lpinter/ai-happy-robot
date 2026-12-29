// A robot's own hardware. RobotCore does the listening, thinking and speaking, and calls these when
// something should be seen or felt. A robot overrides only what its body can do; the rest does nothing.
//
// For movement that follows the conversation (blinking, a moving mouth, nodding), start a task in
// begin() that watches robotState and mouthOpen (RobotState.h). Run it on core 0: the microphones
// and the speaker are served on core 1.
#pragma once
#include <Arduino.h>
#include "esp_camera.h"

class RobotBody {
 public:
  virtual ~RobotBody() {}

  // Start-up: pins, displays, tasks. The saved settings are loaded; Wi-Fi and the mics aren't on yet.
  virtual void begin() {}
  // What this body can do, for the AI to know (sent with every request, X-Robot-Body), comma-separated:
  // "head" = turns, nods and tilts its head; "dance" = moves its whole body; "display" = has a screen.
  // The camera is added by RobotCore. Only what works right now: the AI says it can't do the rest.
  virtual String abilities() { return ""; }
  // The end of the "Ready. Say ..." line on the Serial Monitor.
  virtual const char* readyHint() { return ""; }

  // --- touch
  virtual bool talkPressed() { return false; }       // held = push-to-talk, no name needed
  virtual bool stopTouched() { return false; }       // asked every ~50 ms while speaking: true = be quiet and listen

  // --- head. Angles in degrees from the home position: pan + = the robot's left, nod + = up
  virtual bool  canTurnHead() { return false; }
  virtual float headPan() { return 0; }              // where the head is turned right now
  virtual float restPan() { return 0; }              // where it rests when it isn't busy
  virtual void  faceVoice(float pan) {}              // someone talked from there: rest turned that way
  virtual void  lookAt(float pan, float nod) {}      // for a photo: go there and wait until it has arrived
  virtual void  lookLevel() {}                       // the photo is taken: back to the resting place, no waiting
  virtual void  lookDone() {}                        // done with the camera
  // Moves the AI asked for, played while speaking: "left,right,up,down,tilt left,tilt right,center,shake,nod"
  virtual void  gesture(const String& moves) {}
  virtual void  finishGesture() {}                   // the answer is over: finish the movement (wait at most 10 s)
  // Motors making a big move right now (asked while speaking): their noise mustn't count as someone
  // talking, so then only a touch interrupts, not a voice.
  virtual bool  motorsBusy() { return false; }

  // --- display
  virtual void heard(const String& text, bool forMe) {}   // what Whisper heard; forMe = taken as a prompt
  virtual void addressed() {}                             // those words were for this robot, the answer comes next
  // "show ..." / "hide ..." commands, right when they arrive: signal, hide_signal, level, hide_level,
  // hear, hide_hear, help, hide_help, clear, settings
  virtual void show(const String& what) {}
  virtual void answered(const String& what, bool spoke) {}   // the answer is over (what: as in show)
  virtual void settingChanged(const char* name, const char* oldValue, const char* newValue) {}   // values nullptr = no values
  // Something's wrong, in two lines of at most 21 characters. connecting = while joining a Wi-Fi network,
  // else talking to the PC failed (until problemGone)
  virtual void problem(const char* line1, const char* line2, bool connecting) {}
  virtual void problemGone() {}
  virtual void micLevel(float level) {}                   // every 16 ms, from the mic task: keep it very short

  // --- camera preview
  virtual bool showsPreview() { return false; }           // can show what the camera sees
  // percent = how close the photo is. false = the frame couldn't be decoded (a garbled JPEG: take another)
  virtual bool preview(const camera_fb_t* photo, int percent) { return true; }
};

extern RobotBody* robotBody;      // this robot's, set by robotSetup()
