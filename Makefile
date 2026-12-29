.PHONY: list create-scheduled-task restart stop-server start-server check-server check-documents import-fund-website upload serial robots create-robot

# Plain "make" runs "make list".
.DEFAULT_GOAL := list

# List every target with its arguments (the default target).
list:
	@echo "Usage: make <target> [arguments]"
	@echo ""
	@echo "  make list                          Show this list (default target)"
	@echo "  make restart                       Restart the Happy Brain server (asks for admin via UAC if needed)"
	@echo "  make stop-server                   Stop the Happy server and LM Studio's server, unload its models to free VRAM (asks for admin if needed)"
	@echo "  make start-server                  Start LM Studio's server (port 1234) again"
	@echo "  make check-server                  Call the server health endpoint on localhost:8000"
	@echo "  make check-documents [robot]       Show the documents the robots can answer from"
	@echo "                                       options: Q=\"question\"  (shows the passages it finds)"
	@echo "  make import-fund-website [robot]   Import afmsagaftrafund.org into a robot's documents (default: happy)"
	@echo "  make create-scheduled-task         Create or replace the Happy Brain autostart task (asks for admin via UAC)"
	@echo "  make upload <robot>                Compile and upload a robot's firmware (ESP32-S3)"
	@echo "                                       options: PORT=$(PORT) BAUD=$(BAUD)  (FQBN is also overridable)"
	@echo "  make serial                        Open a serial monitor on PORT=$(PORT) in a separate window"
	@echo "                                       options: PORT=$(PORT) BAUD=$(BAUD)"
	@echo "  make robots                        List the robots in $(ROBOTS_DIR)"
	@echo "  make create-robot <name>           Create the folder and files for a new robot"
	@echo "                                       options: FROM=$(FROM)  (copies secrets.h from another robot)"
	@echo ""
	@echo "Robots: $(ROBOTS)"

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
