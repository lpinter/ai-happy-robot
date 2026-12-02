.PHONY: restart check-server upload serial

# Robot firmware upload (override on the command line, e.g. make upload PORT=COM7)
PORT   ?= COM3
FQBN   ?= esp32:esp32:esp32s3:PSRAM=opi,FlashSize=16M
SKETCH := speech-to-text/firmware/stt_client

# Restart the Happy Brain server (scheduled task) and free port 8000
restart:
	powershell -NoProfile -Command "Stop-ScheduledTask -TaskName 'Happy Brain'; Get-NetTCPConnection -LocalPort 8000 -State Listen -ErrorAction SilentlyContinue | Select-Object @{Name='Id';Expression='OwningProcess'} -Unique | Stop-Process -Force -ErrorAction SilentlyContinue; Start-Sleep 2; Start-ScheduledTask -TaskName 'Happy Brain'"

check-server:
	curl http://localhost:8000/health

BAUD   ?= 115200

# Compile and upload the stt_client sketch to the robot (ESP32-S3).
# A serial monitor holding the port is stopped first; a monitor opens after the upload if the port is detected.
upload:
	powershell -NoProfile -ExecutionPolicy Bypass -File tools/upload.ps1 -Port $(PORT) -Fqbn "$(FQBN)" -Sketch $(SKETCH) -Baud $(BAUD)

# Open a serial monitor on the robot's port in a separate window.
serial:
	powershell -NoProfile -Command "Start-Process arduino-cli -ArgumentList 'monitor','--port','$(PORT)','--config','baudrate=$(BAUD)'"
