# Furby overhaul with ESP32

A classic 1998 Furby that listens, thinks and talks like Happy: an ESP32-S3 inside sends what it
hears to the PC (Whisper → Gemma → Kokoro) and speaks the answer, while the Furby's own motor moves
its eyes, ears, mouth and body.

Furby's original circuit boards are **not used**. The ESP32 connects to the Furby's parts (motor,
speaker, switches, sensors) through their **original plugs**, so the Furby itself stays unchanged and
can be put back together.

- Firmware: [speech-to-text/firmware/furby/](../speech-to-text/firmware/furby/). Its pins and
  what's switched on are in [FurbyConfig.h](../speech-to-text/firmware/furby/FurbyConfig.h).
- Everything Furby shares with Happy (listening, Wi-Fi, the server): [speech-to-text/README.md](../speech-to-text/README.md).
- Upload: `make upload furby PORT=COM5`. Serial Monitor: `make serial PORT=COM5`.

> **Status:** nothing here has run on a real Furby yet. Work through the parts one at a time, and
> switch each one on in `FurbyConfig.h` only once it's wired and checked.

## Contents
1. [Prototype board now, small board later](#1-prototype-board-now-small-board-later)
2. [Furby test bed](#2-furby-test-bed)
3. [Motor with a TB6612FNG](#3-motor-with-a-tb6612fng)
4. [TV remote: learn and send infrared codes](#4-tv-remote-learn-and-send-infrared-codes)
5. [Still to do](#5-still-to-do)

---

## 1. Prototype board now, small board later

The prototype uses the **Freenove-style ESP32-S3-CAM board** (ESP32-S3 N16R8: 16 MB flash, 8 MB PSRAM,
OV5640 camera, two USB-C ports). The final Furby gets a **small ESP32-S3 board running the same code**,
and **no camera**.

Keep this in mind while building the prototype:

- **The camera stays off and unplugged** (`USE_CAMERA = false`). That frees the camera's pins, which
  the switches and sensors use. Don't build anything that needs the camera.
- **Pins are set in one place only:** `FurbyConfig.h`. Moving to the small board means changing pin
  numbers there, not code. Write each wire's job down (the tables below), not only its pin.
- **Use plain GPIO jobs only.** Every pin does something any ESP32-S3 pin can do (digital in/out, PWM,
  interrupt). The one exception is the forehead light sensor: it needs an **ADC1** pin (GPIO 1–10),
  because ADC2 doesn't work while Wi-Fi is on.
- **Avoid these pins on any ESP32-S3 board:** 0 (BOOT button, used as the talk button), 3, 45 and 46
  (strapping pins, read at power-up), 19 and 20 (USB), 26–37 (flash and PSRAM on N8R8/N16R8 modules),
  43 and 44 (the serial log on many boards).
- **Connect to the Furby with plugs, not solder.** Then the same Furby wiring moves to the final board.
- **Power:** the prototype runs from USB. The final Furby will run from its battery box (4 × AA,
  about 6 V; 4.8 V with rechargeables), so pick parts that work from 5–6 V: the TB6612FNG and the
  MAX98357A amplifier do.

### What the final board needs

| Need | Why |
|------|-----|
| **ESP32-S3** | The firmware is built for it |
| **PSRAM, about 2.5 MB or more** (in practice an 8 MB module: N8R8 or N16R8) | The recording, the answer and the mic buffer are kept in PSRAM (about 0.65 + 0.95 + 0.75 MB) |
| **Flash 4 MB or more** | The firmware is about 1.4 MB |
| **About 18 free GPIO** (19 with eye LEDs) | Mic 3, amplifier 3, motor 3, gear sensor and home switch 2, touch and tilt switches 4, light sensor 1, infrared receiver and LED 2 |
| **A 3.3 V regulator that accepts 5–6 V** | To run from the Furby's batteries |

Things to know when choosing it:
- **Many tiny ESP32-S3 boards** (e.g. "Super Mini", "S3-Zero") have **only 2 MB PSRAM**. They'd need
  shorter recording and answer limits (`MAX_SECONDS_*`, `MAX_REPLY_SECONDS`, `MIC_RING_SECONDS` in
  `RobotTuning.h`) and a different PSRAM setting when uploading.
- **The Seeed XIAO ESP32-S3** has 8 MB PSRAM but **only 11 pins** on its edge. It would need fewer
  wires: the mic and the amplifier sharing their clock pins (2 fewer), and the touch switches on one
  ADC pin with resistors (3 fewer). Both need firmware changes.
- **Different flash size:** change `FQBN` in the [Makefile](../Makefile) (e.g. `FlashSize=8M` and a
  matching partition scheme). The code stays the same.

---

## 2. Furby test bed

A 3D-printed plate that holds a breadboard for prototyping and testing, with a holder for a classic
Furby: [3d-printed-parts/furby-test-bed/](3d-printed-parts/furby-test-bed/).

---

## 3. Motor with a TB6612FNG

### How Furby moves

One small DC motor turns a camshaft. The camshaft moves **everything at once**: eyes, eyelids, ears,
mouth, and the body rocking forward. So every pose is a **position of the camshaft**, and the firmware
must always know where the camshaft is. Two sensors tell it:

| Sensor | What it does | How the firmware uses it |
|--------|--------------|--------------------------|
| **Gear sensor** (an infrared LED shining through slots in a gear onto a light sensor) | Blinks about 416 times per camshaft turn | Counts steps. It can't see the direction; the firmware remembers which way it drives |
| **Home switch** (cam switch) | Closes once per turn | Step 0. Corrects the count on every turn |

The motor runs both ways, so it needs an H-bridge: the **TB6612FNG** (1.2 A continuous, 3.2 A peak,
motor voltage 4.5–13.5 V, 3.3 V logic). The firmware only moves the motor while Furby thinks or
speaks, so its noise doesn't get into recordings.

### What you need

- A **TB6612FNG breakout board** (the common red one with 16 pins).
- **JST XH 2.5 mm male headers** to take the Furby's plugs: 2-pin (motor), 4-pin (gear sensor and
  home switch). Solder them to a small piece of perfboard, or onto short wires to the breadboard.
  Ordinary 2.54 mm pin headers fit 2-pin plugs, but on longer plugs the 0.04 mm difference per pin
  adds up.
- A **470–1000 µF capacitor** (10 V or more) for the motor supply.
- A **resistor for the gear sensor's infrared LED**: 150 Ω to start with (see step 3).
- A multimeter.

### Step 1: find the Furby's wires

Batteries out, Furby's plugs disconnected from the board. Check each plug with a multimeter before
connecting anything:

| Plug | Wires | Label on Furby's board | Probably | Check |
|------|-------|------------------------|----------|-------|
| 2-pin | | MOTOR | Motor | A few ohms to ~20 Ω between the two pins |
| 4-pin | Yellow (+), green (−) | Q5 | Gear sensor: light sensor (phototransistor) | See step 3 |
| 4-pin | Two white | S4 | Mouth switch | Closes when tongue is pressed |
| Rear, soldered | Yellow, green | S5 | Home switch | Switches between open and closed once per camshaft turn |

The gear sensor's **infrared LED** isn't on these plugs as far as I can tell from the photos. It may
be among the wires soldered straight to Furby's board. A diode test reads about 1.0–1.3 V in one
direction and nothing in the other on an LED. Note which wire is + (the anode: the red probe when it
reads).

Write down what you find: it isn't certain yet, and the table above should be corrected when it is.

### Step 2: wire the TB6612FNG

| TB6612FNG | Connect to | Notes |
|-----------|-----------|-------|
| **VM** | Motor supply: **5V** pin of the ESP32 board (USB) for the prototype | Later: the Furby's battery box (+) |
| **VCC** | **3V3** of the ESP32 board | The chip's logic supply |
| **GND** (all) | **GND** of the ESP32 board | One common ground for everything, including a separate motor supply |
| **STBY** | **3V3** | Always on. (On a pin, the firmware would have to switch it on) |
| **AIN1** | **GPIO 14** (`PIN_MOTOR_FWD`) | |
| **AIN2** | **GPIO 21** (`PIN_MOTOR_BACK`) | |
| **PWMA** | **GPIO 47** (`PIN_MOTOR_EN`) | Speed, 20 kHz PWM |
| **AO1, AO2** | The Furby's **2-pin motor plug** | Swap them if forward is the wrong way (step 4) |
| BIN1, BIN2, PWMB, BO1, BO2 | Nothing | Channel B is free |

Put the **capacitor across VM and GND**, close to the TB6612 (+ to VM). The motor's start-up current
otherwise dips the supply, and the ESP32 can reset (`Brownout detector was triggered` in the Serial
Monitor).

**USB power:** the ESP32 with Wi-Fi, the speaker and the motor together can be too much for one USB
port. If the ESP32 resets when the motor starts, power **VM from the Furby's battery box** instead
(keep GND common), or lower `MOTOR_DUTY`.

**Never** connect the motor to ESP32 pins directly, and never put more than 3.3 V on a GPIO.

### Step 3: wire the gear sensor and the home switch

| Part | Wiring | Pin |
|------|--------|-----|
| **Home switch** | One wire to **GPIO 3** (`PIN_CAM_HOME`), the other to **GND** (either way round) | Internal pull-up: LOW = home |
| **Gear light sensor** (phototransistor) | **+ (yellow, collector)** to **GPIO 2** (`PIN_GEAR`), **− (green, emitter)** to **GND** | Internal pull-up: LOW = light through a slot |
| **Gear infrared LED** | **3V3 → 150 Ω → LED + … LED − → GND** | About 13 mA. Check first whether the Furby has its own resistor in that wire |

- The gear LED is **always on** in this wiring. Tell me if you want it on a pin, so it's only on
  while the motor runs.
- If the gear sensor never reaches LOW (step 5), it gets too little light: try 100 Ω for the LED
  (at most ~20 mA), or a 10 kΩ pull-up from GPIO 2 to 3V3.
- GPIO 3 is a strapping pin. On the prototype it's fine, because the ESP32-S3 only reads it when a
  special fuse is set. On the final board, put the home switch on a normal pin.

### Step 4: switch the motor on and test the direction

In [FurbyConfig.h](../speech-to-text/firmware/furby/FurbyConfig.h):
```cpp
const bool USE_MOTOR = true;
const MotorDriver MOTOR_DRIVER = TB6612;   // already set
const int MOTOR_DUTY = 150;                // 0-255. Start slow: the gears are 25+ years old
```
Upload (`make upload furby PORT=COM5`) and open the Serial Monitor (`make serial PORT=COM5`, 115200).

At start-up the firmware **looks for home straight away**: the motor turns forward up to two turns.
Without working sensors it stops after 0.3 s and prints `Motor: STOPPED - no steps ...`. That's
expected until step 5 works.

Type these in the Serial Monitor (each followed by Enter):

| Command | Does |
|---------|------|
| `f` | Forward for 0.15 s |
| `b` | Backward for 0.15 s |
| `p` | Prints the step, the gear sensor (0/1) and the home switch (open/closed) |
| `h` | Finds home and counts the steps in one turn |
| `g120` | Goes to step 120 (after `h`) |

1. Type `f` a few times. The motor should move a little each time. Nothing? Check VM, STBY and the
   common GND.
2. Watch which way the mechanism moves with `f`, compared with `b`. If you know which way the Furby
   normally runs (the eyes close, then the mouth opens), and `f` goes the other way, **swap AO1 and
   AO2**. When unsure, just keep it: what matters is that it's the same from now on, because the poses
   are counted forward from home.

### Step 5: check the sensors

1. Type `p`, then `f`, then `p` again, several times. The **gear sensor** value should keep changing
   between 0 and 1. Always 1: the light sensor gets no light (the LED, or the + and − of the sensor
   are swapped). Always 0: it's shorted, or the LED is too bright for it.
2. Keep going with `f` and `p` until the **home switch** shows `closed`. It should close only once per
   turn of the camshaft.
3. Type `h`. Expected: `Motor: home found, 416 steps per turn` (the exact number may differ a little).
   Repeat a few times: it should be the same each time, within a few steps.
   - **Far fewer steps** (e.g. 208): the firmware misses edges; the light signal is weak or slow (see
     step 3).
   - **Very different each time:** the gear sensor flickers. Check the wiring and the LED's light.

### Step 6: find the poses

With home found, step through one turn with `g`, e.g. `g0`, `g40`, `g80`, ... and watch the Furby.
Note the steps where it's:

| Pose | In `FurbyConfig.h` | What it looks like |
|------|--------------------|--------------------|
| Awake, mouth closed | `POSE_IDLE` | Its normal look, between answers |
| Thinking | `POSE_THINK` | e.g. ears up, or eyes half closed |
| Mouth open | `POSE_MOUTH_OPEN` | |
| Mouth closed | `POSE_MOUTH_CLOSED` | Pick one **close to** the open pose, so talking only needs small moves |

Put the numbers in `FurbyConfig.h` (they're `-1` until then, and Furby doesn't use them) and upload
again. Then:
- While Gemma thinks, Furby goes to its thinking pose.
- While it speaks, the mouth follows its voice (`MOUTH_OPEN_AT` sets how loud it must speak to open).
- "Furby, dance!" makes the camshaft do a whole turn.

### Safety built into the firmware

- **Jam stop:** no gear steps for 0.3 s (`MOTOR_STALL_MS`), or running longer than 8 s in one go
  (`MOTOR_MAX_RUN_MS`): the motor stops and stays off until the next restart, or until you type `h`.
- **Rest time:** while talking, it runs at most 6 s in one go, then only 40 % of the time
  (`MOTOR_BUDGET_MS`, `MOTOR_BUDGET_SHARE`), so long answers don't wear out the gears.
- **Brake:** the TB6612 brakes the motor when it stops, so it stops where it should.

### If something goes wrong

| What you see | Likely cause |
|--------------|--------------|
| `Brownout detector was triggered`, the ESP32 restarts when the motor starts | The supply dips: add or enlarge the capacitor, power VM from the batteries, or lower `MOTOR_DUTY` |
| The motor hums but doesn't turn | `MOTOR_DUTY` too low for these old gears: raise it a little (e.g. 180) |
| `Motor: STOPPED - no steps` straight away | The gear sensor isn't counting: step 5 |
| `Motor: only N steps in a whole turn` | The home switch is bouncing or wired to the wrong pins, or the gear sensor misses steps |
| The poses drift slowly | Steps are being missed: improve the gear sensor's light, or lower `MOTOR_DUTY` |
| The motor gets warm | It ran into a stop: check that nothing blocks the mechanism, and lower `MOTOR_DUTY` |

---

## 4. TV remote: learn and send infrared codes

> **Planned, not built yet.** This section is the hardware plan. The firmware and the server don't
> do any of it yet.

Furby learns buttons from your TV's remote and then presses them for you:

- **Learning:** "Furby, learn the TV's power button" → "Point the remote at my forehead and press
  it." → you press the button → "Got it: TV power." Learning a name again replaces it.
- **Using:** "Furby, turn the TV on", "Furby, TV volume up three times", "Furby, channel 5". Gemma
  knows the names of the buttons Furby has learned, and picks the button and how many presses.

A remote sends each button as a pattern of infrared flashes, usually switched on and off at
**38 kHz** (36–40 kHz depending on the brand). Learning records the pattern; sending plays it back
on an infrared LED. The ESP32-S3 has hardware for exactly this (its RMT unit), which nothing else in
the firmware uses.

### The Furby's own parts

The classic Furby has an infrared LED and receiver in its forehead, made for talking to other Furbies.
They're on the **6-pin plug** (check with a multimeter, as in section 3):

| Wires | Label on Furby's board | Probably |
|-------|------------------------|----------|
| Red (+), black (−) | D2 | Infrared LED |
| Brown (−), white (+) | Q3 | Infrared receiver: a bare light sensor (2 wires) |
| Two teal | R29 | Forehead light sensor (`PIN_LIGHT`, section 5) |

So one 6-pin JST XH header connects all three.

### Receiving: add an infrared receiver module

The Furby's receiver **has only two wires, so it's a bare light sensor**. A TV remote's receiver
module has three: it also filters out everything but the 38 kHz flashes and amplifies them. A bare
sensor may catch a remote held a few centimetres away, but it's easily confused by room light, and too
slow for a clean 38 kHz signal.

**Recommended:** a **38 kHz infrared receiver module**, about 1 €. It gives a clean signal, and
catches remotes across a room. Fit it behind the Furby's forehead window, next to the Furby's own
receiver. Leave that one unplugged. Any of these works the same; the firmware doesn't care which:

| Receiver | Where to find it | Notes |
|----------|------------------|-------|
| **VS1838B** | AliExpress, Amazon, eBay, Arduino starter kits (often 10 for a few €) | The easiest to get. Fine for learning; a little less range than Vishay's |
| **TSOP4838** | Mouser, DigiKey, TME, Farnell, local electronics shops | Vishay, the TSOP38238's sibling, just as good |
| TSOP34838, TSOP31238, TSOP38438 | The same shops | Vishay, the same kind of part |
| **KY-022** module | Arduino sensor kits | A VS1838B (or similar) on a small board, often with an LED that blinks when it receives. Bigger, but already has its capacitor |

**Make sure it's 38 kHz** (the "38" in the name) **and runs on 3.3 V** (datasheet: 2.5 or 2.7 V
minimum). Avoid the old TSOP17xx and TSOP18xx parts: they need 5 V, and their pins are in a different
order.

| Pin (looking at the dome, left to right) | Connect to |
|------|-----------|
| 1 **OUT** | **GPIO 4** (`PIN_IR_RECEIVE`, planned) |
| 2 **GND** | GND |
| 3 **VS** (or VCC) | **3V3** (not 5 V: the output would then go up to 5 V) |

This is the order for the VS1838B and the Vishay TSOP4838 / TSOP382xx. **Check yours on its
datasheet or shop page before wiring:** other parts, and especially the KY-022 boards, put the pins
in a different order (on KY-022 they're labelled: S = OUT, middle = VCC, − = GND).

Add a **100 nF capacitor between VS and GND**, close to the module. Its output is LOW while it sees
infrared flashes.

You can still try the Furby's own receiver first: + (white) to GPIO 4, − (brown) to GND, with the
internal pull-up. If learning works with the remote close to the forehead, that's enough for
learning, because Furby never needs to hear the remote from afar.

### Sending: the Furby's LED, with a transistor

A TV needs much more infrared light than a GPIO pin can give (at most ~20 mA). Drive the LED through
a transistor, from 5 V:

```
5V ── 100 Ω ── LED + (red)   LED − (black) ── collector
                                              NPN (2N2222, BC337 or S8050)
GPIO 6 ── 1 kΩ ── base                        emitter ── GND
              └── 10 kΩ ── GND   (keeps the LED off while the ESP32 starts)
```

| Part | Why |
|------|-----|
| **100 Ω** | About 35 mA through the LED. Short range? Go down to 47 Ω (~75 mA) or 33 Ω (~100 mA): fine for an ordinary infrared LED, because a remote's flashes are short |
| **1 kΩ** to the base | Switches the transistor fully on from a 3.3 V pin |
| **10 kΩ** base to GND | A GPIO floats while the ESP32 starts: without this the LED could be on for a moment |
| **GPIO 6** (`PIN_IR_SEND`, planned) | A free camera pin. Not GPIO 4 or 5, which may have pull-ups to 3.3 V on this board for the camera, and would switch the LED on |

**Check the LED works:** look at it through a phone camera (the front camera usually sees infrared)
while sending: it flashes purple-white.

**Range:** the Furby's LED points forward from its forehead, so Furby must face the TV. It's a small
LED meant for a Furby nearby, and it may not be 940 nm like a remote's. If the TV only reacts from
close by, add a **940 nm LED** (e.g. TSAL6200 or any 5 mm 940 nm IR LED) in the same circuit, in
series with the Furby's LED or on its own.

### Things to know

- **Most TVs work:** Samsung, LG, Sony, Philips and most others use 36–40 kHz, which a 38 kHz receiver
  catches. A few devices use 56 kHz or other systems; they'd need a different receiver.
- **Learned buttons are saved in Furby's flash,** so they survive a restart (planned).
- **On the final board** these are two more pins (in the table in section 1).

---

## 5. Still to do

These parts come next, each with its own section here once it's wired:

- **Speaker:** the Furby's own speaker on a MAX98357A amplifier (the same wiring as Happy's).
- **Microphone:** an INMP441 behind the Furby's face (the same wiring as Happy's).
- **Touch and tilt switches:** tummy, back, tongue and tilt (`USE_SENSORS`). Wired straight to the
  ESP32 with internal pull-ups.
- **Forehead light sensor:** on an ADC1 pin (`PIN_LIGHT`).
- **TV remote firmware:** learning and sending infrared codes (section 4), and telling Gemma which
  buttons Furby knows.
- **Battery power:** the battery box, a 3.3 V regulator and the power switch.
- **Choosing the final board,** and moving the pins to it.
