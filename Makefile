.PHONY: list create-scheduled-task restart stop-server start-server check-server check-documents import-fund-website test-voice upload serial robots create-robot

# Plain "make" runs "make list".
.DEFAULT_GOAL := list

# Option names work in any case: voice=bm_george or Voice=bm_george is the same as VOICE=bm_george.
# (make's own names are case sensitive, so each option typed in another case is copied to its real name.)
# A new option must be added to this list.
OPTIONS := PORT BAUD FQBN ROBOT FROM Q VOICE TEXT SPEED
upper = $(subst a,A,$(subst b,B,$(subst c,C,$(subst d,D,$(subst e,E,$(subst f,F,$(subst g,G,$(subst h,H,$(subst i,I,$(subst j,J,$(subst k,K,$(subst l,L,$(subst m,M,$(subst n,N,$(subst o,O,$(subst p,P,$(subst q,Q,$(subst r,R,$(subst s,S,$(subst t,T,$(subst u,U,$(subst v,V,$(subst w,W,$(subst x,X,$(subst y,Y,$(subst z,Z,$1))))))))))))))))))))))))))
$(foreach v,$(.VARIABLES),$(if $(filter command,$(firstword $(origin $v))),\
  $(if $(filter-out $v,$(filter $(OPTIONS),$(call upper,$v))),\
    $(eval override $(call upper,$v) = $$($v)))))

# List every target with its arguments (the default target).
# $(info) and not echo: cmd's echo would print the quotes too. $() keeps the spaces at the start of a line.
list:
	$(info Usage: make <target> [arguments])
	$(info )
	$(info $()  make list                          Show this list (default target))
	$(info $()  make restart                       Restart the Happy Brain server (asks for admin via UAC if needed))
	$(info $()  make stop-server                   Stop the Happy server and LM Studio's server, unload its models to free VRAM (asks for admin if needed))
	$(info $()  make start-server                  Start LM Studio's server (port 1234) again)
	$(info $()  make check-server                  Call the server health endpoint on localhost:8000)
	$(info $()  make check-documents [robot]       Show the documents the robots can answer from)
	$(info $()                                       options: Q="question"  (shows the passages it finds))
	$(info $()  make import-fund-website [robot]   Import afmsagaftrafund.org into a robot's documents (default: happy))
	$(info $()  make test-voice [robot]            Play the Kokoro voices on this PC (default: all English ones; robot: its own voice))
	$(info $()                                       options: VOICE="af_bella bm" TEXT="what to say" SPEED=1.1)
	$(info $()  make create-scheduled-task         Create or replace the Happy Brain autostart task (asks for admin via UAC))
	$(info $()  make upload <robot>                Compile and upload a robot's firmware (ESP32-S3))
	$(info $()                                       options: PORT=$(PORT) BAUD=$(BAUD)  (FQBN is also overridable))
	$(info $()  make serial                        Open a serial monitor on PORT=$(PORT) in a separate window)
	$(info $()                                       options: PORT=$(PORT) BAUD=$(BAUD))
	$(info $()  make robots                        List the robots in $(ROBOTS_DIR))
	$(info $()  make create-robot <name>           Create the folder and files for a new robot)
	$(info $()                                       options: FROM=$(FROM)  (copies secrets.h from another robot))
	$(info )
	$(info Examples:)
	$(info $()  make test-voice                                     # all 28 English voices, one after another)
	$(info $()  make test-voice VOICE="af_bella bm_george"          # only these)
	$(info $()  make test-voice VOICE=bm                            # all British men)
	$(info $()  make test-voice VOICE=am_puck TEXT="Good morning!" SPEED=1.1)
	$(info $()  make test-voice furby                               # the voice and speed from Furby's robot.json)
	$(info $()  make check-documents happy Q="dishwasher error E4"  # what Happy finds for a question)
	$(info $()  make upload happy PORT=COM7                         # upload over another port)
	$(info $()  make create-robot robby FROM=furby                  # new robot with Furby's secrets.h)
	$(info )
	$(info Option names work in any case: VOICE=... or voice=...)
	$(info Robots: $(ROBOTS))
	@:

# Robot firmware upload (override on the command line, e.g. make upload happy PORT=COM7)
PORT   ?= COM3
FQBN   ?= esp32:esp32:esp32s3:PSRAM=opi,FlashSize=16M,PartitionScheme=app3M_fat9M_16MB
# A sketch per kind of robot (happy/, furby/) and libraries/RobotCore with what they share.
# "firmware" in a robot's robot.json picks the sketch (default: happy).
FIRMWARE_DIR := speech-to-text/firmware

# One folder per robot: speech-to-text/robots/<name>/ holds its secrets.h, personality.md, memory.md.
# "make upload happy" builds the sketch with robots/happy/secrets.h. ROBOT=happy works too.
ROBOTS_DIR := speech-to-text/robots
ROBOTS     := $(notdir $(patsubst %/,%,$(wildcard $(ROBOTS_DIR)/*/)))
ROBOT      ?= $(firstword $(filter $(ROBOTS),$(MAKECMDGOALS)))

# Restart the Happy Brain server (scheduled task). Asks for admin via UAC if the old server can't be
# stopped without it, and fails if the old server is still running.
restart:
	powershell -NoProfile -ExecutionPolicy Bypass -File tools/restart_server.ps1

# Stop the Happy brain server (scheduled task + port 8000), then LM Studio's server (port 1234) and
# unload its models, freeing the VRAM/RAM they use. The LM Studio app itself stays open;
# "make restart" or start_happy.ps1 brings the servers back. Asks for admin via UAC if Happy's server
# can't be stopped without it, and fails if something is still running.
stop-server:
	powershell -NoProfile -ExecutionPolicy Bypass -File tools/stop_server.ps1 -LmStudio

# Start LM Studio's server again (same command start_happy.ps1 uses; cmd merges lms's stderr output)
start-server:
	powershell -NoProfile -Command "\$$lms = Join-Path \$$env:USERPROFILE '.lmstudio\bin\lms.exe'; if (Test-Path \$$lms) { cmd /c ('\"' + \$$lms + '\" server start 2>&1') } else { Write-Host 'lms.exe not found - start LM Studio''s server yourself (Developer tab)' }"

# Create (or replace) the Happy Brain scheduled task: starts the server 30 s after Windows starts
# (no logon needed; asks for admin via UAC)
create-scheduled-task:
	powershell -NoProfile -ExecutionPolicy Bypass -File speech-to-text/brain/install_autostart.ps1

check-server:
	curl http://localhost:8000/health

# Show the documents each robot can answer from, and any that couldn't be read:
# make check-documents / make check-documents happy / make check-documents happy Q="how do I charge the battery"
check-documents:
	@powershell -NoProfile -ExecutionPolicy Bypass -File tools/check_documents.ps1 -Robot "$(ROBOT)" -Question "$(Q)"

# Import the public pages of afmsagaftrafund.org into a robot's documents (again = refresh them):
# make import-fund-website / make import-fund-website furby
import-fund-website:
	@powershell -NoProfile -ExecutionPolicy Bypass -File tools/import_fund_website.ps1 -Robot "$(or $(ROBOT),happy)"

# Hear how the Kokoro voices sound, on this PC's speakers (the server isn't needed; Ctrl+C stops):
# make test-voice / make test-voice furby / make test-voice VOICE=bm_george TEXT="Good morning" SPEED=0.9
# VOICE takes several names, or the start of them: VOICE=bm plays all British men.
test-voice:
	@speech-to-text/brain/.venv/Scripts/python.exe -u tools/test_voice.py --robot "$(ROBOT)" --voice "$(VOICE)" --text "$(TEXT)" --speed "$(SPEED)"

BAUD   ?= 115200

# Compile and upload a robot's firmware (ESP32-S3): make upload happy / make upload furby
# A serial monitor holding the port is stopped first; a monitor opens after the upload if the port is detected.
upload:
ifeq ($(ROBOT),)
	$(error Which robot? make upload <name>, one of: $(ROBOTS))
endif
	powershell -NoProfile -ExecutionPolicy Bypass -File tools/upload.ps1 -Port $(PORT) -Fqbn "$(FQBN)" -FirmwareDir $(FIRMWARE_DIR) -Baud $(BAUD) -RobotDir "$(ROBOTS_DIR)/$(ROBOT)"

# The robot names after "upload" are only arguments: nothing to build for them.
$(ROBOTS):
	@:

# List the robots (the folders in speech-to-text/robots).
robots:
	@echo $(ROBOTS)

# Create the folder and files for a new robot: make create-robot <name>
# (personality.md, robot.json, and a secrets.h copied from Happy's; FROM=<robot> copies another one's)
FROM ?= happy
NEW_ROBOT := $(if $(filter create-robot,$(firstword $(MAKECMDGOALS))),$(word 2,$(MAKECMDGOALS)))
create-robot:
ifeq ($(NEW_ROBOT),)
	$(error Which name? make create-robot <name>, e.g. make create-robot furby)
endif
	powershell -NoProfile -ExecutionPolicy Bypass -File tools/create_robot.ps1 -Name "$(NEW_ROBOT)" -RobotsDir $(ROBOTS_DIR) -From "$(FROM)"

# The new name after "create-robot" is only an argument (existing robots already have a rule above).
ifneq ($(NEW_ROBOT),)
ifeq ($(filter $(NEW_ROBOT),$(ROBOTS)),)
$(NEW_ROBOT):
	@:
endif
endif

# Open a serial monitor on the robot's port in a separate window.
serial:
	powershell -NoProfile -Command ". tools/find-arduino-cli.ps1; Start-Process (Find-ArduinoCli) -ArgumentList 'monitor','--port','$(PORT)','--config','baudrate=$(BAUD)'"


