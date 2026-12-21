"""
The robots' "ears + brain + voice" on the PC.

  audio --> Whisper (speech-to-text) --> Gemma in LM Studio --> Kokoro (text-to-speech) --> audio

Endpoints:
  POST /talk  audio in -> the robot's spoken answer out (what the ESP32 uses)
                response body: raw PCM, 16 kHz, 16-bit LE, mono
                headers: X-Robot-Text (what you said), X-Robot-Reply (the answer), both URL-encoded,
                X-Robot-Head (head moves, e.g. "left,right,center"; empty = none),
                X-Robot-Set (settings to change and save on the robot, e.g. "volume=50"; empty = none),
                X-Robot-Show ("settings" = show the settings on the display instead of the face,
                "signal" / "hide_signal" = show / hide the Wi-Fi signal bars,
                "level" / "hide_level" = show / hide the mic level bars,
                "hear" / "hide_hear" = show what the robot hears as scrolling text instead of the face / hide it,
                "help" / "hide_help" = show the voice commands it knows instead of the face / hide them,
                "clear" = back to the plain face: hides the help page, the heard text, the settings list,
                the signal and level bars and the settings-change notice,
                "see" = "what do you see": after speaking, take a photo and POST it to /see,
                "look_around" = "look around": after speaking, take a photo to the left, ahead and
                right and POST them to /see together)
                request header X-Robot-Wake: 1 -> only answer if the text contains a wake word
                (hands-free mode); otherwise the response is empty with X-Robot-Ignored: 1
                request header X-Robot-Settings: "volume=70/0-100,pause=1.2/0.3-3,..." -> the robot's
                current settings and their ranges
                request header X-Robot-Name: "furby" -> which robot is talking (none = happy)
                request header X-Robot-Body: "display,head,camera" -> what its body can do (see "Bodies")
  POST /see   JPEG photo in (Content-Type: image/jpeg) -> what the robot sees, spoken: the same answer
                as /talk (X-Robot-Reply, X-Robot-Head). The robot sends it after a "see" answer;
                Gemma looks at the photo and answers the question that asked for it.
                Several photos ("look around"): the JPEGs one after the other, with request header
                X-Robot-Photos: "left=31234,ahead=29876,right=33012" (where each was taken, its bytes)
  POST /face  JPEG photo in -> is there a face too close to an edge? X-Robot-Face: "none"
                (no face), "ok" (it's fine) or how far the face is from the middle, as a part of the
                photo's height, e.g. "-0.42" (+ = above the middle); and a second number, how far it is
                to the side: "+0.60,-0.55" (part of the photo's width, + = to the left). No face found: Gemma says if a head is cut off, and as a last resort the
                shoulders tell where the head must be (faces.py). The same as JSON in the body.
                "what do you see" and "look around" ask this for every photo, move the head and
                take the photo again
  POST /stt   audio in -> JSON {"text": ..., "reply": ...}  (no speech, handy for debugging)
  POST /chat  {"text": "..."} -> JSON reply                  (tests LM Studio without a mic)
  POST /say   {"text": "..."} -> WAV file                    (tests the voice; add "chat": true to
                                                              have the robot answer the text first)
              /chat and /say also take "robot": "furby" in the JSON
  GET  /health
  GET  /memory                                               (what the robot remembers long-term)
  GET  /settings                                             (the robot's settings, as last reported)
  GET  /documents                                            (the documents the robot can answer from;
                                                              &q=question shows the passages it finds)
              all three take ?robot=furby

Several robots: each one sends its name (X-Robot-Name) and has its own folder, robots/<name>/,
with its personality.md, memory.md and an optional robot.json (wake words, voice; see "robots"
below), plus its own conversation and settings. Its recordings go to <save-dir>/<name>/.
They share Whisper, Kokoro and the GPU: when two talk at once,
the second waits a few seconds longer.

Long-term memory: when a robot learns something worth keeping it adds [REMEMBER: ...] to its answer;
the server strips the tag, appends the fact to memory.md, and puts memory.md into the system prompt
on every request. Edit or delete lines in memory.md by hand any time.

Documents: put .pdf, .txt or .md files in robots/<name>/documents/ and that robot answers from them. The
passages that fit a question are given to Gemma with it (see documents.py); --no-documents = off.

Bodies: every robot reports what its body can do (X-Robot-Body): "head" (turns, nods and tilts its
head), "dance" (moves its whole body), "display", "camera", or "none". The AI is told what this robot
has and what it doesn't, and commands that need something it lacks aren't sent to it. Before a robot has
talked, BODY_BY_FIRMWARE says what to expect.

Head moves: when asked to turn its head, the robot adds [HEAD: left, right, center] to its answer; the
server strips the tag and sends the moves to the ESP32 in X-Robot-Head, which moves servo 1
(left/right), servo 2 (up/down) and servo 3 (tilt) while the robot speaks.
Moves: left, right, up, down, tilt left, tilt right, center, shake, nod (directions are the robot's own).
A robot that can only dance (Furby) uses [DANCE] instead, sent as X-Robot-Head: dance.

Settings by voice: the robot keeps settings (volume, pause, ...) in its flash and reports them in
X-Robot-Settings with every request. When asked to change one, the robot adds [SET: volume=50] (or
[SET: reset]) to its answer; the server strips the tag, checks the names and clamps the values to
the robot's ranges, and sends them back in X-Robot-Set. The robot applies and saves them.
"Happy, show settings" skips the AI: the answer is "Here are my settings." with X-Robot-Show:
settings, and the robot lists the setting names and values on its display.
"Happy, show (wifi) signal" / "hide (wifi) signal" also skip the AI: X-Robot-Show: signal / hide_signal
turns the robot's Wi-Fi signal bars on or off; "show (voice/sound) level" / "hide level" (level /
hide_level) does the same for its mic level bars.
"Happy, show what you hear" / "hide what you hear" (hear / hide_hear): the robot replaces its face
with a scrolling log of what Whisper heard (white = ignored, yellow = taken as a prompt), or brings
the face back. "Happy, show help" / "hide help" (help / hide_help): the robot replaces its face with
a list of the commands it reacts to, or brings the face back. "Happy, clear screen" / "hide all"
(clear) hides everything the display shows (help page, heard text, settings list, signal and level
bars, the settings-change notice) and brings the face back.
"Happy, what do you see?" (or "what can you see", "look at this"): the answer is "Let me look." with
X-Robot-Show: see; the robot turns its camera on, takes one photo (again, if a face is at its edge:
see /face), turns it off again and POSTs the photo to /see. Gemma (it must be a model that takes images) looks at it and the robot speaks what it
sees. The last photo is kept as last_photo.jpg next to the recordings.
"Happy, look around and tell me where you are" (or "where are you", "what's around you"): the answer
is "Let me look around." with X-Robot-Show: look_around; the robot turns its head left, straight
ahead and right, takes a photo at each and POSTs all three to /see. Gemma says where the robot is. If
someone's face is at an edge of a photo, or partly outside it (POST /face), the robot first moves its
head up, down, left or right to bring the face to the middle and takes that photo again. They
are kept as last_photo_left.jpg, last_photo_ahead.jpg and last_photo_right.jpg.

Audio in (/talk and /stt):
  * Content-Type: application/octet-stream -> raw PCM, 16 kHz, 16-bit LE, mono (ESP32)
  * Content-Type: audio/wav                -> any 16-bit PCM WAV (testing with curl)
  * request header X-Robot-Noise: N        -> the first N samples are room noise without speech
                                              (the ESP32 records it while waiting for the wake word)

Noise filter: before Whisper listens, spectral subtraction removes the room's steady noise using
that noise clip (or, without one, the quietest moments of the recording). last_recording.wav is
what the mic heard, last_recording_clean.wav what Whisper heard. Turn it off with --no-denoise.
Noise alone soon overwrites those two, so the last ones the robot answered are also kept as
last_prompt.wav and last_prompt_clean.wav.
Then a low-cut filter takes away the boom below 200 Hz (--lowcut HZ, 0 = off). Whisper gets no
initial_prompt on purpose: on noise alone it tends to repeat the prompt, which would contain the robot's name.

From the internet: the robot can reach this server through a Cloudflare Tunnel (cloudflared on this
PC forwards https://happy.<your-domain>/ to localhost:8000). Such requests (they carry Cf-Connecting-IP)
must send X-Robot-Key with the secret in robot_key.txt (--key-file); without that file they're all
refused. GET /health stays open for testing. Requests from the home network need no key.

No ffmpeg needed. LM Studio's server must be running (`lms server start`).

Run:   py stt_server.py --model large-v3-turbo --language en
"""

import argparse
import base64
import hmac
import io
import ipaddress
import json
import re
import shutil
import time
import urllib.error
import urllib.parse
import urllib.request
import warnings
import wave
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from threading import Lock

import numpy as np
import torch
import whisper

import documents
import faces

# Kokoro's model code triggers harmless PyTorch deprecation warnings; keep the log readable
warnings.filterwarnings("ignore", category=UserWarning)
warnings.filterwarnings("ignore", category=FutureWarning)

SAMPLE_RATE = 16000  # Whisper input rate, and the rate we send to the ESP32 speaker
TTS_RATE = 24000     # Kokoro's output rate
BRAIN_DIR = Path(__file__).resolve().parent
DEFAULT_ROBOTS_DIR = BRAIN_DIR.parent / "robots"   # speech-to-text/robots/<name>/

model = None
model_lock = Lock()  # one transcription at a time on the GPU
tts = None           # Kokoro pipelines by language code (a voice's first letter); None = --no-tts
tts_lock = Lock()
args = None
embedder = None      # turns text into numbers for the document search; None = --no-documents
# The secret the robot sends (X-Robot-Key) when it talks to the PC through the Cloudflare Tunnel.
DEFAULT_KEY_FILE = BRAIN_DIR / "robot_key.txt"
robot_key = ""

# ---------------------------------------------------------------- robots
# Several robots can use this server at once. Each one sends its name in X-Robot-Name (none = "happy")
# and has its own folder, robots/<name>/:
#   personality.md  its character (without it: a plain built-in one)
#   memory.md       its long-term memory (made when it first learns something)
#   documents/      optional: .pdf, .txt and .md files it can answer from (see documents.py)
#   robot.json      optional: {"wake_words": ["furby", "furbie"], "voice": "am_puck", "speed": 1.1,
#                   "title": "Furby"}  (wake_words default: its name; [] = answer everything;
#                   "firmware": which sketch make upload uses; here only for BODY_BY_FIRMWARE)
#   secrets.h       the firmware's Wi-Fi and server settings for this robot (make upload <name>)
# Its conversation and settings are kept apart from the other robots' too.
DEFAULT_ROBOT = "happy"
ROBOT_NAME = re.compile(r"[a-z0-9_-]{1,32}")
BODY_PARTS = {"head", "dance", "display", "camera"}   # what a robot can report in X-Robot-Body
# What a robot has until it reports it itself (it hasn't talked yet, e.g. /chat right after a restart)
BODY_BY_FIRMWARE = {"happy": {"head", "display", "camera"}, "furby": set()}
robots = {}          # name -> Robot, made on the first request from each robot
robots_lock = Lock()


class Robot:
    def __init__(self, name: str):
        self.name = name
        self.folder = Path(args.robots_dir, name)
        cfg_file = self.folder / "robot.json"
        try:
            cfg = json.loads(cfg_file.read_text(encoding="utf-8"))
        except FileNotFoundError:
            cfg = {}
        except (OSError, ValueError) as e:
            print(f"Robot '{name}': can't read {cfg_file} ({e}), using the defaults")
            cfg = {}
        if not isinstance(cfg, dict):
            cfg = {}
        self.title = cfg.get("title") or name.capitalize()   # "Happy", "Furby": what people call it
        self.personality_file = str(self.folder / "personality.md")
        self.memory = "" if args.no_memory else str(self.folder / "memory.md")
        words = cfg.get("wake_words", [name])
        if isinstance(words, str):
            words = words.split(",")          # "furby, furbie" works too
        self.wake_words = {w.strip().lower() for w in words if w.strip()}
        self.voice = cfg.get("voice", args.voice)
        self.speed = float(cfg.get("speed", args.speed))
        # last_recording.wav etc.: <save-dir>/<name>/ (None = not saved)
        self.recordings = Path(args.save_dir, name) if args.save_dir else None
        if self.recordings:
            self.recordings.mkdir(parents=True, exist_ok=True)
        self.history = []                 # recent turns, so it remembers the conversation
        self.history_lock = Lock()
        self.memory_lock = Lock()         # its long-term memory file
        self.library = documents.Library(name, self.folder, embedder, args.doc_min_score,
                                         args.doc_passages, {self.title, *self.wake_words}) if embedder else None
        # what its body can do (BODY_PARTS), as it last reported it
        self.body = set(BODY_BY_FIRMWARE.get(cfg.get("firmware", "happy"), set()))
        self.settings = {}                # its latest settings report: name -> (value, low, high)
        self.look_question = ""           # what was said to make it look ("what do you see?"), for /see
        try:
            self.personality = Path(self.personality_file).read_text(encoding="utf-8")
            found = "personality"
        except OSError:
            self.personality = (f"You are {self.title}, a small friendly desk robot. "
                                "Answer in one or two short sentences.")
            found = "built-in personality (file not found)"
        print(f"Robot '{name}': {found} {self.personality_file}, wake words "
              f"{', '.join(sorted(self.wake_words)) or '(none: answers everything)'}, voice {self.voice}, "
              f"memory {self.memory or 'off'}")


def get_robot(name: str):
    """The robot with this name (made on first use), or None if the name isn't allowed."""
    name = (name or DEFAULT_ROBOT).strip().lower()
    if not ROBOT_NAME.fullmatch(name):
        return None
    with robots_lock:
        if name not in robots:
            robots[name] = Robot(name)
        return robots[name]


def from_internet(handler) -> bool:
    """True if the request came from outside the home network: through the Cloudflare Tunnel
    (cloudflared adds Cf-Connecting-IP and connects from this PC), or from a public address."""
    if handler.headers.get("Cf-Connecting-IP"):
        return True
    try:
        ip = ipaddress.ip_address(handler.client_address[0])
    except ValueError:
        return True
    return not (ip.is_private or ip.is_loopback or ip.is_link_local)

MEMORY_RULES = """

## Your long-term memory
When the person teaches you something worth keeping for future conversations (a fact about them
or their friends, a preference, a correction, a new word or how to pronounce it), add ONE line at
the very end of your answer, exactly like this:
[REMEMBER: short fact in third person]
Only for things worth remembering for days, not small talk or things you already remember.
The tag is removed before you speak, so never mention it.

What you remember from earlier conversations:
{memories}"""

HEAD_RULES = """

## Your head (IMPORTANT)
You have real neck motors that turn your head to your own left and right, tip it up and down, and
tilt it sideways (ear towards your shoulder). Saying that you move is NOT enough: your head only
moves if your answer ends with a head tag. So whenever the person asks you to turn, look, move,
tilt, nod or shake your head, your answer MUST end with ONE line like this:
[HEAD: left, right, center]
List the moves in order, separated by commas. Moves: left, right, up, down, tilt left, tilt right,
center, shake (no), nod (yes). "left" and "right" turn your head; "tilt left" and "tilt right" lean it.
Left and right are YOUR left and right. End with center unless they asked you to keep looking somewhere.
This tag is the one exception to the rule about special symbols: it is removed before you speak.
Never mention the tag, and only move your head when asked."""

HEAD_CAMERA_RULES = """

## Your camera
Your camera is in your head, so it turns with it: you see in the direction your head is facing.
You can look around and take pictures of your surroundings to see where you are and what is
around you. When the person asks what you see, you take a photo and get it with their question.
When they ask you to look around or where you are, you turn your head left, straight ahead and
right, take a photo in each direction, and get them all.
If you want to look at something, ask them to ask you "what do you see?" or "look around"."""

HEAD_EXAMPLES = """

Example:
Person: {name}, turn your head left and right.
You: Sure, watch this! Did you see me look around?
[HEAD: left, right, center]
Person: {name}, look up and down.
You: Up to the sky, down to the desk! What should I look at next?
[HEAD: up, down, center]
Person: {name}, tilt your head left and right.
You: Like a curious puppy! Do I look cute?
[HEAD: tilt left, tilt right, center]"""

# For robots without a neck: what they do have instead
DANCE_RULES = """

## Your body (IMPORTANT)
You have one motor that moves your whole body at once: your eyes, ears and mouth, and you rock back
and forth. You can't turn your head, nod, walk or move one part on its own. Saying that you move is
NOT enough: you only move if your answer ends with a dance tag. So whenever the person asks you to
dance or to move, your answer MUST end with ONE line, exactly like this:
[DANCE]
If they ask for a move you can't do, say so in your own style and dance instead.
This tag is the one exception to the rule about special symbols: it is removed before you speak.
Never mention the tag, and only dance when asked.

Example:
Person: {name}, dance for me!
You: Watch my moves! Are my ears wiggling?
[DANCE]"""

NO_MOVES_RULES = """

## Your body (IMPORTANT)
You can't move right now: you can't turn your head, nod, dance or walk. You can only listen and talk.
When the person asks you to move, say in your own style that you can't. Never pretend that you moved."""

FIXED_CAMERA_RULES = """

## Your camera
You have a camera that looks straight ahead; you can't turn it. When the person asks what you see or
where you are, you take a photo and get it with their question.
If you want to look at something, ask them to hold it in front of you and ask "what do you see?"."""

NO_CAMERA_RULES = """

## Your eyes
You have no camera: you can't see anything, not the person, the room or what they hold up. When they
ask what you see or where you are, say in your own style that you can't see. Never make up what you see."""

NO_DISPLAY_RULES = """

## No screen
You have no screen: you can't show anything, you can only say it."""

SETTINGS_RULES = """

## Your settings
Some of how you behave is set by settings saved inside your body, which you keep even when you are
switched off. When the person asks you to change one of them (speak louder or quieter, wait longer
before answering, listen for quieter voices, ...), add ONE line at the very end of your answer:
[SET: volume=50]
Change several at once like this: [SET: volume=50, pause=2]. Back to the factory settings: [SET: reset].
Use only the names below, with a number inside the range shown. For "a bit louder" or "a little
longer", change the current value by about a fifth of the range; for "much", by more.
In your answer, say in plain words what you changed. The tag is removed before you speak, so never
mention the tag itself, and only change settings when asked. When asked about your settings, just
answer from the list, without a tag.

Your current settings (name = value, allowed range: what it does):
{settings}"""

SETTING_HELP = {   # what each robot setting means, for the AI. The robot defines names, values and ranges.
    "volume": "how loud you speak, in percent",
    "pause": "seconds of quiet after which you stop listening and answer (longer = people can "
             "pause to think without being cut off)",
    "follow_up": "seconds after your answer during which people can reply without saying your "
                 "name (0 = they always have to say your name)",
    "wake_level": "how loud a sound must be to start listening (higher = less sensitive, "
                  "ignores more background noise; lower = hears quieter voices)",
}
ON_OFF = {"on": 1, "yes": 1, "true": 1, "off": 0, "no": 0, "false": 0}

REMEMBER_TAG = re.compile(r"\[\s*REMEMBER\s*:\s*(.*?)\s*\]", re.I | re.S)
HEAD_TAG = re.compile(r"\[\s*HEAD\s*:\s*(.*?)\s*\]", re.I | re.S)
SET_TAG = re.compile(r"\[\s*SET\s*:\s*(.*?)\s*\]", re.I | re.S)
DANCE_TAG = re.compile(r"\[\s*DANCE\b[^\]]*\]", re.I)
UNCLOSED_TAG = re.compile(r"\[\s*(REMEMBER|HEAD|SET|DANCE)\b.*$", re.I | re.S)   # cut off by max_tokens
# "Happy, show settings" / "show me your settings": the robot shows them on its display (X-Robot-Show)
# Whisper often hears a short "show" through the robot's mic as "shoe" or "sure", so those count
# too (e.g. "Happy shoe sound level!", "sure sound level.").
SHOW = r"show|shows|shoe|shoes|sure|display"
SHOW_SETTINGS = re.compile(rf"\b({SHOW}|list)\b.*\bsettings?\b", re.I)
SHOW_SETTINGS_REPLY = "Here are my settings."
# Bars on the robot's display, shown or hidden by a fixed command (X-Robot-Show: <name> / hide_<name>):
# "Happy, show (wifi) signal" / "hide (wifi) signal", "Happy, show (voice/sound) level" / "hide level",
# "Happy, show what you hear" / "hide what you hear" (the heard text instead of the face)
# and "Happy, show help" / "hide help" (the list of voice commands instead of the face)
BAR_DISPLAYS = {   # name -> (what the person says, the robot's answer to show, to hide)
    "signal": (re.compile(rf"\b({SHOW}|hide)\b.*\bsignal\b", re.I),
               "Here is my Wi-Fi signal.", "Okay, signal hidden."),
    "level": (re.compile(rf"\b({SHOW}|hide)\b.*\blevels?\b", re.I),
              "Here is how loud I hear you.", "Okay, level hidden."),
    # Whisper sometimes writes "hear" as "here"
    "hear": (re.compile(rf"\b({SHOW}|hide)\b.*\bwhat\s+(you|u)\s+(hear|heard|here)\b", re.I),
             "Here is what I hear.", "Okay, back to my face."),
    "help": (re.compile(rf"\b({SHOW}|hide)\b.*\b(help|commands)\b", re.I),
             "Here is what you can ask me.", "Okay, help hidden."),
}
# "Happy, clear screen" (or "clear the/your screen/display") / "Happy, hide all" (or "hide
# everything"): the robot hides everything it shows and goes back to its plain face (X-Robot-Show: clear).
# Checked before the bars, so "hide all" isn't taken for one of them.
CLEAR_DISPLAY = re.compile(r"\bclear\s+(the\s+|your\s+)?(screen|display)\b"
                           r"|\bhide\s+(it\s+)?(all|everything)\b", re.I)
CLEAR_DISPLAY_REPLY = "Okay, back to my face."
# The same commands to a robot without a display ("show settings" goes to the AI, which knows them)
NO_DISPLAY_REPLY = "I don't have a screen, so I can't show you that."
SPOKEN_HELP = "You can ask me anything. You can also tell me to speak louder or quieter, or to wait longer before I answer."
SPOKEN_HELP_DANCE = " And you can ask me to dance!"
SPOKEN_HELP_CAMERA = " And you can ask me what I see."
# "Happy, what do you see?" (or "what can you see", "what are you seeing", "look at this/me"): the
# robot takes a photo with its camera and sends it to /see (X-Robot-Show: see), and the AI describes it.
LOOK_COMMAND = re.compile(r"\bwhat\s+(do|can|did)\s+(you|u)\s+see\b|\bwhat\s+are\s+(you|u)\s+(seeing|looking\s+at)\b"
                          r"|\blook\s+at\s+(this|that|me|these)\b", re.I)
LOOK_REPLY = "Let me look."
# Sent with the photo, after what the person said
LOOK_NOTE = ("\n\n(The attached photo is what your camera sees right now, taken just after you said "
             "\"Let me look.\". Answer as if you are looking with your own eyes: say what you see, "
             "briefly, in your own style. Don't call it a photo or an image.)")
# "Happy, look around (and tell me where you are)", "where are you", "what's around you": the robot
# turns its head left, straight ahead and right, takes a photo at each and sends them all to /see
# (X-Robot-Show: look_around), and the AI tells where it is. Checked before LOOK_COMMAND.
LOOK_AROUND_COMMAND = re.compile(r"\blook(ing)?\s+around\b"
                                 r"|\bwhere\s+are\s+(you|u|we)\b(?!\s+(from|going|headed|off))"
                                 r"|\bwhat('s|\s+is)\s+around\s+(you|u|us|here)\b", re.I)
LOOK_AROUND_REPLY = "Let me look around."
PHOTO_PLACES = {"left": "to your left", "ahead": "straight ahead", "right": "to your right"}
LOOK_AROUND_NOTE = ("\n\n(You just turned your head and took one photo in each direction with the camera "
                    "in your head; they are attached in this order: {places}. Answer as if you looked "
                    "around with your own eyes: say where you are (what kind of room or place) and "
                    "what is around you, briefly, in your own style. Don't call them photos or images.)")
# The same for a robot that can't turn its head: one photo, straight ahead
LOOK_AHEAD_NOTE = ("\n\n(The attached photo is what your camera sees right now, straight ahead of you; you can't "
                   "turn to look further. Answer as if you are looking with your own eyes: say where you "
                   "are (what kind of room or place) and what is in front of you, briefly, in your own "
                   "style. Don't call it a photo or an image.)")


def split_photos(body: bytes, header: str):
    """The JPEGs a /see request brings, as [(place, jpeg)]; None if they aren't JPEGs.
    No header: the whole body is one photo (place ""). X-Robot-Photos "left=31234,ahead=29876,...":
    the photos one after the other, each this many bytes."""
    if not header:
        return [("", body)] if body[:2] == b"\xff\xd8" else None   # every JPEG starts with FF D8
    photos, at = [], 0
    for part in header.split(","):
        place, _, size = part.strip().partition("=")
        if not size.isdigit():
            return None
        jpeg = body[at:at + int(size)]
        at += int(size)
        if len(jpeg) != int(size) or jpeg[:2] != b"\xff\xd8":
            return None
        photos.append((place.strip().lower() or "photo", jpeg))
    return photos or None
LOOK_FAILED = "Sorry, I can't see right now."
# When faces.py finds no face in a photo: with only the hair or the chin in the photo there's no face to
# find, but Gemma can tell that someone's head is cut off, and at which edge.
CUT_OFF_QUESTION = (
    "Is a real person's head cut off by an edge of this picture, so that their face is only partly visible or "
    "just out of view? If so, which edge cuts it off? Answer with one word: \"left\" or \"right\" if one side "
    "of the face is missing at that side of the picture (you see one eye, one cheek or one ear next to the "
    "edge), \"top\" if the face is above the picture (you see the chin, neck or body below the top edge), "
    "\"bottom\" if the face is below the picture (you see only hair or forehead above the bottom edge), or "
    "\"no\" (no person, or the whole face is visible).")
CUT_OFF_OFFSET = 0.55    # where the face's middle is then, about: just outside that edge (the edge = 0.5)
CUT_OFF_TIMEOUT_S = 8    # the robot is waiting with its head turned (it gives up after 10 s)


def bar_display_command(text: str):
    """ "show wifi signal" -> ("signal", "Here is my Wi-Fi signal."), "hide level" -> ("hide_level", ...),
    anything else -> None."""
    for name, (pattern, show_reply, hide_reply) in BAR_DISPLAYS.items():
        m = pattern.search(text or "")
        if m:
            hide = m.group(1).lower() == "hide"
            return ("hide_" + name, hide_reply) if hide else (name, show_reply)
    return None
HEAD_MOVES = {"left": "left", "right": "right", "up": "up", "upward": "up", "upwards": "up",
              "down": "down", "downward": "down", "downwards": "down",
              "center": "center", "centre": "center", "middle": "center", "forward": "center",
              "straight": "center", "shake": "shake", "nod": "nod"}
TILT_WORDS = {"tilt", "tilted", "lean", "bank", "cock", "tip"}   # with left/right: lean, don't turn
MAX_HEAD_MOVES = 6   # the ESP32 has room for this many, even if they're all shakes or nods


def to_moves(words: list) -> list:
    """Words -> moves. If a tilt word is among them, left/right become "tilt left"/"tilt right"."""
    tilt = bool(TILT_WORDS & set(words))
    moves = [HEAD_MOVES[w] for w in words if w in HEAD_MOVES]
    moves = [f"tilt {m}" if tilt and m in ("left", "right") else m for m in moves]
    if tilt and not moves:
        moves = ["tilt right"]           # just "tilt": the curious-puppy side
    return moves


def head_moves(tags: list) -> list:
    """The valid moves from the [HEAD: ...] tags, in order, e.g. ["left", "tilt right", "center"]."""
    moves = []
    for item in ",".join(tags).lower().split(","):   # each comma-separated item on its own,
        moves += to_moves(re.findall(r"[a-z]+", item))  # so "tilt left, right" = tilt, then turn
    return moves[:MAX_HEAD_MOVES]


# "turn/move/shake/nod/tilt your head ...", "nod", or "look left / look to the right / look up / look around"
HEAD_REQUEST = re.compile(r"\b(turn|move|shake|nod|rotate|tilt|tip|lean|cock)\b.*\bhead\b"
                          r"|\bhead\b.*\b(left|right|up|down|around)\b|\bnod\b"
                          r"|\blook\s+(to\s+(the|your)\s+)?(left|right|up|down|around)\b", re.I | re.S)


def head_moves_from_request(text: str) -> list:
    """Backup for when the model forgets the tag: "turn your head left and right" -> left, right, center."""
    if not HEAD_REQUEST.search(text):
        return []
    words = re.findall(r"[a-z]+", text.lower())
    if "shake" in words:
        return ["shake"]
    if "nod" in words:
        return ["nod"]
    moves = [m for m in to_moves(words) if m not in ("shake", "nod")]
    if not moves:
        return ["left", "right", "center"]   # "look around", "move your head"
    if len(moves) > 1 and moves[-1] != "center":
        moves.append("center")   # "left and right" -> come back to the middle afterwards
    return moves[:MAX_HEAD_MOVES]


# Backup for a dancing robot when the model forgets its tag. Only clear requests, not "do you like to dance?"
DANCE_REQUEST = re.compile(r"\bdance\s+(for|with)\s+(me|us)\b|\bdo\s+(a|your)\s+(\w+\s+)?dance\b"
                           r"|\b(can|could|will)\s+you\s+(please\s+)?dance\b"
                           r"|\b(move|wiggle|shake|flap)\s+your\s+(ears?|eyes?|mouth|body)\b", re.I)


# ---------------------------------------------------------------- bodies (what each robot can do)

def parse_body(header: str) -> set:
    """ "display,head,camera" -> {"display", "head", "camera"}, "none" -> set()"""
    return {p.strip() for p in (header or "").lower().split(",")} & BODY_PARTS


def body_rules(robot: Robot) -> str:
    """What the AI has to know about this robot's body: what it can do, and how, and what it can't."""
    if args.no_head:
        return ""
    body = robot.body
    rules = ""
    if "head" in body:
        rules += HEAD_RULES
        rules += HEAD_CAMERA_RULES if "camera" in body else NO_CAMERA_RULES
        rules += HEAD_EXAMPLES.format(name=robot.title)
    else:
        rules += DANCE_RULES.format(name=robot.title) if "dance" in body else NO_MOVES_RULES
        rules += FIXED_CAMERA_RULES if "camera" in body else NO_CAMERA_RULES
    if "display" not in body:
        rules += NO_DISPLAY_RULES
    return rules


def spoken_help(robot: Robot) -> str:
    """ "show help" for a robot without a display."""
    return (SPOKEN_HELP + (SPOKEN_HELP_DANCE if "dance" in robot.body else "")
            + (SPOKEN_HELP_CAMERA if "camera" in robot.body else ""))


# ---------------------------------------------------------------- settings (kept on the robot)

def parse_robot_settings(header: str) -> dict:
    """ "volume=70/0-100,pause=3/0.3-5" -> {"volume": (70.0, 0.0, 100.0), "pause": (3.0, 0.3, 5.0)}"""
    found = {}
    for m in re.finditer(r"([a-z_]+)\s*=\s*(-?[\d.]+)\s*/\s*(-?[\d.]+)\s*-\s*(-?[\d.]+)", header or ""):
        try:
            found[m.group(1)] = tuple(float(m.group(i)) for i in (2, 3, 4))
        except ValueError:
            pass
    return found


def num(x: float) -> str:
    """70.0 -> "70", 1.25 -> "1.25" """
    return f"{x:.3g}" if abs(x) < 1000 else str(round(x))


def setting_changes(tags: list, known: dict) -> list:
    """The changes from the [SET: ...] tags, checked against the robot's settings and clamped to
    their ranges: e.g. ["volume=50", "pause=2"], or ["reset"]. Accepts "volume=50", "volume: 50",
    "volume to 50" and "on"/"off" for 1/0."""
    changes = {}
    for item in ",".join(tags).lower().split(","):
        item = item.strip()
        if not item:
            continue
        if item in ("reset", "defaults", "default", "factory"):
            changes = {"reset": None}   # anything after a reset still applies on top of it
            continue
        m = (re.fullmatch(r"([a-z_ ]+?)\s*[=:]\s*(-?[\d.]+|[a-z]+)", item)
             or re.fullmatch(r"([a-z_ ]+?)\s+to\s+(-?[\d.]+|[a-z]+)", item))
        if not m:
            continue
        name, value = m.group(1).strip().replace(" ", "_"), m.group(2)
        if known and name not in known:
            print(f"  (unknown setting ignored: {item})")
            continue
        try:
            v = float(ON_OFF[value]) if value in ON_OFF else float(value)
        except ValueError:
            continue
        if name in known:
            v = min(max(v, known[name][1]), known[name][2])
        changes[name] = v
    return ["reset" if k == "reset" else f"{k}={num(v)}" for k, v in changes.items()]


# ---------------------------------------------------------------- audio helpers

def pcm16_to_float(pcm: bytes) -> np.ndarray:
    return np.frombuffer(pcm, dtype="<i2").astype(np.float32) / 32768.0


def float_to_pcm16(audio: np.ndarray) -> bytes:
    return (np.clip(audio, -1, 1) * 32767).astype("<i2").tobytes()


def resample(audio: np.ndarray, src: int, dst: int) -> np.ndarray:
    if src == dst or len(audio) == 0:
        return audio
    n = int(len(audio) * dst / src)
    return np.interp(np.linspace(0, len(audio), n, endpoint=False),
                     np.arange(len(audio)), audio).astype(np.float32)


def wav_to_float(data: bytes) -> np.ndarray:
    with wave.open(io.BytesIO(data), "rb") as w:
        if w.getsampwidth() != 2:
            raise ValueError("WAV must be 16-bit PCM")
        rate, channels = w.getframerate(), w.getnchannels()
        audio = pcm16_to_float(w.readframes(w.getnframes()))
    if channels > 1:
        audio = audio.reshape(-1, channels).mean(axis=1)
    return resample(audio, rate, SAMPLE_RATE)


def to_wav(audio: np.ndarray, rate: int) -> bytes:
    buf = io.BytesIO()
    with wave.open(buf, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(float_to_pcm16(audio))
    return buf.getvalue()


# ---------------------------------------------------------------- noise filter

FFT_SIZE = 512   # 32 ms frames at 16 kHz
FFT_HOP = 128    # 75% overlap
FFT_WINDOW = np.hanning(FFT_SIZE + 1)[:-1].astype(np.float32)
DENOISE_FLOOR = 0.1   # -20 dB: the most the filter takes away (deeper cuts start to harm the words)


def stft(audio: np.ndarray, pad: bool = True) -> np.ndarray:
    """Frames x frequency bins. pad=True also covers the very start and end of the audio."""
    if pad:
        audio = np.pad(audio, (FFT_SIZE, FFT_SIZE + FFT_HOP))
    if len(audio) < FFT_SIZE:
        return np.zeros((0, FFT_SIZE // 2 + 1), dtype=np.complex64)
    frames = np.lib.stride_tricks.sliding_window_view(audio, FFT_SIZE)[::FFT_HOP]
    return np.fft.rfft(frames * FFT_WINDOW, axis=1)


def istft(spec: np.ndarray, length: int) -> np.ndarray:
    """Back from stft(pad=True) to `length` samples (overlap-add)."""
    frames = np.fft.irfft(spec, n=FFT_SIZE, axis=1) * FFT_WINDOW
    out = np.zeros(len(frames) * FFT_HOP + FFT_SIZE, dtype=np.float32)
    norm = np.zeros_like(out)
    for i, f in enumerate(frames):
        out[i * FFT_HOP:i * FFT_HOP + FFT_SIZE] += f
        norm[i * FFT_HOP:i * FFT_HOP + FFT_SIZE] += FFT_WINDOW ** 2
    return (out / np.maximum(norm, 1e-6))[FFT_SIZE:FFT_SIZE + length]


def smooth3(g: np.ndarray, axis: int) -> np.ndarray:
    """Average each value with its two neighbours along `axis` (fewer "musical noise" chirps)."""
    p = np.pad(g, [(1, 1) if a == axis else (0, 0) for a in range(g.ndim)], mode="edge")
    s = [slice(None)] * g.ndim
    parts = []
    for k in range(3):
        s[axis] = slice(k, k + g.shape[axis])
        parts.append(p[tuple(s)])
    return sum(parts) / 3


def denoise(audio: np.ndarray, noise: np.ndarray = None) -> tuple:
    """Spectral subtraction: removes the room's steady noise (fans, hum, hiss) from the speech.
    noise = a clip of the room without speech (the ESP32 sends one, measured while it waited for
    the wake word). Without one, the quietest moments of the recording itself are used.
    Returns (cleaned audio, where the noise profile came from)."""
    spec = stft(audio)
    mag = np.abs(spec)
    noise_spec = stft(noise, pad=False) if noise is not None else np.zeros((0, mag.shape[1]))
    if len(noise_spec) >= 4:
        noise_mag, source = np.abs(noise_spec).mean(axis=0), "room"
    else:
        energy = (mag ** 2).sum(axis=1)
        quiet = energy <= np.percentile(energy, 15)
        if quiet.sum() < 4:
            return audio, "none"
        noise_mag, source = mag[quiet].mean(axis=0), "self"
    # how much of each bin to keep; never less than the floor, so speech never fully vanishes
    gain = np.maximum(1.0 - args.denoise_strength * noise_mag / np.maximum(mag, 1e-9), DENOISE_FLOOR)
    gain = smooth3(smooth3(gain, 0), 1)   # smooth over time and frequency
    return istft(spec * gain, len(audio)).astype(np.float32), source


def lowcut(audio: np.ndarray, cutoff: float) -> np.ndarray:
    """Low-cut (high-pass) filter: takes away the rumble, hum and boom below `cutoff` Hz that the
    robot's head adds, which hold no words but are the loudest part of the recording - Whisper
    then hears the vowels and consonants (300-4000 Hz) better. Same slope as a 2nd-order
    Butterworth (12 dB per octave: -3 dB at the cutoff, -12 dB an octave below), but with no
    phase shift (done on the whole recording's spectrum at once)."""
    if cutoff <= 0 or len(audio) < 2:
        return audio
    spec = np.fft.rfft(audio)
    f = np.fft.rfftfreq(len(audio), 1 / SAMPLE_RATE)
    gain = 1 / np.sqrt(1 + (cutoff / np.maximum(f, 1e-3)) ** 4)
    return np.fft.irfft(spec * gain, n=len(audio)).astype(np.float32)


def clean_audio(audio: np.ndarray, noise: np.ndarray = None, folder: Path = None) -> np.ndarray:
    """The recording as Whisper should hear it: noise filter, then low-cut. Saved as
    folder/last_recording_clean.wav when either one is on."""
    if not len(audio):
        return audio
    if not args.no_denoise:
        t0 = time.time()
        audio, source = denoise(audio, noise)
        print(f"  denoise: noise profile from {source}"
              + (f" ({len(noise) / SAMPLE_RATE:.2f}s clip)" if source == "room" else "")
              + f", {time.time() - t0:.2f}s")
    audio = lowcut(audio, args.lowcut)
    if folder and (not args.no_denoise or args.lowcut > 0):  # what Whisper actually hears
        Path(folder, "last_recording_clean.wav").write_bytes(to_wav(audio, SAMPLE_RATE))
    return audio


def keep_prompt(result: dict, folder: Path = None):
    """When the robot answered this recording, keep a copy of it as last_prompt.wav (and
    last_prompt_clean.wav): the next noise that starts a recording overwrites last_recording.wav,
    but these stay until it answers again. folder: the robot's recordings folder (None = off)."""
    if not folder or not result.get("reply"):
        return
    for name in ("", "_clean"):
        src = Path(folder, f"last_recording{name}.wav")
        if name and args.no_denoise and args.lowcut <= 0:
            continue   # no clean version was made for this recording; an old one may be lying there
        if src.exists():
            shutil.copyfile(src, Path(folder, f"last_prompt{name}.wav"))


# ---------------------------------------------------------------- speech-to-text (Whisper)

def transcribe(audio: np.ndarray) -> dict:
    t0 = time.time()
    with model_lock:
        result = model.transcribe(
            audio,
            language=args.language,          # None = auto-detect
            fp16=torch.cuda.is_available(),
            condition_on_previous_text=False,
        )
    return {
        "text": result["text"].strip(),
        "language": result.get("language"),
        "seconds_audio": round(len(audio) / SAMPLE_RATE, 2),
        "seconds_stt": round(time.time() - t0, 2),
    }


def heard_name(robot: Robot, text: str) -> bool:
    """True if Whisper's text contains one of the robot's wake words (e.g. "Hey Happy, ...")."""
    return any(w in robot.wake_words for w in re.findall(r"[a-z]+", text.lower()))


# ---------------------------------------------------------------- long-term memory

def read_memories(robot: Robot) -> list:
    """The "- fact" lines of the robot's memory file. Read on every request, so hand edits apply at once."""
    if not robot.memory:
        return []
    try:
        lines = Path(robot.memory).read_text(encoding="utf-8").splitlines()
    except OSError:
        return []
    return [l.strip()[2:].strip() for l in lines if l.strip().startswith("- ")]


def remember(robot: Robot, facts: list) -> list:
    """Append new facts to the robot's memory file (skips exact duplicates). Returns what was saved."""
    if not robot.memory:
        return []
    saved = []
    with robot.memory_lock:
        known = {m.lower() for m in read_memories(robot)}
        path = Path(robot.memory)
        new_file = not path.exists()
        path.parent.mkdir(parents=True, exist_ok=True)   # a robot without a folder yet
        with path.open("a", encoding="utf-8") as f:
            if new_file:
                f.write(f"# What {robot.title} remembers\n\nOne fact per line, starting with \"- \". "
                        f"Edit or delete lines freely; {robot.title} reads this file on every answer.\n\n")
            for fact in facts:
                fact = " ".join(fact.split())
                if fact and fact.lower() not in known:
                    f.write(f"- {fact}\n")
                    known.add(fact.lower())
                    saved.append(fact)
    return saved


def system_prompt(robot: Robot, settings: dict = None) -> str:
    prompt = robot.personality + body_rules(robot)
    if settings and not args.no_settings:
        listed = "\n".join(f"- {k} = {num(v)} ({num(lo)}-{num(hi)}): {SETTING_HELP.get(k, '')}".rstrip(": ")
                           for k, (v, lo, hi) in settings.items())
        prompt += SETTINGS_RULES.format(settings=listed)
    if not robot.memory:
        return prompt
    memories = read_memories(robot)
    listed = "\n".join(f"- {m}" for m in memories) if memories else "(nothing yet)"
    return prompt + MEMORY_RULES.format(memories=listed)


# ---------------------------------------------------------------- the brain (LM Studio)

def ask_llm(robot: Robot, text: str, settings: dict = None, photos: list = None) -> dict:
    """Send what the person said to Gemma in LM Studio (OpenAI-compatible API), with the robot's
    personality, memory and conversation so far.
    settings: the robot's current settings (name -> (value, low, high)), so it can change them;
    None = the ones it reported last.
    photos: JPEG photos from the robot's camera to look at with the text (the model must take images),
    as [(place, jpeg)]: one with place "" = "what do you see?"; several = "look around", with places
    "left" / "ahead" / "right"."""
    settings = settings if settings is not None else robot.settings
    content = text
    sources = []
    t0 = time.time()
    if robot.library and not photos:
        try:
            found = robot.library.search(text)
        except Exception as e:   # the documents are an extra: without them the robot still answers
            print(f"  (documents not searched: {e})")
            found = []
        if found:
            content = documents.with_passages(text, found, robot.title)
            sources = [{k: p[k] for k in ("file", "page", "score")} for p in found]
            print(f"  docs   : {', '.join(f'{p['file']} p{p['page']} ({p['score']})' for p in found)} "
                  f"in {time.time() - t0:.2f}s")
    if photos:
        if len(photos) == 1 and not photos[0][0]:
            note = LOOK_NOTE
        elif len(photos) == 1:
            note = LOOK_AHEAD_NOTE
        else:
            note = LOOK_AROUND_NOTE.format(places=", ".join(PHOTO_PLACES.get(p, p) for p, _ in photos))
        content = [{"type": "text", "text": text + note}] + \
                  [{"type": "image_url",
                    "image_url": {"url": "data:image/jpeg;base64," + base64.b64encode(jpeg).decode("ascii")}}
                   for _, jpeg in photos]
    with robot.history_lock:
        messages = [{"role": "system", "content": system_prompt(robot, settings)}] + robot.history + \
                   [{"role": "user", "content": content}]
    payload = {
        "model": args.lm_model,
        "messages": messages,
        "max_tokens": 200,
        "temperature": 0.7,
        "reasoning_effort": "none",   # Gemma "thinks" by default; off = faster, short spoken answers
    }
    req = urllib.request.Request(
        args.lm_url, data=json.dumps(payload).encode("utf-8"),
        headers={"Content-Type": "application/json"}, method="POST")
    try:
        with urllib.request.urlopen(req, timeout=300) as r:  # first call loads the model: slow
            data = json.load(r)
    except urllib.error.HTTPError as e:   # LM Studio answered, but refused (e.g. a model without images)
        detail = e.read().decode("utf-8", "replace")[:300]
        return {"reply": "", "llm_error": f"LM Studio refused the request ({e.code}): {detail}"}
    except urllib.error.URLError as e:
        return {"reply": "", "llm_error": f"LM Studio not reachable at {args.lm_url}: {e}. "
                                          "Is the server running? (lms server start)"}
    raw = (data["choices"][0]["message"].get("content") or "").strip()
    facts = REMEMBER_TAG.findall(raw)
    moves = head_moves(HEAD_TAG.findall(raw)) if "head" in robot.body else []
    if "head" not in robot.body and "dance" in robot.body and (DANCE_TAG.search(raw) or HEAD_TAG.search(raw)):
        moves = ["dance"]
    changes = setting_changes(SET_TAG.findall(raw), settings) if settings and not args.no_settings else []
    reply = UNCLOSED_TAG.sub("", SET_TAG.sub("", HEAD_TAG.sub("", DANCE_TAG.sub("", REMEMBER_TAG.sub("", raw))))).strip()   # never speak the tags
    if not moves and not args.no_head:
        if "head" in robot.body:
            moves = head_moves_from_request(text)
        elif "dance" in robot.body and not photos and DANCE_REQUEST.search(text):
            moves = ["dance"]
        if moves:
            print("  (no move tag from the model; using the moves from what you said)")
    saved = remember(robot, facts)

    # the history keeps the head tag, so the model sees itself using it (and keeps doing so)
    move_tag = "\n[DANCE]" if moves == ["dance"] else f"\n[HEAD: {', '.join(moves)}]" if moves else ""
    remembered_reply = reply + move_tag \
                              + (f"\n[SET: {', '.join(changes)}]" if changes else "")
    with robot.history_lock:
        # document passages and photos aren't kept (too big to send every time): only that there was a photo
        looked = "" if not photos else " [you looked with your camera]" if len(photos) == 1 \
            else " [you turned your head and looked around with your camera]"
        robot.history.extend([{"role": "user", "content": text + looked},
                              {"role": "assistant", "content": remembered_reply}])
        del robot.history[:-2 * args.history]   # keep the last N exchanges
    result = {"reply": reply, "seconds_llm": round(time.time() - t0, 2)}
    if sources:
        result["sources"] = sources
    if moves:
        result["head"] = moves
        print(f"  head   : {', '.join(moves)}")
    if changes:
        result["set"] = changes
        print(f"  set    : {', '.join(changes)}")
    if saved:
        result["remembered"] = saved
        for fact in saved:
            print(f"  memory : {fact}")
    return result


def cut_off_head(jpeg: bytes) -> tuple:
    """Asks Gemma if someone's head is cut off at an edge of the photo (about 1 s). Returns
    (up, left) like faces.offsets: CUT_OFF_OFFSET towards that edge, (0, 0) = no, or Gemma can't tell."""
    payload = {
        "model": args.lm_model,
        "messages": [{"role": "user", "content": [
            {"type": "text", "text": CUT_OFF_QUESTION},
            {"type": "image_url",
             "image_url": {"url": "data:image/jpeg;base64," + base64.b64encode(jpeg).decode("ascii")}}]}],
        "max_tokens": 5,
        "temperature": 0,
        "reasoning_effort": "none",
    }
    req = urllib.request.Request(
        args.lm_url, data=json.dumps(payload).encode("utf-8"),
        headers={"Content-Type": "application/json"}, method="POST")
    try:
        with urllib.request.urlopen(req, timeout=CUT_OFF_TIMEOUT_S) as r:
            answer = (json.load(r)["choices"][0]["message"].get("content") or "").lower()
    except (OSError, ValueError, LookupError) as e:   # the photo is used as it is
        print(f"  (Gemma can't check the photo for a cut-off head: {e})")
        return 0.0, 0.0
    d = CUT_OFF_OFFSET
    return {"top": (d, 0.0), "bottom": (-d, 0.0), "left": (0.0, d), "right": (0.0, -d)}.get(
        answer.strip(' \n".'), (0.0, 0.0))


# ---------------------------------------------------------------- text-to-speech (Kokoro)

def tts_pipeline(voice: str):
    """Kokoro for this voice's language (its first letter: a = American, b = British, ...).
    Loaded on first use; call with tts_lock held."""
    lang = voice[0]
    if lang not in tts:
        from kokoro import KPipeline   # imported here so --no-tts works without Kokoro installed
        print(f"Loading Kokoro for voice '{voice}' on cpu ...")
        # On the CPU: the small model is fast enough there, and the graphics memory stays free for the LLM.
        tts[lang] = KPipeline(lang_code=lang, repo_id="hexgrad/Kokoro-82M", device="cpu")
    return tts[lang]


SENTENCE_SPLIT = r"(?<=[.!?])\s+|\n+"   # Kokoro speaks each sentence separately...
SENTENCE_GAP_S = 0.35                      # ...with this much silence between them


def speak(text: str, rate: int = SAMPLE_RATE, voice: str = None, speed: float = None) -> np.ndarray:
    """Turn text into speech. Returns float audio at `rate` Hz, normalised to ~90% volume."""
    if not text or tts is None:
        return np.zeros(0, dtype=np.float32)
    voice = voice or args.voice
    with tts_lock:
        try:
            parts = [a.numpy() for _, _, a in tts_pipeline(voice)(text, voice=voice, speed=speed or args.speed,
                                                                  split_pattern=SENTENCE_SPLIT)]
        except Exception as e:
            if voice == args.voice:
                raise
            # e.g. a voice in robot.json that isn't downloaded and there's no internet: speak anyway
            print(f"  voice '{voice}' failed ({type(e).__name__}: {e}); using '{args.voice}'")
            parts = [a.numpy() for _, _, a in tts_pipeline(args.voice)(text, voice=args.voice,
                                                                       speed=speed or args.speed,
                                                                       split_pattern=SENTENCE_SPLIT)]
    if not parts:
        return np.zeros(0, dtype=np.float32)
    # a clear pause after every sentence: natural, and the robot listens in it (you can interrupt it)
    gap = np.zeros(int(SENTENCE_GAP_S * TTS_RATE), dtype=np.float32)
    audio = np.concatenate([x for p in parts for x in (p, gap)][:-1]).astype(np.float32)
    peak = float(np.max(np.abs(audio)))
    if peak > 0:
        audio *= 0.9 / peak
    pad = np.zeros(int(0.05 * TTS_RATE), dtype=np.float32)   # 50 ms of silence: no click at the start
    return resample(np.concatenate([pad, audio, pad]), TTS_RATE, rate)


# ---------------------------------------------------------------- HTTP

class Handler(BaseHTTPRequestHandler):
    # give up on a client that stops sending mid-upload (e.g. the robot lost Wi-Fi),
    # instead of keeping a thread waiting for the rest forever
    timeout = 30

    def _send(self, code: int, body: bytes, ctype: str, headers: dict = None) -> None:
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        for k, v in (headers or {}).items():
            self.send_header(k, v)
        self.end_headers()
        self.wfile.write(body)

    def _send_json(self, code: int, obj: dict) -> None:
        self._send(code, json.dumps(obj, ensure_ascii=False).encode("utf-8"),
                   "application/json; charset=utf-8")

    def _read_body(self) -> bytes:
        length = int(self.headers.get("Content-Length", 0))
        return self.rfile.read(length) if length > 0 else b""

    def _read_json(self) -> dict:
        try:
            return json.loads(self._read_body() or b"{}")
        except json.JSONDecodeError:
            return {}

    def _read_audio(self, robot: Robot):
        """Returns float audio at 16 kHz, or sends an error and returns None."""
        data = self._read_body()
        if not data:
            self._send_json(400, {"error": "empty body"})
            return None
        ctype = (self.headers.get("Content-Type") or "").lower()
        is_wav = "wav" in ctype or data[:4] == b"RIFF"
        try:
            audio = wav_to_float(data) if is_wav else pcm16_to_float(data)
        except Exception as e:
            self._send_json(400, {"error": f"bad audio: {e}"})
            return None
        # X-Robot-Noise: N = the first N samples are room noise without speech (ESP32)
        noise = None
        try:
            noise_n = int(self.headers.get("X-Robot-Noise") or 0)
        except ValueError:
            noise_n = 0
        if not is_wav and 0 < noise_n < len(audio):
            noise, audio = audio[:noise_n], audio[noise_n:]
        if robot.recordings:  # keep the last recording so you can listen to what the mic heard
            Path(robot.recordings, "last_recording.wav").write_bytes(to_wav(audio, SAMPLE_RATE))
        return clean_audio(audio, noise, robot.recordings)

    def _robot(self, name: str = None):
        """The robot this request is for: `name`, else the X-Robot-Name header, else Happy.
        Sends an error and returns None for a name that isn't allowed."""
        robot = get_robot(name or self.headers.get("X-Robot-Name"))
        if robot is None:
            self._send_json(400, {"error": "robot name: 1-32 of a-z, 0-9, - and _"})
            return None
        reported = self.headers.get("X-Robot-Body")   # older firmware sends none: keep what we expect
        if reported is not None and parse_body(reported) != robot.body:
            robot.body = parse_body(reported)
            print(f"[{robot.name}] body: {', '.join(sorted(robot.body)) or 'only listens and talks'}")
        return robot

    def _robot_settings(self, robot: Robot) -> dict:
        """The settings the robot sent with this request (X-Robot-Settings); remembered for /chat."""
        found = parse_robot_settings(self.headers.get("X-Robot-Settings"))
        if found:
            robot.settings = found
        return found

    def _hear_and_answer(self, robot: Robot, audio: np.ndarray, need_name: bool = False,
                         settings: dict = None) -> dict:
        """Whisper + LM Studio. Prints the conversation to the console/log.
        need_name: hands-free recording, only answer if the wake word was heard.
        settings: the robot's current settings, or None for the last ones it reported."""
        if len(audio) < SAMPLE_RATE // 4:
            return {"text": "", "reply": "", "note": "audio too short"}
        peak = float(np.max(np.abs(audio)))
        result = transcribe(audio)
        result["peak"] = round(peak, 3)
        who = self.headers.get("Cf-Connecting-IP") or self.client_address[0]
        print(f"[{robot.name} {who}] {result['seconds_audio']}s audio, peak {peak:.3f}, "
              f"stt {result['seconds_stt']}s")
        print(f"  you    : {result['text']}")
        me = f"  {robot.name:<7}:"   # "  happy  :", "  furby  :"
        if need_name and result["text"] and not heard_name(robot, result["text"]):
            result["ignored"] = True
            print("  (ignored: no wake word)")
            return result
        has = robot.body
        if result["text"] and CLEAR_DISPLAY.search(result["text"]):
            if "display" not in has:
                result.update(reply=NO_DISPLAY_REPLY)
                print(f"{me} {NO_DISPLAY_REPLY}")
                return result
            # a fixed command, no AI needed: the robot hides everything and shows its plain face
            result.update(reply=CLEAR_DISPLAY_REPLY, show="clear")
            print(f"{me} {CLEAR_DISPLAY_REPLY}  (display: clear)")
            return result
        bars = bar_display_command(result["text"])
        if bars:
            # a fixed command, no AI needed: the robot shows or hides its signal / level bars,
            # the heard text or the help page
            show, reply = bars
            if "display" not in has:   # nothing to show it on: say it instead, if it can be said
                result.update(reply=spoken_help(robot) if show == "help" else NO_DISPLAY_REPLY)
                print(f"{me} {result['reply']}  (no display)")
                return result
            result.update(reply=reply, show=show)
            print(f"{me} {reply}  (display: {show})")
            return result
        # without a camera or a display, the AI answers these itself: it knows it can't see, and its settings
        if "camera" in has and result["text"] and LOOK_AROUND_COMMAND.search(result["text"]):
            # a fixed command, no AI yet: the robot says "Let me look around.", turns its head and
            # sends a photo from each direction to /see
            robot.look_question = result["text"]
            result.update(reply=LOOK_AROUND_REPLY, show="look_around")
            print(f"{me} {LOOK_AROUND_REPLY}  (camera: look around)")
            return result
        if "camera" in has and result["text"] and LOOK_COMMAND.search(result["text"]):
            # a fixed command, no AI yet: the robot says "Let me look.", then sends a photo to /see
            robot.look_question = result["text"]
            result.update(reply=LOOK_REPLY, show="see")
            print(f"{me} {LOOK_REPLY}  (camera: take a photo)")
            return result
        if "display" in has and result["text"] and SHOW_SETTINGS.search(result["text"]):
            # a fixed command, no AI needed: the robot draws its settings instead of the face
            result.update(reply=SHOW_SETTINGS_REPLY, show="settings")
            print(f"{me} {SHOW_SETTINGS_REPLY}  (settings on the display)")
            return result
        if result["text"] and not args.no_llm:
            result.update(ask_llm(robot, result["text"], settings))
            print(f"{me} {result.get('reply') or result.get('llm_error')}")
        return result

    def _allowed(self) -> bool:
        """Requests from the home network are always fine. From the internet (the Cloudflare Tunnel)
        they need X-Robot-Key = robot_key.txt; without a key file they're all refused."""
        if not from_internet(self):
            return True
        sent = (self.headers.get("X-Robot-Key") or "").encode("utf-8")
        if robot_key and hmac.compare_digest(sent, robot_key.encode("utf-8")):
            return True
        who = self.headers.get("Cf-Connecting-IP") or self.client_address[0]
        print(f"[{who}] refused {self.command} {self.path}: "
              + ("wrong or missing X-Robot-Key" if robot_key else f"no key file ({args.key_file})"))
        self._send_json(403, {"error": "forbidden"})
        return False

    # --- routes ---

    def do_GET(self):
        url = urllib.parse.urlsplit(self.path)
        query = urllib.parse.parse_qs(url.query)
        # /health stays open, so you can test the tunnel from a browser; it shows no private data
        if url.path != "/health" and not self._allowed():
            return
        if url.path == "/health":
            self._send_json(200, {"ok": True, "model": args.model,
                                  "cuda": torch.cuda.is_available(),
                                  "llm": None if args.no_llm else args.lm_model,
                                  "voice": None if tts is None else args.voice,
                                  "robots": sorted(robots)})
            return
        if url.path not in ("/memory", "/settings", "/documents"):
            return self._send_json(404, {"error": "not found"})
        robot = self._robot((query.get("robot") or [None])[0])   # e.g. /memory?robot=furby
        if robot is None:
            return
        if url.path == "/memory":
            self._send_json(200, {"robot": robot.name, "file": robot.memory or None,
                                  "memories": read_memories(robot)})
        elif url.path == "/documents":
            if robot.library is None:
                return self._send_json(503, {"error": "documents are off (--no-documents)"})
            answer = {"robot": robot.name, **robot.library.status()}
            question = (query.get("q") or [""])[0].strip()
            if question:   # what it finds, also what's below the minimum score: to tune --doc-min-score
                try:
                    answer.update(min_score=args.doc_min_score, found=robot.library.rank(question))
                except Exception as e:
                    return self._send_json(503, {"error": f"can't search: {e}"})
            self._send_json(200, answer)
        else:
            self._send_json(200, {"robot": robot.name, "body": sorted(robot.body),
                                  "settings": {k: {"value": v, "min": lo, "max": hi}
                                               for k, (v, lo, hi) in robot.settings.items()},
                                  "note": "as the robot last reported them; it sends them with every recording"})

    def do_POST(self):
        if not self._allowed():
            return
        routes = {"/talk": self._talk, "/see": self._see, "/face": self._face, "/stt": self._stt,
                  "/chat": self._chat, "/say": self._say}
        route = routes.get(self.path)
        if route:
            return route()
        self._send_json(404, {"error": "use POST /talk, /see, /face, /stt, /chat or /say"})

    def _stt(self):
        robot = self._robot()
        audio = robot and self._read_audio(robot)
        if audio is not None:
            result = self._hear_and_answer(robot, audio)
            keep_prompt(result, robot.recordings)
            self._send_json(200, result)

    def _talk(self):
        robot = self._robot()
        audio = robot and self._read_audio(robot)
        if audio is None:
            return
        need_name = self.headers.get("X-Robot-Wake") == "1" and bool(robot.wake_words)
        # robot firmware without settings sends none: then don't offer the AI any settings
        result = self._hear_and_answer(robot, audio, need_name, self._robot_settings(robot))
        keep_prompt(result, robot.recordings)
        reply = result.get("reply") or ""
        if not reply and result.get("llm_error"):
            reply = "Sorry, my brain is not answering right now."
        self._send_speech(robot, result, reply)

    def _send_speech(self, robot: Robot, result: dict, reply: str):
        """Speaks `reply` and sends it with the X-Robot-* headers (the answer to /talk and /see)."""
        t0 = time.time()
        speech = speak(reply, voice=robot.voice, speed=robot.speed)
        if len(speech):
            print(f"  voice  : {len(speech) / SAMPLE_RATE:.1f}s of speech in {time.time() - t0:.2f}s")
        q = lambda s: urllib.parse.quote(s or "", safe=" ,.!?'")
        # 200 with an empty body = nothing to say (e.g. Whisper heard nothing)
        self._send(200, float_to_pcm16(speech), "audio/L16; rate=16000; channels=1",
                   {"X-Robot-Text": q(result.get("text")), "X-Robot-Reply": q(reply),
                    "X-Robot-Head": ",".join(result.get("head") or []),
                    "X-Robot-Set": ",".join(result.get("set") or []),
                    "X-Robot-Show": result.get("show") or "",
                    "X-Robot-Ignored": "1" if result.get("ignored") else "0"})

    def _see(self):
        """The photo the robot took after "what do you see?", or the photos after "look around"
        (the JPEGs one after the other, X-Robot-Photos: "left=31234,ahead=29876,right=33012" = where
        each was taken and how many bytes it is): Gemma looks at them and answers."""
        robot = self._robot()
        if robot is None:
            return
        body = self._read_body()
        photos = split_photos(body, self.headers.get("X-Robot-Photos"))
        if photos is None:
            return self._send_json(400, {"error": "send JPEG photos (Content-Type: image/jpeg; several: "
                                                  "one after the other, with X-Robot-Photos: place=bytes,...)"})
        if robot.recordings:   # keep them, to see what the robot saw
            for place, jpeg in photos:
                Path(robot.recordings, f"last_photo{'_' + place if place else ''}.jpg").write_bytes(jpeg)
        question = robot.look_question or ("Where are you?" if photos[0][0] else "What do you see?")
        who = self.headers.get("Cf-Connecting-IP") or self.client_address[0]
        listed = ", ".join(f"{p or 'photo'} {len(j) // 1024} KB" for p, j in photos)
        print(f"[{robot.name} {who}] {listed}\n  you    : {question}")
        result = {"text": ""}   # no new words heard: the robot keeps its "heard" log as it is
        if args.no_llm:
            result["llm_error"] = "--no-llm"
        else:
            result.update(ask_llm(robot, question, {}, photos=photos))   # {}: no setting changes from a photo
        print(f"  {robot.name:<7}: {result.get('reply') or result.get('llm_error')}")
        self._send_speech(robot, result, result.get("reply") or LOOK_FAILED)

    def _face(self):
        """One photo of "what do you see?" or "look around": is there a face too close to an
        edge (or a body with its head outside the photo), and how far is it from the middle? The robot then moves its head and takes the photo again."""
        robot = self._robot()
        if robot is None:
            return
        jpeg = self._read_body()
        if jpeg[:2] != b"\xff\xd8":
            return self._send_json(400, {"error": "send a JPEG photo (Content-Type: image/jpeg)"})
        t0 = time.time()
        face, left = None, 0.0
        try:
            face = faces.find_face(jpeg)
        except Exception as e:   # e.g. OpenCV isn't installed: Gemma can still see a cut-off head
            print(f"  (face detector failed: {type(e).__name__}: {e})")
        if face:
            (off, left), by = faces.offsets(*face), "YuNet"
        else:
            (off, left), by = (0.0, 0.0) if args.no_llm else cut_off_head(jpeg), "Gemma"
            if off >= 0 and not left:   # the last resort: only a body? Its shoulders tell where the head must be
                try:
                    head = faces.find_head(jpeg)
                except Exception as e:   # e.g. ONNX Runtime or the model file is missing
                    print(f"  (body detector failed: {type(e).__name__}: {e})")
                    head = None
                up, side = faces.offsets(*head) if head else (0.0, 0.0)
                # Gemma only knows "it's above": the shoulders tell how far. If they disagree, Gemma wins.
                if head and (up > 0 or not off):
                    off, left, by, face = up, side, "the shoulders", head
        answer = (f"{off:+.2f}" + (f",{left:+.2f}" if left else "")) if off or left else "ok" if face else "none"
        print(f"[{robot.name}] face   : {answer}"
              + (f" (found by {by}; + = above the middle, 2nd number + = to the left)" if off or left else "")
              + f" in {time.time() - t0:.2f}s")
        body = json.dumps({"face": answer, "top": face and round(face[0], 2),
                           "bottom": face and round(face[1], 2), "left": face and round(face[2], 2),
                           "right": face and round(face[3], 2)}).encode("utf-8")
        self._send(200, body, "application/json; charset=utf-8", {"X-Robot-Face": answer})

    def _chat(self):
        req = self._read_json()   # {"text": "...", "robot": "furby"} (no robot = Happy)
        text = (req.get("text") or "").strip()
        if not text:
            return self._send_json(400, {"error": 'send JSON like {"text": "hello"}'})
        robot = self._robot(req.get("robot"))
        if robot is None:
            return
        result = {"robot": robot.name, "text": text, **ask_llm(robot, text)}
        print(f"[{robot.name}] chat\n  you    : {text}\n  {robot.name:<7}: "
              f"{result.get('reply') or result.get('llm_error')}")
        self._send_json(200, result)

    def _say(self):
        req = self._read_json()
        text = (req.get("text") or "").strip()
        if not text:
            return self._send_json(400, {"error": 'send JSON like {"text": "hello"}'})
        if tts is None:
            return self._send_json(503, {"error": "text-to-speech is off (--no-tts)"})
        robot = self._robot(req.get("robot"))
        if robot is None:
            return
        if req.get("chat"):
            text = ask_llm(robot, text).get("reply") or "Sorry, my brain is not answering right now."
        print(f"[{robot.name}] say    : {text}")
        self._send(200, to_wav(speak(text, TTS_RATE, robot.voice, robot.speed), TTS_RATE), "audio/wav")

    def log_message(self, fmt, *a):  # keep the console quiet; we print our own lines
        pass


class Server(ThreadingHTTPServer):
    # On Windows, address reuse lets a second copy bind the same port and silently
    # steal requests from the first one. Fail loudly instead.
    allow_reuse_address = False


def main():
    global model, tts, args, robot_key, embedder
    p = argparse.ArgumentParser(description="Robots: Whisper + LM Studio + Kokoro server")
    p.add_argument("--model", default="large-v3-turbo",
                   help="Whisper model: tiny, base, small, medium, large-v3, large-v3-turbo (= turbo; .en = English-only)")
    p.add_argument("--language", default="en", help="e.g. en, hu, de; 'auto' to detect")
    p.add_argument("--host", default="0.0.0.0")
    p.add_argument("--port", type=int, default=8000)
    p.add_argument("--save-dir", default=".",
                   help="where to write last_recording.wav, in a folder per robot ('' to disable)")
    p.add_argument("--lm-url", default="http://127.0.0.1:1234/v1/chat/completions",
                   help="LM Studio (127.0.0.1, not localhost: Windows tries IPv6 first, which costs 2 s per answer)")
    p.add_argument("--lm-model", default="google/gemma-4-26b-a4b-qat",
                   help="model id from: curl.exe http://localhost:1234/v1/models")
    p.add_argument("--robots-dir", default=str(DEFAULT_ROBOTS_DIR),
                   help="one folder per robot: personality.md, memory.md, robot.json, secrets.h")
    p.add_argument("--history", type=int, default=6, help="how many past exchanges each robot remembers")
    p.add_argument("--no-memory", action="store_true", help="no long-term memory (memory.md) for any robot")
    p.add_argument("--no-documents", action="store_true",
                   help="don't answer from the files in robots/<name>/documents/")
    p.add_argument("--embed-model", default="text-embedding-nomic-embed-text-v1.5",
                   help="LM Studio's embedding model for the document search")
    p.add_argument("--doc-passages", type=int, default=4,
                   help="how many document passages Gemma gets at most (more = slower answers)")
    p.add_argument("--doc-min-score", type=float, default=0.70,
                   help="how well a passage must fit the question; higher = documents are used less often")
    p.add_argument("--no-llm", action="store_true", help="speech-to-text only, skip LM Studio")
    p.add_argument("--no-head", action="store_true", help="don't tell the robots what their bodies can do (head, camera, ...)")
    p.add_argument("--no-settings", action="store_true",
                   help="don't let the robots change their settings (volume, pause, ...) by voice")
    p.add_argument("--voice", default="af_heart",
                   help="Kokoro voice, e.g. af_heart, af_bella, am_michael, bm_george, am_puck "
                        "(a robot's robot.json can choose another)")
    p.add_argument("--speed", type=float, default=1.0, help="speaking speed, e.g. 0.9 or 1.2 (robot.json too)")
    p.add_argument("--no-tts", action="store_true", help="don't load Kokoro (no /talk speech, no /say)")
    p.add_argument("--no-denoise", action="store_true",
                   help="send the recording to Whisper as it is, without the noise filter")
    p.add_argument("--denoise-strength", type=float, default=1.5,
                   help="how hard the noise filter works: 1 = remove the measured noise, "
                        "higher = more (cleaner but can dull the words), e.g. 1.0-2.5")
    p.add_argument("--lowcut", type=float, default=200,
                   help="low-cut filter before Whisper: takes away the boom below this many Hz "
                        "(0 = off)")
    p.add_argument("--key-file", default=str(DEFAULT_KEY_FILE),
                   help="secret the robot must send (X-Robot-Key) on requests from the internet "
                        "(Cloudflare Tunnel); without this file those requests are refused")
    args = p.parse_args()
    try:
        robot_key = Path(args.key_file).read_text(encoding="utf-8").strip()
    except OSError:
        robot_key = ""
    print(f"Internet requests: {'need the key in ' + args.key_file if robot_key else 'refused (no key file)'}")
    if args.language == "auto":
        args.language = None

    if not args.no_documents and not args.no_llm:
        embedder = documents.Embedder(args.lm_url, args.embed_model)

    # every robot with a folder, loaded now so the log shows them all (others are added when they talk)
    found = sorted(d.name for d in Path(args.robots_dir).glob("*/") if d.is_dir())
    print(f"Robots folder: {args.robots_dir}")
    for name in [DEFAULT_ROBOT, *found]:
        if get_robot(name) is None:
            print(f"  (folder '{name}' skipped: robot names use a-z, 0-9, - and _)")

    device = "cuda" if torch.cuda.is_available() else "cpu"
    print(f"Loading Whisper '{args.model}' on {device} ...")
    model = whisper.load_model(args.model, device="cpu")
    if device == "cuda":
        # openai-whisper keeps its weights in 32-bit floats even though it computes in 16-bit:
        # store them in 16-bit to halve its graphics memory (large-v3-turbo: ~3.2 GB -> ~1.6 GB),
        # leaving more room for the LLM. LayerNorms stay 32-bit: whisper runs them in 32-bit.
        # Converted on the CPU, so the 32-bit copy never takes graphics memory.
        for m in model.modules():
            if not isinstance(m, torch.nn.LayerNorm):
                for p in m.parameters(recurse=False):
                    p.data = p.data.half()
        model = model.to(device)

    if not args.no_tts:
        tts = {}
        for robot in robots.values():
            speak("Hello.", voice=robot.voice)   # loads Kokoro and warms it up, so the first answer isn't slow

    if not args.no_llm:
        print(f"LLM: {args.lm_model} at {args.lm_url}")
        for robot in robots.values():
            if robot.memory:
                print(f"Memory of {robot.name}: {robot.memory} ({len(read_memories(robot))} facts)")
    try:
        server = Server((args.host, args.port), Handler)
    except OSError as e:
        raise SystemExit(f"Port {args.port} is busy ({e}). Is another stt_server.py already running?")
    if embedder:   # only now, so a second copy that can't get the port never touches the index
        documents.watch(lambda: [r.library for r in list(robots.values())])
    print(f"Listening on http://{args.host}:{args.port}  (POST /talk /see /face /stt /chat /say, GET /health /memory /settings /documents)")
    server.serve_forever()


if __name__ == "__main__":
    main()
