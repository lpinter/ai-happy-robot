# Registers a Windows scheduled task that runs start_happy.ps1 (hidden) 30 s after Windows starts,
# whether or not anyone logs on. If the server crashes, Windows restarts it (up to 3 times,
# 1 minute apart). Registering a start-up task needs admin: the script asks for it (UAC) itself.
#
# "Starts" means a real boot: with Fast Startup on, Shut down + Start only resumes Windows and the
# task does not run (Restart always boots). The script warns if Fast Startup is on.
#
#   Install:    powershell -ExecutionPolicy Bypass -File install_autostart.ps1
#   Remove:     powershell -ExecutionPolicy Bypass -File install_autostart.ps1 -Uninstall
#   Start now:  Start-ScheduledTask -TaskName "Happy Brain"
#   Stop:       Stop-ScheduledTask  -TaskName "Happy Brain"
#   Log:        brain\logs\stt_server.log
#   History:    Task Scheduler > Task Scheduler Library > Happy Brain > History tab
#               (this script turns task history on)

param([switch]$Uninstall, [string]$User = "$env:USERDOMAIN\$env:USERNAME")

$taskName = "Happy Brain"

# (Checked here, before elevating, so the warning shows in your own window.)
# Fast Startup is on when its setting is on AND hibernation is enabled (it uses the hibernation file).
$hiberboot = (Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager\Power' -ErrorAction SilentlyContinue).HiberbootEnabled
$hibernate = (Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control\Power' -ErrorAction SilentlyContinue).HibernateEnabled
if (-not $Uninstall -and $hiberboot -eq 1 -and $hibernate -eq 1) {
    "WARNING: Fast Startup is on, so Shut down + Start does not boot Windows and the task won't run."
    "         Restart works. To turn it off: Control Panel > Power Options > Choose what the power"
    "         buttons do > untick 'Turn on fast startup'."
}

# Start-up tasks can only be registered (and replaced or removed) by an admin: if this window
# isn't elevated, run this script again elevated (UAC prompt), passing on who the task runs as.
$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()
           ).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $isAdmin) {
    $argList = "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`" -User `"$User`""
    if ($Uninstall) { $argList += " -Uninstall" }
    try {
        $p = Start-Process powershell.exe -ArgumentList $argList -Verb RunAs -Wait -PassThru
        if ($p.ExitCode -eq 0) {
            if ($Uninstall) { "Removed scheduled task '$taskName'." }
            else { "Installed scheduled task '$taskName' (in the elevated window). It starts 30 s after Windows starts." }
        } else {
            "The elevated run failed (exit code $($p.ExitCode)). Run this script from an admin window to see the error."
        }
    } catch {
        "Needs admin - the UAC prompt was declined. Nothing changed."
    }
    return
}

$ErrorActionPreference = "Stop"   # any failure -> exit code 1, reported by the non-elevated window

if ($Uninstall) {
    Unregister-ScheduledTask -TaskName $taskName -Confirm:$false
    "Removed scheduled task '$taskName'."
    return
}

$script = Join-Path $PSScriptRoot "start_happy.ps1"

# -NoMonitor: before logon there is no desktop to show the serial monitor window on, and a
# hidden monitor would only hold the robot's COM port. Open one with "make serial" instead.
$action = New-ScheduledTaskAction -Execute "powershell.exe" `
    -Argument "-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File `"$script`" -NoMonitor" `
    -WorkingDirectory $PSScriptRoot

$trigger = New-ScheduledTaskTrigger -AtStartup
$trigger.Delay = "PT30S"   # give Windows and the network 30 s after start-up

$settings = New-ScheduledTaskSettingsSet `
    -ExecutionTimeLimit ([TimeSpan]::Zero) `
    -RestartCount 3 -RestartInterval (New-TimeSpan -Minutes 1) `
    -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries `
    -MultipleInstances IgnoreNew

# S4U = runs as you, without admin rights, whether or not you're logged on (no password stored).
# It runs in the background (no windows) and can't open network shares - local files are fine.
$principal = New-ScheduledTaskPrincipal -UserId $User -LogonType S4U -RunLevel Limited

Register-ScheduledTask -TaskName $taskName -Action $action -Trigger $trigger `
    -Settings $settings -Principal $principal -Force | Out-Null

# Turn on Task Scheduler history (off by default) so Task Scheduler's History tab shows
# each start, crash and restart. It's a machine-wide log setting (we're admin here).
$historyLog = "Microsoft-Windows-TaskScheduler/Operational"
if ((Get-WinEvent -ListLog $historyLog).IsEnabled) {
    "Task Scheduler history is already enabled."
} else {
    wevtutil set-log $historyLog /enabled:true
    "Enabled Task Scheduler history."
}

"Installed scheduled task '$taskName' for $User. It starts 30 s after Windows starts."
