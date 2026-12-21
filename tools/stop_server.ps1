# Stops Happy's server (the "Happy Brain" scheduled task and what listens on port 8000).
#   -LmStudio   then also stops LM Studio's server and unloads its models: make stop-server
# "make restart" uses this script too, without -LmStudio.
#
# The task runs in Windows' background session, where a normal window may not be allowed to stop the
# server. Then this script asks for administrator rights (UAC), only to stop it. It ends with an error
# (exit code 1) if something is still running after that.

param(
    [int]   $Port = 8000,
    [switch]$LmStudio,
    [switch]$Elevated,            # used by the script itself, in the administrator window
    [string]$TaskName = "Happy Brain",
    [int]   $LmPort = 1234,
    [string]$Lms = (Join-Path $env:USERPROFILE ".lmstudio\bin\lms.exe")
)

$ErrorActionPreference = "Stop"

function Get-Listeners([int]$onPort) {
    @(Get-NetTCPConnection -LocalPort $onPort -State Listen -ErrorAction SilentlyContinue |
        Select-Object -ExpandProperty OwningProcess -Unique)
}

function Stop-Now($message) {
    Write-Host "ERROR: $message" -ForegroundColor Red
    exit 1
}

# --- Happy's server ---
$wasRunning = [bool](Get-Listeners $Port)
Stop-ScheduledTask -TaskName $TaskName -ErrorAction SilentlyContinue
foreach ($id in Get-Listeners $Port) {
    $p = Get-CimInstance Win32_Process -Filter "ProcessId = $id" -ErrorAction SilentlyContinue
    # without the rights to stop a process, its command line is empty too
    if (-not $p -or -not $p.CommandLine) { continue }
    if ($p.CommandLine -notmatch 'stt_server\.py') {
        Stop-Now "port $Port is used by another program ($($p.Name), PID $id), not by Happy's server. It was not stopped."
    }
    Stop-Process -Id $id -Force -ErrorAction SilentlyContinue
}
for ($i = 0; $i -lt 10 -and (Get-Listeners $Port); $i++) { Start-Sleep -Milliseconds 500 }
if ($Elevated) { if (Get-Listeners $Port) { exit 1 } else { exit 0 } }

if (Get-Listeners $Port) {
    Write-Host "Stopping Happy's server needs administrator rights: please answer the Windows prompt."
    try {
        Start-Process powershell.exe -Verb RunAs -Wait -WindowStyle Hidden -ArgumentList `
            "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`" -Elevated -Port $Port -TaskName `"$TaskName`""
    } catch {
        Write-Host "No administrator rights: $($_.Exception.Message)"
    }
}
$left = Get-Listeners $Port
if ($left) {
    $also = if ($LmStudio) { " LM Studio was not stopped either." }
    Stop-Now "Happy's server is STILL RUNNING on port $Port (PID $($left -join ', ')).$also"
}
Write-Host $(if ($wasRunning) { "Happy's server is stopped." } else { "Happy's server was not running." })
if (-not $LmStudio) { exit 0 }

# --- LM Studio's server and models ---
if (-not (Test-Path $Lms)) {
    if (Get-Listeners $LmPort) { Stop-Now "lms.exe not found: stop LM Studio's server yourself (Developer tab)." }
    Write-Host "LM Studio's server is not running."
    exit 0
}
& $Lms unload --all
$unloaded = $LASTEXITCODE -eq 0
& $Lms server stop
for ($i = 0; $i -lt 10 -and (Get-Listeners $LmPort); $i++) { Start-Sleep -Milliseconds 500 }
if (Get-Listeners $LmPort) { Stop-Now "LM Studio's server is STILL RUNNING on port $LmPort. Stop it yourself (Developer tab)." }
if (-not $unloaded) { Stop-Now "LM Studio's server is stopped, but its models could not be unloaded: they may still use graphics memory." }
Write-Host "LM Studio's server is stopped and its models are unloaded."
exit 0
