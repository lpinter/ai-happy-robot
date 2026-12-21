# Compile and upload a sketch. If a serial monitor is holding the port, stop it
# first. After the upload, open a serial monitor window whenever the port is present.
#   powershell -File tools/upload.ps1 -Port COM5 -Fqbn <fqbn> -Sketch <dir> [-Baud 115200]
#   powershell -File tools/upload.ps1 -Port COM5 -Fqbn <fqbn> -RobotDir <dir> -FirmwareDir <dir> [-Sketch <dir>]
# -RobotDir: a robot's folder (speech-to-text/robots/<name>). Its secrets.h is used for the build,
# through the include path, so nothing is copied or renamed; each robot gets its own build cache.
# -FirmwareDir: the folder with a sketch per kind of robot, and libraries/ with what they share. Which
# sketch: "firmware" in the robot's robot.json (its hardware: "happy" or "furby"); without it, "happy".
param(
    [Parameter(Mandatory)][string]$Port,
    [Parameter(Mandatory)][string]$Fqbn,
    [string]$Sketch = "",
    [int]$Baud = 115200,
    [string]$RobotDir = "",
    [string]$FirmwareDir = ""
)

. (Join-Path $PSScriptRoot 'find-arduino-cli.ps1')
$cli = Find-ArduinoCli
if (-not $cli) {
    Write-Host "arduino-cli not found - install the Arduino IDE (its bundled arduino-cli is signed)."
    exit 1
}

$buildArgs = @()
if ($RobotDir) {
    $robot = Split-Path $RobotDir -Leaf
    if (-not $Sketch) {
        $firmware = "happy"
        $json = Join-Path $RobotDir "robot.json"
        if (Test-Path $json) {
            try { $cfg = Get-Content $json -Raw -Encoding UTF8 | ConvertFrom-Json }
            catch { Write-Host "Can't read $json - $($_.Exception.Message)"; exit 1 }
            if ($cfg.firmware) { $firmware = $cfg.firmware }
        }
        $Sketch = Join-Path $FirmwareDir $firmware
        if (-not (Test-Path (Join-Path $Sketch "$firmware.ino"))) {
            Write-Host "$json asks for the firmware '$firmware', but there is no $Sketch/$firmware.ino"
            exit 1
        }
    }
    $secrets = Join-Path $RobotDir "secrets.h"
    if (-not (Test-Path $secrets)) {
        Write-Host "No $secrets - copy speech-to-text/firmware/secrets.example.h there and fill it in."
        exit 1
    }
    if (Test-Path (Join-Path $Sketch "secrets.h")) {
        Write-Host "$Sketch/secrets.h would be used instead of $secrets - move it into a robot's folder."
        exit 1
    }
    # The robot's name in secrets.h must match its folder (no ROBOT_NAME = happy), or the PC
    # would answer with another robot's personality and memory.
    $m = Select-String -Path $secrets -Pattern '^\s*#define\s+ROBOT_NAME\s+"([^"]*)"' | Select-Object -First 1
    $name = if ($m) { $m.Matches[0].Groups[1].Value } else { "happy" }
    if ($name -ne $robot) {
        Write-Host "$secrets says ROBOT_NAME `"$name`", but the folder is '$robot'. Add: #define ROBOT_NAME `"$robot`""
        exit 1
    }
    $inc = (Resolve-Path $RobotDir).Path -replace '\\', '/'
    if ($inc -match '\s') {   # quotes around it don't survive arduino-cli's build property
        Write-Host "The robot folder's path must not contain spaces: $inc"
        exit 1
    }
    $buildPath = Join-Path (Get-Location) "build/$robot"
    $buildArgs = @('--build-property', "compiler.cpp.extra_flags=-I$inc", '--build-path', $buildPath)
    if ($FirmwareDir) { $buildArgs += @('--libraries', (Join-Path $FirmwareDir "libraries")) }
    Write-Host "Robot: $robot (sketch $Sketch, secrets from $secrets)"
}
if (-not $Sketch) { Write-Host "Which sketch? Give -Sketch, or -RobotDir and -FirmwareDir."; exit 1 }

# Serial monitors: the Arduino IDE's (serial-monitor.exe, run by its arduino-cli daemon)
# and any standalone "arduino-cli monitor" window.
$monitors = Get-CimInstance Win32_Process | Where-Object {
    $_.Name -eq 'serial-monitor.exe' -or
    ($_.Name -eq 'arduino-cli.exe' -and $_.CommandLine -match '\smonitor(\s|$)')
}

if ($monitors) {
    Write-Host "Stopping serial monitor so the upload can use $Port..."
    $monitors | ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
    Start-Sleep -Seconds 1
}

& $cli compile --fqbn $Fqbn @buildArgs --upload --port $Port $Sketch
$result = $LASTEXITCODE

# Wait for the board to reboot and its USB port to come back (up to ~10 s).
$portUp = $false
for ($i = 0; $i -lt 20 -and -not $portUp; $i++) {
    Start-Sleep -Milliseconds 500
    $portUp = [System.IO.Ports.SerialPort]::GetPortNames() -contains $Port
}

if ($portUp) {
    Start-Sleep -Seconds 1   # give the port a moment to settle after it reappears
    Write-Host "Opening serial monitor on $Port at $Baud baud..."
    Start-Process $cli -ArgumentList 'monitor', '--port', $Port, '--config', "baudrate=$Baud"
} else {
    Write-Host "$Port not detected - no serial monitor opened."
}

exit $result
