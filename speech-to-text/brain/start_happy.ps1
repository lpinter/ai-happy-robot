# Starts Happy's brain on the PC:
#   1. LM Studio's API server (port 1234)
#   2. stt_server.py         (port 8000)  - Whisper + Gemma
#   3. a serial monitor window on the robot's port (arduino-cli monitor)
#
# Run by hand:   powershell -ExecutionPolicy Bypass -File start_happy.ps1
# At start-up:   see install_autostart.ps1
# Log file:      brain\logs\stt_server.log

param(
    [string]$WhisperModel = "large-v3-turbo",
    [string]$Language     = "en",
    [int]   $Port         = 8000,
    [string]$SerialPort   = "COM3",   # robot's USB port (same as PORT in the Makefile)
    [int]   $Baud         = 115200,
    [switch]$NoMonitor                # don't open the serial monitor window
)

$ErrorActionPreference = "Stop"
$here   = $PSScriptRoot
$logDir = Join-Path $here "logs"
New-Item -ItemType Directory -Force $logDir | Out-Null
$log = Join-Path $logDir "stt_server.log"

function Say($msg) {
    $line = "$(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')  $msg"
    Write-Host $line
    Add-Content -Path $log -Value $line -Encoding utf8
}

Set-Content $log -Value "" -Encoding utf8   # fresh log every start
Say "Starting Happy brain"

# --- 1. LM Studio server ------------------------------------------------------
$lms = Join-Path $env:USERPROFILE ".lmstudio\bin\lms.exe"
if (Test-Path $lms) {
    # lms prints even its success message on stderr; let cmd merge it so PowerShell doesn't treat it as an error
    cmd /c "`"$lms`" server start 2>&1" | ForEach-Object { Say "lms: $_" }
    # wait until it answers (LM Studio may need a moment after start-up)
    # (curl.exe, not Invoke-RestMethod, which can hang on localhost in Windows PowerShell 5.1)
    $up = $false
    for ($i = 0; $i -lt 60 -and -not $up; $i++) {
        $code = curl.exe -s -m 3 -o NUL -w "%{http_code}" http://localhost:1234/v1/models
        if ($code -eq "200") { $up = $true } else { Start-Sleep -Seconds 2 }
    }
    if ($up) { Say "LM Studio is up" } else { Say "LM Studio did not answer within 2 minutes - continuing anyway" }
} else {
    Say "lms.exe not found - start LM Studio's server yourself (Developer tab)"
}

# --- 2. stt_server.py ---------------------------------------------------------
$holders = @(Get-NetTCPConnection -LocalPort $Port -State Listen -ErrorAction SilentlyContinue |
             Select-Object -ExpandProperty OwningProcess -Unique)
if ($holders) {
    # Something holds the port. Only trust it if it answers /health (a few tries, in case it's
    # busy with a request); a hung or half-dead leftover would otherwise block the start for good.
    $healthy = $false
    for ($i = 0; $i -lt 6 -and -not $healthy; $i++) {
        $code = curl.exe -s -m 5 -o NUL -w "%{http_code}" "http://localhost:$Port/health"
        if ($code -eq "200") { $healthy = $true } else { Start-Sleep -Seconds 2 }
    }
    if ($healthy) {
        Say "stt_server.py is already running on port $Port and answers /health. Exiting."
        exit 0
    }
    # Not answering: stop it, but only if it's a leftover stt_server.py - never some other program.
    foreach ($procId in $holders) {
        $p = Get-CimInstance Win32_Process -Filter "ProcessId = $procId" -ErrorAction SilentlyContinue
        if ($p -and $p.CommandLine -match 'stt_server\.py') {
            Say "Port $Port is held by stt_server.py (PID $procId) that doesn't answer /health - stopping it"
            Stop-Process -Id $procId -Force -ErrorAction SilentlyContinue
        } else {
            $name = if ($p) { $p.Name } else { "unknown" }
            Say "Port $Port is held by another program ($name, PID $procId) that doesn't answer /health. Free the port and start again. Exiting."
            exit 1
        }
    }
    for ($i = 0; $i -lt 10 -and (Get-NetTCPConnection -LocalPort $Port -State Listen -ErrorAction SilentlyContinue); $i++) {
        Start-Sleep -Seconds 1
    }
    if (Get-NetTCPConnection -LocalPort $Port -State Listen -ErrorAction SilentlyContinue) {
        Say "Port $Port is still in use after stopping the old server. Exiting."
        exit 1
    }
}

# --- serial monitor ------------------------------------------------------------
# Opens in its own (visible) console window, even though this script runs hidden.
# Skipped if a monitor is already open, the robot isn't plugged in, or arduino-cli is missing.
if (-not $NoMonitor) {
    $running = Get-CimInstance Win32_Process | Where-Object {
        $_.Name -eq 'serial-monitor.exe' -or
        ($_.Name -eq 'arduino-cli.exe' -and $_.CommandLine -match '\smonitor(\s|$)')
    }
    . (Join-Path $PSScriptRoot '..\..\tools\find-arduino-cli.ps1')
    $cli = Find-ArduinoCli
    if ($running) {
        Say "Serial monitor already open - not starting another"
    } elseif (-not $cli) {
        Say "arduino-cli not found - no serial monitor"
    } elseif ([System.IO.Ports.SerialPort]::GetPortNames() -notcontains $SerialPort) {
        Say "$SerialPort not present (robot unplugged?) - no serial monitor"
    } else {
        Say "Opening serial monitor on $SerialPort at $Baud baud"
        Start-Process $cli -ArgumentList 'monitor', '--port', $SerialPort, '--config', "baudrate=$Baud"
    }
}

Say "Starting stt_server.py on port $Port (Whisper '$WhisperModel', language '$Language')"
Set-Location $here
# Use the project's own virtual environment (brain\.venv), not the global Python.
$python = Join-Path $here ".venv\Scripts\python.exe"
if (-not (Test-Path $python)) {
    Say "Virtual environment not found at $python - see speech-to-text\README.md, Step 2"
    exit 1
}
$env:PYTHONIOENCODING = "utf-8"
# Once the Kokoro voice is downloaded, don't ask huggingface.co for it again. On Happy's own
# Wi-Fi network there is no internet, and those lookups stall the start-up for a long time.
# Only when every robot's voice (robots\<name>\robot.json, default af_heart) is downloaded already:
# a new voice is downloaded once, online.
$kokoroCache = Join-Path $env:USERPROFILE ".cache\huggingface\hub\models--hexgrad--Kokoro-82M"
$voices = @("af_heart")
Get-ChildItem (Join-Path $here "..\robots\*\robot.json") -ErrorAction SilentlyContinue | ForEach-Object {
    try { $v = (Get-Content $_.FullName -Raw | ConvertFrom-Json).voice; if ($v) { $voices += $v } } catch {}
}
$missing = @($voices | Select-Object -Unique | Where-Object {
    -not (Get-ChildItem (Join-Path $kokoroCache "snapshots\*\voices\$_.pt") -ErrorAction SilentlyContinue)
})
if ((Test-Path $kokoroCache) -and $missing.Count -eq 0) {
    $env:HF_HUB_OFFLINE = "1"
    Say "Kokoro voices found in the cache - Hugging Face offline mode (no internet needed)"
} else {
    Say "Kokoro voice(s) not downloaded yet: $($missing -join ', ') - starting online to download them"
}
# -u = unbuffered, so lines appear in the log immediately.
# cmd does the redirection so the log stays plain UTF-8 (PowerShell 5.1 would write UTF-16).
# Smart App Control sometimes blocks a Python package's DLL that it allows a moment later (it looks up
# each file's reputation online). Only then: wait and try again, a few times.
$maxTries = 5
for ($try = 1; ; $try++) {
    $before = @(Get-Content $log).Count   # only look at what this try adds to the log
    cmd /c "`"$python`" -u stt_server.py --model $WhisperModel --language $Language --port $Port --save-dir `"$logDir`" >> `"$log`" 2>&1"
    $code = $LASTEXITCODE
    Say "stt_server.py exited with code $code"
    $blocked = Get-Content $log | Select-Object -Skip $before | Select-String -SimpleMatch "Application Control policy has blocked" -Quiet
    if ($code -eq 0 -or -not $blocked -or $try -ge $maxTries) { exit $code }
    Say "Windows Smart App Control blocked a file. Trying again in 20 seconds (try $($try + 1) of $maxTries)"
    Start-Sleep -Seconds 20
}
