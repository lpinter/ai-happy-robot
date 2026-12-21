# Restarts Happy's server (the "Happy Brain" scheduled task): make restart
#
# stop_server.ps1 stops the old one, and asks for administrator rights (UAC) if that needs them. If the
# old server is still running after that, this script ends with an error and starts nothing.

param(
    [int]$Port = 8000,
    [int]$WaitSeconds = 180,      # for the new server: it loads Whisper and Kokoro first
    [string]$TaskName = "Happy Brain"
)

$ErrorActionPreference = "Stop"
$log = Join-Path $PSScriptRoot "..\speech-to-text\brain\logs\stt_server.log"

function Stop-Now($message) {
    Write-Host "ERROR: $message" -ForegroundColor Red
    exit 1
}

if (-not (Get-ScheduledTask -TaskName $TaskName -ErrorAction SilentlyContinue)) {
    Stop-Now "there is no scheduled task '$TaskName'. Create it with: make create-scheduled-task"
}
& (Join-Path $PSScriptRoot "stop_server.ps1") -Port $Port -TaskName $TaskName
if ($LASTEXITCODE -ne 0) { Stop-Now "no new server was started, so your changes are not active." }
Write-Host "Starting the new server (this can take a minute) ..."

Start-ScheduledTask -TaskName $TaskName
for ($t = 0; $t -lt $WaitSeconds; $t += 2) {
    Start-Sleep -Seconds 2
    if (Get-NetTCPConnection -LocalPort $Port -State Listen -ErrorAction SilentlyContinue) {
        Write-Host "Happy's server is running on port $Port."
        exit 0
    }
    if ($t -ge 6 -and (Get-ScheduledTask -TaskName $TaskName).State -eq "Ready") {
        Stop-Now "the new server stopped while starting. See $(Resolve-Path $log -ErrorAction SilentlyContinue)"
    }
}
Stop-Now "the new server doesn't answer on port $Port after $WaitSeconds seconds. See $(Resolve-Path $log -ErrorAction SilentlyContinue)"
