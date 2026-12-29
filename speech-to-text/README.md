# Happy: hearing and thinking (speech-to-text)

How to install and test Happy's ears (Whisper) and brain (Gemma in LM Studio), one step at a time:

```
 ESP32-S3 (body)                              Windows PC (brain)
 ───────────────                              ──────────────────
 "Happy, ..."
 INMP441 mic ──── 16 kHz audio over Wi-Fi ──► stt_server.py  POST /talk
                                                 1. Whisper     speech -> text    ◄── this guide
                                                 2. Gemma       text -> answer    ◄── this guide (LM Studio, port 1234)
                                                 3. Kokoro      answer -> speech  (text-to-speech guide)
 MAX98357A speaker ◄──── spoken answer ──────────┘
```

This folder has all the code: one server and one ESP32 sketch handle hearing, thinking and talking.
For Happy's **voice** (Kokoro and the speaker), follow this guide first, then the
[text-to-speech guide](../text-to-speech/README.md).

Each step ends with a **Test**. Don't move on until the test passes: when something breaks
later, you'll know the earlier parts are fine.

Run all commands in **PowerShell** (Start menu → "PowerShell"), not in the old Command Prompt.

## Files

| File | What it does |
|------|--------------|
| `brain/stt_server.py` | The PC server: Whisper + LM Studio + Kokoro |
| `brain/documents.py` | Finds the passages in your own documents that fit a question (Step 9) |
| `brain/faces.py` | Finds faces at the edge of a camera photo (with `face_detection_yunet_2023mar.onnx`), or where the head of a body must be (`pose_rtmo-s_640x640.onnx`) |
| `brain/requirements.txt` | Python packages for the server |
| `brain/start_happy.ps1` | Starts LM Studio's server, then `stt_server.py`, and logs to `brain/logs/stt_server.log` |
| `brain/install_autostart.ps1` | Makes Windows run `start_happy.ps1` 30 s after every start-up |
| `firmware/libraries/RobotCore/` | What all robots share: listening, speaking, Wi-Fi, camera, voice settings |
| `firmware/happy/` | Happy's sketch: its pins, face on the OLED, and servos |
| `firmware/furby/` | Furby's sketch: its pins, cam motor, and touch switches (Step 12) |
| `robots/happy/personality.md` | Happy's character. Gemma reads it before every answer |
| `robots/happy/memory.md` | What Happy has learned from you. Gemma reads it before every answer, and Happy adds to it |
| `robots/happy/documents/` | Optional: your PDF, text and Markdown files that Happy can answer from (Step 9) |
| `robots/happy/secrets.h` | Happy's Wi-Fi and PC address for the firmware (from `firmware/secrets.example.h`) |
| `robots/happy/robot.json` | Optional: Happy's wake words and voice |
| `robots/furby/...` | The same for a second robot named Furby (Step 12) |
| `brain/robot_key.txt` | The secret for using the robots away from home (Step 11) |

## What you need first

- The robot is wired as in the main [README](../README.md), and `mic_test` and `amp_test` both pass.
  At minimum you need the ESP32-S3, the INMP441 mic and the MAX98357A amp with a speaker.
- A Windows PC with an Nvidia graphics card. It also works without one, just much slower.
- LM Studio with the Gemma model downloaded (see pinter.org/archives/17888 and /18014).
- Arduino IDE with the "esp32 by Espressif Systems" boards package, version 4.0.0 or newer.
- The PC and the ESP32 on the **same Wi-Fi network**. (To take Happy elsewhere, e.g. on your
  phone's hotspot, see Step 11 once everything works at home.)

---

## Step 1: Install Python 3.12

```powershell
winget install Python.Python.3.12
```

Close PowerShell and open a new window so it picks up the new install.

**Test:**
```powershell
py -3.12 --version
```
Expected: `Python 3.12.x`

> Always use `py -3.12`, not `python`. On many Windows PCs, `python` opens the Microsoft Store
> instead of running Python.

## Step 2: Create a virtual environment and install PyTorch with GPU support

The packages go into a virtual environment in `brain\.venv`, not into the global Python. That keeps
them from clashing with other programs that use Python, such as FreeCAD.

```powershell
cd D:\_Laci\_Current\Projects\Git\AI\ai-happy-robot\speech-to-text\brain
py -3.12 -m venv .venv
```

From now on, run Python as `.venv\Scripts\python.exe` from the `brain` folder. Or activate the
environment once per PowerShell window with `.venv\Scripts\Activate.ps1`, after which `python`
uses the environment.

PyTorch is the engine that runs Whisper and Kokoro. Install it **before** the other packages, or
pip installs a CPU-only version.

```powershell
.venv\Scripts\python.exe -m pip install torch --index-url https://download.pytorch.org/whl/cu130
```

Use the `cu130` build: RTX 50-series cards (compute capability 12.0 / sm_120) need it, and the
older `cu126` build fails with `CUDA error: no kernel image is available for execution on the
device`. It needs a recent Nvidia driver (CUDA 13 capable).

**Test:**
```powershell
.venv\Scripts\python.exe -c "import torch; print(torch.__version__, torch.cuda.is_available())"
```
Expected: something like `2.x.x+cu130 True`.
If it ends with `False`, PyTorch can't see the graphics card. Update the Nvidia driver and try
again. Everything still works on the CPU, just slower.

## Step 3: Install Whisper (and Kokoro)

```powershell
cd D:\_Laci\_Current\Projects\Git\AI\ai-happy-robot\speech-to-text\brain
.venv\Scripts\python.exe -m pip install -r requirements.txt
```
This also installs Kokoro, Happy's voice, because the server loads both. The voice is covered in
the [text-to-speech guide](../text-to-speech/README.md).

**Test:**
```powershell
.venv\Scripts\python.exe -c "import whisper, kokoro, soundfile; print('all good')"
```
Expected: `all good`

Optional: the body detector's model (38 MB, too big for the repo). With it, Happy finds your head when its
camera only sees your body. Without it, only that step is skipped. In the `brain` folder:
```powershell
curl.exe -L -o rtmo.zip https://download.openmmlab.com/mmpose/v1/projects/rtmo/onnx_sdk/rtmo-s_8xb32-600e_body7-640x640-dac2bf74_20231211.zip
Expand-Archive rtmo.zip rtmo
Move-Item (Get-ChildItem rtmo -Recurse -Filter end2end.onnx).FullName pose_rtmo-s_640x640.onnx
Remove-Item rtmo, rtmo.zip -Recurse
```

## Step 4: Start LM Studio's server

LM Studio has to be open **and** its API server has to be running. These are two separate things.

Either:
- In LM Studio, open the **Developer** tab and switch **Status** to **Running**, or
- run:
  ```powershell
  & "$env:USERPROFILE\.lmstudio\bin\lms.exe" server start
  ```

**Test 1: is the server there?**
```powershell
curl.exe http://localhost:1234/v1/models
```
Expected: a list that includes `google/gemma-4-26b-a4b-qat`.
If you see "Unable to connect" or "Failed to connect", the server isn't running.

**Test 2: does Gemma answer?**
```powershell
'{"model":"google/gemma-4-26b-a4b-qat","messages":[{"role":"user","content":"Say hi in one sentence"}],"reasoning_effort":"none"}' | curl.exe http://localhost:1234/v1/chat/completions -H "Content-Type: application/json" --data-binary "@-"
```
Expected: a JSON answer with `"content": "Hi there! ..."`. The first call can take up to a
minute while the model loads.

> In PowerShell, always type `curl.exe`. Plain `curl` is a PowerShell alias for a different
> command that doesn't understand `-H`.
>
> JSON is **piped** into curl (`'{...}' | curl.exe ... --data-binary "@-"`) instead of passed
> with `-d`. Windows PowerShell breaks `-d` text that contains both quotes and spaces into
> separate words, and curl then fails with `Could not resolve host`.

## Step 5: Start the Happy server by hand

```powershell
cd D:\_Laci\_Current\Projects\Git\AI\ai-happy-robot\speech-to-text\brain
.venv\Scripts\python.exe stt_server.py
```

The **first start downloads the models** (Whisper ~1.6 GB, Kokoro ~330 MB, plus a small language
pack), which takes a few minutes. Later starts take about 20 seconds. It's ready when it prints:
```
Listening on http://0.0.0.0:8000  (POST /talk /stt /chat /say, GET /health /memory /settings /documents)
```

Leave this window open: it shows everything Happy hears and says.
**Open a second PowerShell window** for the tests below.

Useful options (add them after `stt_server.py`):

| Option | Default | Meaning |
|--------|---------|---------|
| `--model` | `large-v3-turbo` | Whisper size: `small` (less GPU memory: ~1.4 GB instead of ~4.6 GB, but mishears more), `medium`, `large-v3-turbo` |
| `--language` | `en` | Language you speak to Happy, or `auto` |
| `--port` | `8000` | Port the ESP32 connects to |
| `--no-tts` | off | Skip loading Happy's voice. Starts faster, but the robot gets no spoken answer |
| `--no-settings` | off | Don't let Happy change the robot's settings by voice (see Step 9) |
| `--no-documents` | off | Don't answer from the files in `robots/<name>/documents/` (see Step 9) |

The voice options (`--voice`, `--speed`) are in the [text-to-speech guide](../text-to-speech/README.md).

**Test:**
```powershell
curl.exe http://localhost:8000/health
```
Expected:
```json
{"ok": true, "model": "large-v3-turbo", "cuda": true, "llm": "google/gemma-4-26b-a4b-qat", "voice": "af_heart"}
```
If the server window says `Port 8000 is busy`, another copy is already running, for example the
autostart task from Step 10. Stop it first (see Step 10).

## Step 6: Test hearing and thinking on the PC

Run these in the second PowerShell window, from any folder you like (e.g. `cd $env:TEMP`).
Each test checks one more piece.

### 6a. The brain (LM Studio) — `/chat`
```powershell
'{"text":"Hi Happy, who are you?"}' | curl.exe -X POST http://localhost:8000/chat -H "Content-Type: application/json" --data-binary "@-"
```
Expected: `"reply": "I am Happy, a little robot made from spare parts. ..."`.
If you get `llm_error` instead, go back to Step 4.

### 6b. Make a test recording
Windows can speak a sentence into a WAV file, so you don't need a microphone yet:
```powershell
Add-Type -AssemblyName System.Speech; $s = New-Object System.Speech.Synthesis.SpeechSynthesizer; $s.SetOutputToWaveFile("$PWD\test.wav"); $s.Speak('Hello Happy, how are you today?'); $s.Dispose()
```
Paste this straight into PowerShell. Don't wrap it in `powershell -c "..."`, or the `$` variables
get emptied and you'll get a parser error.

To use your own voice instead, record a **16-bit WAV** with Audacity or a similar program.
Windows Voice Recorder saves `.m4a`, which the server can't read.

### 6c. The ears (Whisper) — `/stt`
```powershell
curl.exe -X POST -H "Content-Type: audio/wav" --data-binary "@test.wav" http://localhost:8000/stt
```
Expected: `"text": "Hello Happy, how are you today?"` plus Happy's `"reply"`.
The server window shows what it heard, how loud it was (`peak`), and how long each part took:
```
[127.0.0.1] 2.98s audio, peak 0.947, stt 0.6s
  you    : Hello Happy, how are you today?
  happy  : I am doing great because my gears are spinning smoothly today. How are you feeling?
```
Keep `test.wav`: the text-to-speech guide uses it too.

## Step 7: Let the robot reach the PC (firewall)

Windows Firewall blocks other devices from reaching port 8000. Allow it once, in a PowerShell
started with **Run as administrator**:
```powershell
New-NetFirewallRule -DisplayName "Happy STT" -Direction Inbound -Protocol TCP -LocalPort 8000 -Action Allow
```

Find your PC's address:
```powershell
ipconfig
```
Look for the **IPv4 Address** of your Wi-Fi or Ethernet adapter, e.g. `192.168.1.50`.

**Test:** on your phone, connected to the **same Wi-Fi**, open `http://<PC-IP>:8000/health` in
the browser. You should see the same JSON as in Step 5. If the phone can't load it, the ESP32
can't reach the PC either.

> Tip: give the PC a fixed address in your router (a DHCP reservation). Otherwise the address can
> change and the robot stops finding it.

## Step 8: Program the robot

1. Copy `firmware/secrets.example.h` to `robots/happy/secrets.h` (the robot's own
   folder, see Step 12) and fill in your Wi-Fi networks. Each line is a place name (only a note for you, the robot
   doesn't use it), the network name, its password, and the address of the PC on that network
   (your PC's IPv4, path `/talk`):
   ```cpp
   #define WIFI_LIST { \
     {"Home",    "home-wifi",    "home-password",  "http://192.168.1.50:8000/talk"}, \
     {"Friends", "friends-wifi", "their-password", "http://192.168.0.20:8000/talk"}, \
   }
   ```
   At start-up Happy looks around and joins the **first network in the list that's in range**, and
   talks to that line's PC. If it can't join that one within 15 seconds, it tries the next one in
   range. One line is enough; `""` as the address means "the same as the first line".
   The ESP32-S3 only connects to **2.4 GHz** Wi-Fi.
2. Plug in USB-C on the **TTL** (right) port and run, in the repository folder:
   ```powershell
   make upload happy
   ```
   (`make upload happy PORT=COM5` if the board isn't on `COM3`). It builds with the settings
   below and opens a serial monitor after the upload.
3. Or use the Arduino IDE: copy the folder `firmware/libraries/RobotCore` to
   `Documents\Arduino\libraries` (again after every change in it), copy `robots/happy/secrets.h` next
   to `happy.ino`, open `firmware/happy/happy.ino`, and choose these settings in the **Tools** menu:
   - Board: **ESP32S3 Dev Module**
   - Flash Size: **16MB**
   - PSRAM: **OPI PSRAM**. This one is required: recordings and answers are kept in PSRAM.
   - Partition Scheme: **16M Flash (3MB APP/9.9MB FATFS)**. The default one leaves only 1.25 MB
     for the sketch, which is full once HTTPS is in (Step 11). Happy's saved settings survive the change.
   - Port: your board's COM port, e.g. `COM5`

   Click **Upload**, then delete the copied `secrets.h` again (`make upload` refuses to run
   while it's there).

**Test:** open the **Serial Monitor** at **115200** baud and press **RST** on the board. Expected:
```
Wi-Fi: looking for known networks...
  1. home-wifi                in range
  2. friends-wifi             -
Wi-Fi: connecting to home-wifi....
Wi-Fi: connected to home-wifi, IP 192.168.1.xx, ...
Wi-Fi: talking to http://192.168.1.50:8000/talk
Ready. Say "happy, ..." (or hold BOOT, talk, release).
```
Happy picks the network when it starts, so after carrying it somewhere else, press **RST**.

### No Wi-Fi router? Happy makes its own network

If Happy can't join any network in its list (15 seconds each), it starts its own Wi-Fi network:
```
Wi-Fi: not connected to home-wifi (status 1: network not found - check the name, and that it is 2.4 GHz).
Wi-Fi: started Happy's own network "Happy-Robot" (password "happy1234"), Happy's IP 192.168.4.1
```
Until a computer joins, the display shows under the face what to join:
`Connect computer to` / `Happy-Robot,` / `happy1234` (the robot's `AP_SSID` and `AP_PASS`).

1. On the PC, join the **Happy-Robot** Wi-Fi network (password `happy1234`). Windows warns
   "No internet". That's fine: Whisper, LM Studio and Kokoro all run on the PC.
2. Make sure `stt_server.py` is running (it already listens on all networks).
3. The Serial Monitor shows `Wi-Fi: a computer joined Happy's network, IP 192.168.4.2`. From then
   on Happy sends to that address, using the port and path from the first line of `WIFI_LIST`.
   You don't need to edit it.

To change the network name or password, add `AP_SSID` and `AP_PASS` to the robot's `secrets.h` (see
`secrets.example.h`). The password needs at least 8 characters. Happy stays on its own network
until it restarts. Press **RST** to try the router again.

## Step 9: Talk to Happy

Just talk: say something like "Hello Happy, what's your favorite color?" Happy starts recording
when it hears speech and stops after a short pause (1.2 s). It only answers when Whisper hears
its name, so ordinary talk in the room is transcribed but ignored:
```
Listening...
Recorded 1.9 s, sending...
You:   Can you pass me the salt?
(not talking to Happy - say "Happy" to wake it)
```
For 30 seconds after an answer you can reply without saying "Happy" again, so a conversation flows.

Happy keeps listening while it thinks and speaks:

- **Talking while Happy thinks:** nothing gets lost. When the answer arrives, Happy waits until
  you've finished, gives its answer, and then answers what you just said (`You're talking - Happy
  waits until you're done.` in the Serial Monitor).
- **Interrupting:** start talking while Happy speaks and keep talking. At the end of its current
  sentence it stops and listens to you (`Interrupted - listening.`). While Happy is speaking, its
  own voice reaches the mics far louder than yours, so it can't hear you then. But the server
  leaves a short pause after every sentence, and in that pause it can. When it hears a voice there,
  it holds its speech for 0.4 s and listens: still talking means it stops, just a noise means it
  goes on. If the sound then turns out to be too short to be speech (under 0.3 s of voice in
  0.8 s: a servo settling, the room's echo), it goes on speaking where it stopped (`Only a noise - going on.`).
  Set `SHOW_BARGE = true` to see the levels while Happy speaks, or `BARGE_IN = false` to turn
  interrupting off.
- **Head pat:** with the copper touch pad connected (GPIO 3, see `touch_test`) and
  `USE_TOUCH = true`, a pat on the head stops Happy at once and it listens (`Touched - listening.`).

Holding the **BOOT** button still works as push-to-talk (hold, talk, let go), and then the name
isn't needed.

Expected in the Serial Monitor:
```
Listening...
Recorded 2.8 s, sending...
You:   Hello Happy, what's your favorite color?
Happy: I really love the bright color of shiny copper. Do you have a favorite color too?
Speaking 5.1 s...
```
The `You:` line proves that hearing works, and the `Happy:` line proves that thinking works.
The server window shows the same conversation. If the speaker is wired, you also hear the answer;
setting up and tuning the sound is in the [text-to-speech guide](../text-to-speech/README.md).

### Happy's face

If the 1.5" OLED is wired as in the main [README](../README.md) (and `oled_face` passes), the
sketch shows Happy's face while you talk:

| Face | When |
|------|------|
| The Wi-Fi list | Connecting: the networks of `WIFI_LIST`, the one being tried in yellow, the others in range in white, the ones not in range in grey. Red with `Network found, wrong password`: the network is there but refused the password in `secrets.h`; after 3 s Happy tries the next one |
| Smile, blinking | Waiting for you to talk |
| Big eyes, lips slightly parted | Listening (recording) |
| Eyes looking up, "..." | Thinking: the PC is running Whisper, Gemma and Kokoro |
| Two lips that part with the sound | Speaking |
| Frown | The PC didn't answer (`HTTP error ...`), shown for 1.5 s, with the reason in red below (see next table) |

**Connection problems** are always shown in red. Joining a Wi-Fi network: on the Wi-Fi screen
for 3 seconds, with that network in red, before the next one is tried. Talking to the PC: under
the face, until an answer comes through again. The Serial Monitor prints the same (`Problem: ...`).

| Display | Meaning and fix |
|---------|-----------------|
| `Network found, wrong password` | The router refused the password twice: fix it in the robot's `secrets.h` (`wrong password?` = refused once, then no answer) |
| `Network not found (or 5 GHz only)` | Not in range, a typo in the name, or a 5 GHz-only network (the ESP32 needs 2.4 GHz) |
| `Network found, its security unsupported` | E.g. a WPA3-only network: allow WPA2/WPA3 mixed on the router |
| `Network found, needs a user login` | Enterprise Wi-Fi (user name + password, e.g. at a company) doesn't work; use a phone hotspot |
| `Network found, router is full` | Too many devices on that access point |
| `Network found, signal too weak` | Move the robot closer to the router |
| `Joined, but got no IP address` | The router's DHCP didn't hand out an address |
| `Network found, no answer` | The router didn't let the robot in, for no reason it said |
| `Can't find the PC` + name | The `.local` name in `WIFI_LIST` didn't answer: PC off, or its network isn't set to Private |
| `PC doesn't answer: server off? firewall?` | `stt_server.py` isn't running, or the firewall rule from Step 7 is missing |
| `No internet, or server name unknown` | Away from home: the hotspot has no internet, or the address in `WIFI_LIST` has a typo |
| `Can't connect to the server (https)` | The server's name is known but the HTTPS connection failed |
| `Tunnel can't reach the PC: is it on?` | Cloudflare works, but the PC (or cloudflared, or `stt_server.py`) is off |
| `Server refused: wrong ROBOT_KEY` | `ROBOT_KEY` doesn't match `brain/robot_key.txt` (or the Cloudflare Access token is wrong) |
| `No answer in 60 s: PC busy or too slow` | The PC is still loading the models, or too slow |
| `Connection lost: Wi-Fi signal weak?` | The connection broke while sending or receiving |
| `Wrong server path: url must end in /talk` | Fix the address in `WIFI_LIST` |

The face runs in its own task, so it doesn't slow down listening or speaking. Without a display,
set `SHOW_FACE = false` in `HappyConfig.h`.

### Looking toward a sound

With the second INMP441 wired as in the main [README](../README.md) (L/R to 3V3, on the same
SCK/WS/SD wires as the first mic), Happy's eyes turn toward the sound: a sound from Happy's left
makes it look left, a sound from its right makes it look right. The eyes stay that way while
Happy thinks and answers, and glide back to the middle 4 seconds later.

How it works (based on [esp32_sound_direction](https://github.com/entron/esp32_sound_direction)):
a sound from the side reaches one mic a fraction of a millisecond before the other. The sketch
compares the two mics at every possible delay, picks the delay where they match best, and turns
that delay into an angle. Two mics only tell left from right; they can't tell front from back.

To set it up, mount the **L/R to GND** mic on Happy's **left** and the **L/R to 3V3** mic on its
**right** (seen from the robot), both facing forward, and measure the distance between the two
mic holes. Then set `SHOW_DIRECTION = true`, snap your fingers or talk to one side, and watch the
Serial Monitor: `direction: +40.0 deg (left)`.

| Setting | Default | Change it when... |
|---------|---------|-------------------|
| `LOOK_AT_SOUND` | `true` | You have only one mic (`false`): the eyes stay in the middle |
| `MIC_DISTANCE_M` | `0.14` | Always: set the distance between your two mic holes, in metres. 10–15 cm works well |
| `LOOK_FLIP` | `false` | The eyes look away from the sound: set `true` (or swap the two mics) |
| `MIN_CORR` | `0.5` | It always prints `unsure` (lower it, e.g. `0.3`) or the eyes jump around on noise (raise it) |
| `DEAD_ZONE_DEG` | `15` | The eyes twitch when you sit straight in front of Happy (raise it) |
| `EYE_LOOK_PX` | `18` | The eyes should move further or less far to the side |
| `GAZE_HOLD_MS` | `4000` | Happy should look back to the middle sooner or later |

If it always prints `unsure`, check that the second mic works: in `mic_test` the bar shows the
louder mic, so talking right next to one mic and then the other should switch the label between
`L` and `R`.

Microphone settings you can adjust in the sketch:

| Setting | Default | Change it when... |
|---------|---------|-------------------|
| `MIC_SLOT` | `0` | Whisper always hears nothing and `peak` in the server window is near 0: try `1` |
| `GAIN_SHIFT` | `14` | The recording is too quiet (`13`) or distorted (`15`) |
| `MIC_LOWCUT_HZ` | `100` | The sketch removes everything below this (slow drift, rumble) from both mics before it measures the level. Raise it (e.g. `150`) if low rumble still counts as noise |
| `MAX_SECONDS_QUIET` | `20` | The longest recording in a quiet room. You want longer questions (raise it). It's only a safety limit: a recording normally ends at the first pause |
| `MAX_SECONDS_NOISY` | `10` | The longest recording in a noisy room, where the noise could keep a recording going |
| `QUIET_ROOM_NOISE` | `100` | The room counts as quiet while its base noise is below this. Set `SHOW_LEVELS = true` and read `noise` in a room you call quiet and one you call noisy, then pick a value between them. Each recording prints `quiet room, up to 20 s` or `noisy room, up to 10 s` |
| `HANDS_FREE` | `true` | You want the BOOT button only (`false`) |
| `MIN_LEVEL` | `300` | Happy starts recording on background noise (raise it) or misses quiet speech (lower it). Set `SHOW_LEVELS = true` to see the levels in the Serial Monitor |
| `SILENCE_MS` | `1200` | Happy cuts you off mid-sentence (raise it) or waits too long after you stop (lower it). After this much quiet the recording goes to the PC straight away |
| `END_FACTOR` | `2.0` | While waiting for "Happy", the sketch measures the room's base noise. A recording ends when your voice sinks back to this many times that level. Raise it (e.g. `3.0`) if the recording runs to its time limit although you stopped; lower it (e.g. `1.5`) if quiet word endings get cut |
| `END_MIN_LEVEL` | `200` | The recording ends below this loudness even if 2× the base noise is lower (quiet rooms). Raise it (e.g. `250`) if quiet-room recordings still run to `MAX_SECONDS_QUIET`; lower it (e.g. `120`) if quiet word endings get cut. Keep it below `MIN_LEVEL` |
| `NOISY_END_FACTOR` | `1.2` | Noisy rooms only. While waiting, the sketch also measures how loud the noise's own loud moments get (the level that `NOISE_PEAK_PERCENTILE`, `0.9`, of the waiting time was quieter than). The recording ends when you sink below this many times that level, but never above half your own loudness (`NOISY_END_MAX`, `0.5`). Raise it (e.g. `1.5`) if noisy-room recordings still run to `MAX_SECONDS_NOISY`; lower it (e.g. `1.0`) if you get cut off there |
| `NOISY_VOICE_RESET_MS` | `150` | Noisy rooms only: the `VOICE_RESET_MS` used there. Short bursts of noise no longer count as you talking again. Raise it (e.g. `250`) if noise still keeps the recording going |
| `FOLLOW_SPEAKER_NOISY` | `true` | Needs both mics. In a noisy room, the direction you said "Happy" from is yours; afterwards only talking from within `SPEAKER_TOLERANCE_DEG` (`20`) of it keeps the recording going, so other people talking elsewhere don't. `false` = go by loudness only. `FOLLOW_SPEAKER_QUIET` does the same in quiet rooms (off by default) |
| `SPEAKER_TOLERANCE_DEG` | `20` | You get cut off while still talking (raise it, e.g. `30`; also check `MIC_DISTANCE_M`) or someone close to your side still keeps the recording going (lower it, e.g. `12`) |
| `UNSURE_IS_SPEAKER` | `false` | Sound with no clear direction (far-away chatter, echoes) doesn't count as you. Set `true` if you get cut off in a room with strong echoes |
| `NOISE_WINDOW_MS` | `3000` | How long a stretch of waiting the base noise is measured over. The noise level is the one that `NOISE_PERCENTILE` (`0.3`) of that time was quieter than |
| `NOISE_CLIP_MS` | `500` | How much pure room noise goes to the PC with every recording, for its noise filter (`0` = none; the PC then uses the quietest moments of the recording) |
| `SILENCE_DROP` | `0` | Off by default. Set it to e.g. `0.1` if the room gets louder while you speak (a fan switches on) and the recording runs on: quiet then also counts as falling below this share of how loud you were speaking |
| `VOICE_RESET_MS` | `50` | Clicks or bumps keep the recording going (raise it) |
| `FOLLOW_UP_MS` | `30000` | Happy keeps answering things not meant for it (`0` = always need the name) |
| `LISTEN_WHILE_THINKING` | `true` | What you say while Happy thinks is kept and answered after its reply. `false` = it's ignored. `THINKING_START_MS` (`200`) is how long you must talk for it to count |
| `BARGE_IN` | `true` | Talking while Happy speaks interrupts it. `false` = Happy always finishes |
| `BARGE_MARGIN` | `2.5` | How much louder than Happy's own echo your voice must be to interrupt. Happy stops by itself mid-answer (raise it) or is hard to interrupt (lower it). `BARGE_MS` (`250`) is how long you must talk |
| `PAUSE_HOLD_MS` | `400` | How long Happy holds its speech to listen when it hears a voice in a pause. If at least `PAUSE_VOICE_SHARE` (`0.35`) of that time was loud, it stops; otherwise it goes on. Happy stops on room noise (raise the share, e.g. `0.5`) or doesn't stop for you (lower it, e.g. `0.25`) |
| `BARGE_FLOOR` | `1.0` | How loud your voice must be in Happy's pauses, as a multiple of the level that wakes Happy (`wake_level`) |
| `USE_TOUCH` | `false` | Set `true` once the copper head-pat pad is connected to `PIN_TOUCH` (`3`): a pat stops Happy at once. `TOUCH_TRIGGER` (`1.3`) as in `touch_test` |
| `ECHO_GAIN_START` | `6.0` | Happy learns how loud its own echo is while it speaks. It starts from this deliberately high guess, so right after start-up only a loud voice interrupts, and it gets more sensitive over its first ~5 s of speaking (`ECHO_LEARN_DOWN`, `0.005`; higher = sensitive sooner). Still interrupts itself right after start-up? Raise it |
| `MIC_RING_SECONDS` | `12` | How much mic input is kept while Happy is busy |

Happy answers to its name. To add more names (or answer everything it hears), set `wake_words` in
`robots/happy/robot.json` (Step 12.3).

To hear exactly what the microphone picked up, play `last_recording.wav`. It's in `brain\happy`
when you start the server by hand, and in `brain\logs\happy` when it runs from autostart (one
folder per robot).

**Noise filter.** Before Whisper listens, the server removes the room's steady noise (fans, hum,
hiss) with the noise clip the ESP32 recorded while waiting for "Happy". `last_recording_clean.wav`,
next to `last_recording.wav`, is what Whisper actually heard, and the log shows
`denoise: noise profile from room`. If the words sound dull or watery in the clean file, lower
`--denoise-strength` (default `1.5`, e.g. `1.0`); if noise is still there, raise it (e.g. `2.5`).
`--no-denoise` turns the filter off.

### What Happy remembers

Happy only keeps the last few exchanges in its head (`--history`, default 6), and it forgets them
when the server restarts. Things worth keeping (your friends' names, a corrected pronunciation, a new
word) go into `robots/happy/memory.md`: Happy adds a hidden `[REMEMBER: ...]` note to its answer, the
server removes it before speaking, saves the fact, and prints `memory : ...` in the log.

- See the list: open `robots/happy/memory.md`, or `curl.exe http://localhost:8000/memory`
- Fix or forget something: edit or delete the line in `memory.md`. Changes apply on the next answer, no restart needed
- Teach on purpose: "Happy, remember that Jane is our friend"
- Turn it off: `py stt_server.py --no-memory`

### Answers from your own documents

Happy can look things up in your files: manuals, notes, recipes. Everything stays on the PC.

1. Once: install the PDF reader (in the `brain` folder), and check that LM Studio has the embedding
   model `text-embedding-nomic-embed-text-v1.5` (it's in the list of `lms ls`):
   ```powershell
   .venv\Scripts\python.exe -m pip install -r requirements.txt
   ```
2. Make the folder `robots/happy/documents/` and copy `.pdf`, `.txt` or `.md` files into it.
   Give them names Happy can say, like `dishwasher-manual.pdf`.
3. Within about 10 seconds the log shows `Documents of happy: dishwasher-manual.pdf: 85 passages in ...`.
   New, changed and deleted files are noticed by themselves, no restart needed.
4. Ask: "Happy, what does error E4 mean on the dishwasher?", then "And how do I fix it?"

How it works: each file is cut into short passages, and a small model turns each one into numbers that
capture its meaning. The passages closest to your question (at most 4) go to Gemma together with it.
If nothing fits, Happy answers as usual. When it uses them, the log shows a `docs   :` line.

- See the files, and any that couldn't be read: `make check-documents` in the repo folder
- See what a question finds: `make check-documents happy Q="dishwasher error E4"`
- Answer from the AFM & SAG-AFTRA Fund's website: `make import-fund-website` saves its public pages in
  `robots/happy/documents/AFM SAG-AFTRA Fund/` (run it again to bring them up to date). It needs Edge or
  Chrome, because the site builds its pages with JavaScript
- Documents are ignored too often, or used when they shouldn't be: lower or raise `--doc-min-score` (default 0.70)
- It finds facts; it can't summarize a long document, because Gemma only sees those few passages
- Scanned PDFs are pictures without text: run text recognition (OCR) on them first
- Each robot has its own `documents` folder. **Anyone who can talk to the robot can ask about its
  documents**, so don't put passwords or private papers there. The folder isn't saved in git
- Turn it off: `py stt_server.py --no-documents`

The server loads the embedding model itself, on the CPU. Don't leave that to LM Studio's automatic
(JIT) loading: that can unload Gemma to make room.

### Settings you can change by voice

Some settings can be changed just by asking: "Happy, speak a bit quieter", "Happy, wait longer
before you answer", "Happy, be less sensitive". Happy saves the new value in the ESP32's own
flash memory (NVS), so it keeps it after a restart, a power cut, or uploading a new sketch.

With every recording the robot sends its current settings and their ranges to the PC, so Happy
knows what "a bit louder" means and can answer "Happy, how loud are you set?". When it changes a
setting, it adds a hidden `[SET: volume=50]` note to its answer. The server removes the note,
checks the value against the robot's range, and sends it to the robot, which applies and saves it
before it speaks. So "Is this quieter?" already plays at the new volume.

| Setting | Default | Range | What it changes |
|---------|---------|-------|-----------------|
| `volume` | `70` | 0–100 | How loud Happy speaks, in % (`VOLUME`) |
| `pause` | `1.2` | 0.3–3 | Seconds of quiet that end a recording (`SILENCE_MS`) |
| `follow_up` | `30` | 0–60 | Seconds after an answer when you can reply without saying "Happy" (`FOLLOW_UP_MS`) |
| `wake_level` | `300` | 250–3000 | How loud a sound must be to start a recording (`MIN_LEVEL`). Higher = less sensitive |

How Happy nods and sways while speaking, how fast the head moves and whether it turns toward
whoever talks are fixed in the sketch: `SPEAK_NOD`, `SPEAK_SWAY`, `MAX_SPEED`, `TURN_TO_SOUND`.

- The defaults are the constants in the sketch (shown in brackets). Once a setting has been changed
  by voice, the saved value wins over the constant
- Go back to the defaults: "Happy, reset your settings"
- Show them on the display: "Happy, show settings" (or "show me your settings"). The face is
  replaced by a table: for each setting its name, and under it the current value (orange = changed
  from the default), the default and the allowed range. It stays up until Happy
  knows you talked to it again (just before it answers); it stays up while Happy listens and
  thinks, and when you talk without saying "Happy". This one skips the AI,
  so it's instant
- Wi-Fi signal: "Happy, show signal" (or "show wifi signal") puts 10 bars along the bottom of the
  display, measured again every second: red = weak (below -75 dBm), yellow = ok, green = good
  (-60 dBm and up). They stay over every face until "Happy, hide signal" (or "hide wifi signal").
  This one skips the AI too. On Happy's own network (no router) all bars stay grey.
  The network's name (SSID) is shown right-aligned above the bars; if it doesn't fit next to
  `Wi-Fi signal`, the label shortens to `Wi-Fi` (and a name still too long is cut short).
  The bars also come up by themselves, labelled `Weak Wi-Fi signal`, when the signal stays weak
  (red, below -75 dBm) for 3 seconds, and go away once it has been good (green, -60 dBm or
  better) for a whole minute (`WEAK_SHOW_MS`, `GOOD_HIDE_MS`)
- Mic level: "Happy, show level" (or "show voice level", "show sound level") puts 10 bars at the
  bottom showing how loud the mic hears it, updated 10 times a second (log scale, `LEVEL_BAR_MIN`
  to `LEVEL_BAR_MAX`). Red = quiet enough to count as silence, yellow = keeps a recording going,
  green = loud enough to wake Happy; the white tick above the bars marks where green starts (the
  higher of `wake_level` and 3x the room's noise). Handy for tuning `wake_level`. The bars drop
  while Happy thinks or speaks (the mic isn't read then). "Happy, hide level" removes them. With
  the signal bars up too, the level bars sit just above them
- What Happy hears: "Happy, show what you hear" replaces the face with a scrolling log of what
  Whisper heard, newest at the bottom (new text scrolls in from below). White = ignored (no
  "Happy" in it), yellow = taken as a prompt. It stays up, also while Happy speaks, until "Happy,
  hide what you hear". The log is kept while hidden (last 32 lines), so it also shows what was
  heard just before. Skips the AI too
- Help: "Happy, show help" (or "show commands") replaces the face with the list of voice commands
  Happy reacts to: show settings, show wifi signal, show sound level, show what you hear, what do
  you see, hide ..., clear screen, louder / quieter, wait longer / shorter, look left / right / up,
  nod, shake, tilt and reset settings. It stays up, also while Happy speaks, until "Happy, hide
  help" or "Happy, clear screen". With the bars or a notice at the bottom, the last lines are left
  out. Showing it hides the heard text and the other way round. Skips the AI too. The list is
  `HELP_LINES[]` in the sketch
- Back to the plain face: "Happy, clear screen" (or "clear the display") or "Happy, hide all" (or
  "hide everything") hides all of the above at once: help, heard text, settings list, signal and
  level bars, and the settings-change notice. Skips the AI too
- What Happy sees: "Happy, what do you see?" (or "what can you see", "what are you looking at",
  "look at this") makes Happy say "Let me look.", hold its head level and turn its camera on. For 3 seconds
  (`CAMERA_PREVIEW_MS`) the display shows what the camera sees, like a mirror, so you can get into
  the picture; a bar of dashes under it fills up and is full when the 640x480 photo is taken. The
  photo stays on the display for a moment. If someone's face is at one of its edges, Happy moves
  its head to bring the face to the middle and takes it again (see "look around" below). Then the
  camera goes off again and the photo goes to the server's `/see`. Gemma looks at the photo and
  Happy says what it sees. The LM Studio model must be one that reads images (Gemma 4 does); if it
  can't, Happy says "Sorry, I can't see right now." and the server log shows why. The last photo is
  saved as `last_photo.jpg` next to `last_recording.wav`. No camera? Set `USE_CAMERA = false` in
  the sketch
- Where Happy is: "Happy, look around and tell me where you are" (or "where are you", "what's
  around you") makes Happy say "Let me look around." The camera is in its head, so it turns its
  head left, straight ahead and right (`LOOK_AROUND_PAN` degrees), held level, and takes
  a photo at each spot right away (no 3-second preview like "what do you see?"),
  then turns back and sends all three to `/see` together. Gemma says what kind of place it is and
  what's around. The photos are saved as `last_photo_left.jpg`, `last_photo_ahead.jpg` and
  `last_photo_right.jpg`. Without servos it takes one photo straight ahead.
  If someone's face is close to an edge of a photo, or partly outside it,
  Happy moves its head up, down, left or right to bring the face to the middle and takes that photo again (at most
  `LOOK_FACE_MOVES` times per photo; 0 = never). The server finds the face (`/face`, `brain/faces.py`);
  if it finds none, it asks Gemma whether someone's head is cut off, which takes about a second per
  photo. As a last resort it looks for a body: from the shoulders it works out where the head must be,
  also when it's outside the photo, and Happy moves there. Small faces (pictures on the wall, reflections) don't count. The server log shows
  `face   : -0.42 (found by YuNet; ...)`, `ok` or `none` for every photo
- Every change also shows on the bottom line of the display for 30 seconds (`NOTICE_MS`), e.g.
  `volume 70 -> 50` (name in cyan, values in orange), or `settings reset`. Not while the settings
  list is up, as that shows the new value itself
- See them: the Serial Monitor prints them at start-up (`*` = changed by voice) and every change
  (`Setting: volume 70 -> 50 (saved)`). The server log shows `set    : volume=50`, and
  `curl.exe http://localhost:8000/settings` shows the values the robot last reported
- Turn it off: `py stt_server.py --no-settings`
- The saved values are only erased if **Tools → Erase All Flash Before Sketch Upload** is on
- Add your own setting: a variable and a row in `SETTINGS[]` in the sketch, plus a one-line
  description in `SETTING_HELP` in `stt_server.py`

## Step 10: Start everything automatically when Windows starts

When Steps 1–9 work, let Windows start LM Studio's server and the Happy server for you.

1. Stop the server you started by hand in Step 5 (press **Ctrl+C** in its window).
2. Install the scheduled task (it asks for admin rights: Windows only lets an admin create a
   start-up task). `make create-scheduled-task` in the repo folder does the same:
   ```powershell
   cd D:\_Laci\_Current\Projects\Git\AI\ai-happy-robot\speech-to-text\brain
   powershell -ExecutionPolicy Bypass -File install_autostart.ps1
   ```
3. Start it now, without logging off:
   ```powershell
   Start-ScheduledTask -TaskName "Happy Brain"
   ```

**Test** (wait about 30 seconds for it to load):
```powershell
curl.exe http://localhost:8000/health
Get-Content .\logs\stt_server.log
```
The log should end with `Listening on http://0.0.0.0:8000 ...`. After that, every conversation
is written to this log.

The task runs hidden, starts 30 seconds after Windows starts (you don't have to log on), and
Windows restarts it up to 3 times if it crashes. Because it runs before anyone logs on, it opens
no serial monitor window: use `make serial` when you want one.

**Turn off Fast Startup**, or the task won't run after Shut down + Start: with Fast Startup,
Windows only resumes from a hibernation file instead of starting (Restart always starts). Control
Panel → Power Options → *Choose what the power buttons do* → untick **Turn on fast startup**. The
install script warns you if it's on.

**Restart it** after you change `stt_server.py` or `personality.md`: run this in the repo folder.
```powershell
make restart
```
Windows may ask for administrator rights, because the old server runs in the background session.
It waits until the new server is ready, and shows an error if the old one is still running.

**Change the Whisper model or language** for the autostart version with the `$WhisperModel` and
`$Language` settings at the top of `start_happy.ps1`. Then restart as above. To change the voice,
see the [text-to-speech guide](../text-to-speech/README.md), Step 9.

**Remove the autostart:**
```powershell
powershell -ExecutionPolicy Bypass -File install_autostart.ps1 -Uninstall
```

## Step 11 (optional): Use Happy away from home

Take Happy to work, connect it to your phone's hotspot, and it still uses the PC at home:

```
 Happy ── phone hotspot ── internet ──► Cloudflare ──► cloudflared on the PC ──► stt_server.py
         (in WIFI_LIST)                https://robots.example.org  (tunnel, outgoing)    localhost:8000
```

`cloudflared` on the PC opens an **outgoing** connection to Cloudflare, and Cloudflare sends the
requests for `robots.example.org` through it. You don't open any port on the router, and it
works even if your internet provider gives you no public IP address. The connection is HTTPS,
so your voice is encrypted on the way. Replace `example.org` with your own domain everywhere
below.

What you need:
- A domain whose DNS can move to Cloudflare (the free plan is enough). It can stay registered
  at YOUR REGISTRAR or wherever it is now; only its nameservers change.
- The home PC switched on, not asleep (the Happy Brain task from Step 10 starts with Windows).
  Set **Settings → System → Power → Sleep** to **Never** while plugged in.

### 11.1 Move the domain's DNS to Cloudflare

Your website and email keep working **only if every DNS record is copied**, so go slowly here.

1. Write down the records you have now. They're at your registrar (YOUR REGISTRAR: Domain List →
   **Manage** → **Advanced DNS**), or wherever its nameservers point (e.g. a Lightsail DNS zone:
   Lightsail → **Domains & DNS**). Typical ones: `A @` → the web server's IP, `CNAME www`,
   `MX` and `TXT` records for email.
2. Create a free account at [dash.cloudflare.com](https://dash.cloudflare.com), click
   **Add a domain**, enter your domain, choose the **Free** plan.
3. Cloudflare imports the records it finds. Compare them with your list and add any missing ones.
   For the existing records (website, email) set **Proxy status** to **DNS only** (grey cloud), so
   they behave exactly as before.
4. Cloudflare shows two nameservers (e.g. `xxx.ns.cloudflare.com`). At YOUR REGISTRAR: Domain List →
   **Manage** → **Nameservers** → **Custom DNS**, enter the two, and save.
5. Wait until Cloudflare emails you that the domain is **Active** (minutes, sometimes a few hours).

**Test:** your website still opens, and email still arrives.

### 11.2 Create the tunnel

1. Install cloudflared on the PC:
   ```powershell
   winget install --id Cloudflare.cloudflared
   ```
2. In the Cloudflare dashboard open **Zero Trust** → **Networks** → **Tunnels** (menu names change
   now and then; search for "Tunnels"). The first time, Zero Trust asks for a team name and a
   plan: choose **Free**.
3. **Create a tunnel** → **Cloudflared** → name it `robots`.
4. Choose **Windows**. Copy the `cloudflared.exe service install <long token>` command and run it in a
   PowerShell started with **Run as administrator**. This installs cloudflared as a Windows
   service: it starts with Windows, even before you log on. The dashboard then shows the
   tunnel as **Healthy**.
5. Add a **Public hostname** (also called a published application route):
   - Subdomain: `robots`, Domain: `example.org`
   - Service type: **HTTP**, URL: `localhost:8000`

   Cloudflare creates the DNS record and the HTTPS certificate for `robots.example.org` itself.

**Test:** on your phone, with **Wi-Fi off** (mobile data), open `https://robots.example.org/health`.
You should see the same JSON as in Step 5.

### 11.3 Set the secret key

Anyone who finds `robots.example.org` could use your PC's GPU and read your robots' memories. So
`stt_server.py` refuses every request that comes through the tunnel unless it carries a secret
key (only `/health` stays open). Requests from your home network don't need it.

Make a random key and save it next to `stt_server.py` (`robot_key.txt` is gitignored):
```powershell
cd D:\_Laci\_Current\Projects\Git\AI\ai-happy-robot\speech-to-text\brain
$b = New-Object byte[] 24; [Security.Cryptography.RandomNumberGenerator]::Create().GetBytes($b)
-join ($b | ForEach-Object { $_.ToString("x2") }) | Set-Content robot_key.txt -NoNewline -Encoding ascii
Get-Content robot_key.txt
```
Restart the server (Step 10). The log now says `Internet requests: need the key in ...robot_key.txt`.

**Test** (from the PC is fine, the request still goes through Cloudflare):
```powershell
$key = Get-Content robot_key.txt
'{"text":"Hi Happy"}' | curl.exe -X POST https://robots.example.org/chat -H "Content-Type: application/json" --data-binary "@-"
'{"text":"Hi Happy"}' | curl.exe -X POST https://robots.example.org/chat -H "Content-Type: application/json" -H "X-Robot-Key: $key" --data-binary "@-"
```
The first one returns `{"error": "forbidden"}` (and the log shows `refused POST /chat`), and the
second one returns Happy's answer.

### 11.4 Tell the robot

In the robot's `secrets.h` (`robots/happy/secrets.h`, see `secrets.example.h`), add the hotspot
to `WIFI_LIST` with the tunnel's address, and add the key from `robot_key.txt`:
```cpp
#define WIFI_LIST { \
  {"Home",  "home-wifi",          "home-password",    "http://192.168.1.50:8000/talk"}, \
  {"Phone", "your-phone-hotspot", "hotspot-password", "https://robots.example.org/talk"}, \
}
#define ROBOT_KEY "the-key-from-robot_key.txt"
```
Upload again with `make upload happy` (it uses the partition scheme from Step 8: the HTTPS code
needs the room).

Keep the home network first: when it's in range Happy uses it and talks to the PC directly. Only
when it isn't does Happy join the hotspot and go through the internet. Happy decides when it
connects, so after moving it, press **RST**.

The hotspot must offer **2.4 GHz**: on an iPhone turn on **Maximize Compatibility** (Settings →
Personal Hotspot); on Android set the hotspot's **AP band** to **2.4 GHz**.

An iPhone only shows its hotspot while the **Personal Hotspot screen is open** (or a device is
already on it): keep that screen open on the phone while Happy starts. If the list shows the
hotspot with `-` (not in range), that's usually why.

**Test:** turn on the hotspot, take Happy out of range of the home Wi-Fi (or turn the home Wi-Fi
off for a moment), and press **RST**. Expected in the Serial Monitor:
```
Wi-Fi: looking for known networks...
  1. home-wifi                -
  2. your-phone-hotspot       in range
Wi-Fi: connecting to your-phone-hotspot....
Wi-Fi: connected to your-phone-hotspot, IP 172.20.10.2, ...
Wi-Fi: talking to https://robots.example.org/talk
```
Then talk to it as usual. Each answer takes 1–3 seconds longer than at home (the audio goes
over mobile data both ways), and uses roughly 0.5–1 MB of data.

### 11.5 Optional: Cloudflare Access (a second lock)

With a service token, Cloudflare itself turns away every request without it, before it reaches
your PC:
1. Zero Trust → **Access** → **Service auth** → **Service Tokens** → **Create**. Copy the
   Client ID and Client Secret (the secret is shown only once).
2. Zero Trust → **Access** → **Applications** → **Add an application** → **Self-hosted**,
   domain `robots.example.org`. Add a policy with action **Service Auth** that includes this
   service token.
3. In `secrets.h`:
   ```cpp
   #define CF_ACCESS_ID     "xxxxxxxx.access"
   #define CF_ACCESS_SECRET "xxxxxxxx"
   ```
   and upload again.

After this, `/health` in the browser is blocked too. To test with curl, add
`-H "CF-Access-Client-Id: ..." -H "CF-Access-Client-Secret: ..."`.

All your robots use the same tunnel, key and service token (Step 12).

## Step 12 (optional): More robots on the same PC

One PC can run the brain for several robots at the same time, e.g. **Happy** and **Furby**. Each
robot has its own name, personality, wake word, voice, long-term memory and conversation, so
Furby doesn't know what you told Happy. They share Whisper, Gemma, Kokoro and the GPU: when two
robots talk at the same moment, the second one waits a few seconds longer for its answer.

Everything that belongs to one robot is in its own folder, named after the robot:
```
speech-to-text/robots/
  happy/
    personality.md   its character (in git)
    memory.md        what it has learned from you (gitignored, made when it first learns something)
    documents/       optional: files it can answer from (gitignored, Step 9)
    secrets.h        Wi-Fi, PC address, ROBOT_NAME, key for the firmware (gitignored)
    robot.json       optional: wake words, voice (12.3)
  furby/
    ...the same files
```
The robot sends its name (`ROBOT_NAME` in its `secrets.h`) with every recording, and the server
answers with that folder's personality and memory. The server log shows which robot is talking
(`[furby 192.168.68.61] 2.1s audio ...`), and its recordings go to `brain\logs\furby\`.

### 12.1 Program a robot

Each robot's `secrets.h` is in its folder; Furby's has these two lines more than Happy's:
```cpp
#define ROBOT_NAME "furby"           // the same as its folder name
#define AP_SSID    "Furby-Robot"     // its own network name, if there's no router
```
If a robot's photos come out upside down, its camera is mounted the other way round: change
`CAMERA_UPSIDE_DOWN` (`true` or `false`) in that robot's `secrets.h` and upload again.

Plug the robot in and upload with its folder name:
```powershell
make upload happy
make upload furby
make upload furby PORT=COM7   # another COM port
```
The build uses that folder's `secrets.h` as it is, without copying or renaming it, and each robot
gets its own build folder (`build\happy`, `build\furby`). The upload stops if `ROBOT_NAME` in
`secrets.h` doesn't match the folder name. `make robots` lists the robot folders.
At start-up the Serial Monitor shows `Robot: furby`, and the robot is called `furby` in the
router's client list.

In the Arduino IDE, copy the robot's `secrets.h` next to its sketch (`happy.ino` or `furby.ino`) before you upload, and
delete it afterwards (`make upload` refuses to run while it's there, so it can't be used by mistake).

**A new robot:** in the repository folder, run
```powershell
make create-robot sparky
```
The name uses lowercase a-z, 0-9, `-` and `_`. It creates `robots/sparky/` with:

| File | What's in it |
|------|--------------|
| `personality.md` | A starter character ("You are Sparky, ..."): edit it |
| `robot.json` | Its firmware (the same as Happy's), and server settings: wake word `sparky`, voice `af_heart`, speed `1.0` (see 12.3) |
| `secrets.h` | A copy of Happy's (Wi-Fi, PC address, hotspot, key) with `ROBOT_NAME "sparky"` and `AP_SSID "Sparky-Robot"`. `make create-robot sparky FROM=furby` copies Furby's instead |

`memory.md` appears when the robot first learns something. It stops if the folder already exists.
Then `make restart` (so the log lists it) and `make upload sparky`.

### 12.2 Give it a character

Edit `robots/furby/personality.md` (a starter file is included), then restart the server
(Step 10). Without the file, the robot gets a plain built-in personality, and the log says
`built-in personality (file not found)`.

### 12.3 Optional: robot.json

To change more than the personality, create `robot.json` in the robot's folder. Every key is optional:
```json
{
  "firmware": "furby",
  "wake_words": ["furby", "furbie", "furry"],
  "voice": "am_puck",
  "speed": 1.1
}
```
| Key | What it does |
|-----|--------------|
| `firmware` | Which hardware it has, so which sketch `make upload` uses: `happy` (default) or `furby`, see 12.4 |
| `wake_words` | The names it answers to (default: its folder name). Add the ways Whisper mishears its name: check the `you    :` lines in the log. `[]` = answer everything |
| `voice`, `speed` | Its Kokoro voice and speaking speed (default: `--voice`, `--speed`; voices: see the [text-to-speech guide](../text-to-speech/README.md)) |
| `title` | How the AI calls it, if not its name with a capital letter |

Restart the server after changing it. The log lists every robot folder at start-up:
```
Robot 'furby': personality ...\robots\furby\personality.md, wake words furbie, furby, furry, voice am_puck, memory ...\robots\furby\memory.md
```

**Test** without the robot (the `robot` field picks one; no field = Happy):
```powershell
'{"robot":"furby","text":"Hi Furby, who are you?"}' | curl.exe -X POST http://localhost:8000/chat -H "Content-Type: application/json" --data-binary "@-"
curl.exe "http://localhost:8000/memory?robot=furby"
```

### 12.4 The firmware: one library, a sketch per kind of robot

```
speech-to-text/firmware/
  libraries/RobotCore/src/
    RobotTuning.h    how all robots listen, interrupt and roam
    RobotConfig.h    what can differ per robot
    RobotBody.h      what a robot's own hardware can do
    *.cpp            listening, speaking, Wi-Fi, camera, settings, the talk with the PC
  happy/
    HappyConfig.h    Happy's pins and hardware settings
    HappyDisplay.cpp the face, lists and bars; HappyHead.cpp: the three servos
  furby/
    FurbyConfig.h    Furby's pins and hardware settings
    FurbyMotor.cpp   the cam motor; FurbySensors.cpp: switches, tilt, light, eye LEDs
```

A change in `RobotCore` reaches every robot at its next upload. A setting named elsewhere in this guide
is in the robot's own `...Config.h` if it's about its hardware (`VOLUME`, `MIN_LEVEL`,
`BARGE_MARGIN`, `MIC_DISTANCE_M`, `LOOK_AT_SOUND`, `USE_CAMERA`, `USE_TOUCH`, `USE_SERVOS`, pins), else in
`RobotTuning.h`.

**Furby** (a 1998 Furby's body) can listen and talk right away, with the mic and amp wired as in
Happy. Its motor, switches and eyes are off until they're wired and measured: `USE_MOTOR`,
`USE_SENSORS` and `USE_EYES` in `FurbyConfig.h`, which also explains the wiring. With the motor on,
type these in the Serial Monitor to find the poses, then fill in the `POSE_...` numbers:

| Command | What it does |
|---------|--------------|
| `h` | Finds the home position and counts the steps of one turn (about 416) |
| `g120` | Goes to step 120 |
| `f` / `b` | A small nudge forward / back |
| `p` | Shows where it is, and the two sensors |

Furby has no neck and no display. Every robot tells the server what its body can do (`X-Robot-Body`,
from what's switched on in its `...Config.h`), and Gemma is told the same, so it doesn't promise what
the robot can't do:

| The robot has no... | What happens |
|---------------------|--------------|
| neck | With the motor on, Furby dances when asked to move; without it, it says it can't move |
| camera | "What do you see?" is answered by Gemma, which knows it can't see. With a camera but no neck, "look around" takes one photo |
| display | "Show settings" is answered in words, "show help" is spoken; for the signal, level and heard text it says it has no screen |

The server log shows it when it changes (`[furby] body: dance`), and so does
`curl.exe "http://localhost:8000/settings?robot=furby"`.

A Furby that is really built like Happy (display and servos) needs `"firmware": "happy"` in its
`robot.json`.

---

## Troubleshooting

| What you see | Likely cause and fix |
|--------------|----------------------|
| `python` opens the Microsoft Store | Use `.venv\Scripts\python.exe` from the `brain` folder (or `py -3.12` for Step 2) |
| `curl : A parameter cannot be found that matches parameter name 'H'` | Use `curl.exe`, not `curl` |
| `Unable to connect` on port 1234 | LM Studio's server isn't running: Step 4 |
| `"reply": ""` and `llm_error` in the JSON | Same: LM Studio's server isn't running, or the model name is wrong (`--lm-model`) |
| `Port 8000 is busy` | Another copy is running (often the autostart task). Stop it as in Step 10 |
| ESP32: `HTTP error -1` (connection refused) | Wrong PC address in `WIFI_LIST` (the serial monitor shows the address it used), the firewall rule from Step 7 is missing, or the server isn't running |
| ESP32: `HTTP error -11` (read timeout) | The PC is too slow or the model is still loading. Try again, or use `--model base.en` |
| ESP32 stuck on `Wi-Fi: connecting....` | Wrong Wi-Fi name or password, or a 5 GHz-only network |
| ESP32 starts `Happy-Robot` although the router is on | Same as above: it couldn't join any network in `WIFI_LIST` (15 s each). Fix the robot's `secrets.h`, upload again and press RST |
| `No computer has joined "Happy-Robot" yet` | Join the Happy-Robot Wi-Fi from the PC first |
| On Happy-Robot: `HTTP error -1` | The firewall rule from Step 7 is missing, or the server isn't running |
| `No PSRAM!` | Tools → PSRAM → **OPI PSRAM**, then upload again |
| `Sketch too big` when compiling | Tools → Partition Scheme → **16M Flash (3MB APP/9.9MB FATFS)** (Step 8) |
| Away from home: `HTTP error 403` | `ROBOT_KEY` in `secrets.h` doesn't match `brain/robot_key.txt`, or the key file is missing (the server log says which). With Cloudflare Access: check the service token |
| Away from home: `HTTP error 502` or `530` | Cloudflare can't reach the PC: it's off or asleep, the cloudflared service isn't running, or `stt_server.py` isn't |
| Away from home: `HTTP error -1` | No internet on the hotspot, a typo in the hotspot's address in `WIFI_LIST`, or the domain's DNS isn't active on Cloudflare yet |
| Furby answers like Happy, or knows what you told Happy | It was uploaded with Happy's settings: `make upload furby`. Check `Robot: furby` at start-up and `[furby ...]` in the server log |
| Furby never answers in hands-free mode | Whisper writes its name differently: look at the `you    :` lines in the log and add that spelling to `wake_words` in `robots/furby/robot.json` |
| `No secrets.h` when compiling | Upload with `make upload <robot>`, not plain `arduino-cli compile`; in the Arduino IDE copy the robot's `secrets.h` next to the sketch first |
| `make upload`: `secrets.h says ROBOT_NAME ...` | Set `#define ROBOT_NAME` in that folder's `secrets.h` to the folder name |
| Happy uses the wrong network | It takes the first network in `WIFI_LIST` that is in range when it starts: change the order, or press **RST** where the right one is the first in range. The serial monitor lists what it found |
| `You:` is empty / `peak` near 0 | Mic wiring (SD on GPIO 1, L/R to GND) or set `MIC_SLOT = 1` |
| Whisper gets the words wrong | Play `last_recording.wav` and tune `GAIN_SHIFT`; speak 20–30 cm from the mic |
| Answers are slow | Gemma and Whisper share the GPU. Use `--model small` (or `base.en`) or a smaller Gemma |
| Happy calls itself by the wrong name | Edit `robots/happy/personality.md`, then restart the server |
| Text is right but there's no sound, or the sound is bad | See the [text-to-speech guide](../text-to-speech/README.md) |
