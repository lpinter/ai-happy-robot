.PHONY: create-scheduled-task restart check-server upload serial robots create-robot

# Robot firmware upload (override on the command line, e.g. make upload happy PORT=COM7)
PORT   ?= COM3
FQBN   ?= esp32:esp32:esp32s3:PSRAM=opi,FlashSize=16M,PartitionScheme=app3M_fat9M_16MB
SKETCH := speech-to-text/firmware/stt_client

# One folder per robot: speech-to-text/robots/<name>/ holds its secrets.h, personality.md, memory.md.
# "make upload happy" builds the sketch with robots/happy/secrets.h. ROBOT=happy works too.
ROBOTS_DIR := speech-to-text/robots
ROBOTS     := $(notdir $(patsubst %/,%,$(wildcard $(ROBOTS_DIR)/*/)))
ROBOT      ?= $(firstword $(filter $(ROBOTS),$(MAKECMDGOALS)))

# Restart the Happy Brain server (scheduled task) and free port 8000
restart:
	powershell -NoProfile -Command "Stop-ScheduledTask -TaskName 'Happy Brain'; Get-NetTCPConnection -LocalPort 8000 -State Listen -ErrorAction SilentlyContinue | Select-Object @{Name='Id';Expression='OwningProcess'} -Unique | Stop-Process -Force -ErrorAction SilentlyContinue; Start-Sleep 2; Start-ScheduledTask -TaskName 'Happy Brain'"

# Create (or replace) the Happy Brain scheduled task: starts the server 30 s after Windows starts
# (no logon needed; asks for admin via UAC)
create-scheduled-task:
	powershell -NoProfile -ExecutionPolicy Bypass -File speech-to-text/brain/install_autostart.ps1

check-server:
	curl http://localhost:8000/health

BAUD   ?= 115200

# Compile and upload the stt_client sketch to a robot (ESP32-S3): make upload happy / make upload furby
# A serial monitor holding the port is stopped first; a monitor opens after the upload if the port is detected.
upload:
ifeq ($(ROBOT),)
	$(error Which robot? make upload <name>, one of: $(ROBOTS))
endif
	powershell -NoProfile -ExecutionPolicy Bypass -File tools/upload.ps1 -Port $(PORT) -Fqbn "$(FQBN)" -Sketch $(SKETCH) -Baud $(BAUD) -RobotDir "$(ROBOTS_DIR)/$(ROBOT)"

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
