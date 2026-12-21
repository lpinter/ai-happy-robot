# Create the folder and files for a new robot: speech-to-text/robots/<name>/
#   personality.md  its character (edit it)
#   robot.json      server settings (wake words, voice, speed), and which firmware (hardware) it has:
#                   the same as the robot secrets.h is copied from
#   secrets.h       firmware settings: a copy of another robot's (Wi-Fi, PC address, key), with
#                   this robot's ROBOT_NAME and its own fallback network name
# memory.md is made by the server when the robot first learns something.
#   powershell -File tools/create_robot.ps1 -Name furby [-RobotsDir speech-to-text/robots] [-From happy]
param(
    [Parameter(Mandatory)][string]$Name,
    [string]$RobotsDir = "speech-to-text/robots",
    [string]$From = "happy",        # copy secrets.h from this robot (if it has one)
    [string]$Voice = "af_heart"
)
$ErrorActionPreference = "Stop"

if ($Name -cnotmatch '^[a-z0-9_-]{1,32}$') {
    Write-Host "Robot names use 1-32 lowercase letters, digits, - and _ (e.g. furby)."
    exit 1
}
$dir = Join-Path $RobotsDir $Name
if (Test-Path $dir) {
    Write-Host "$dir already exists - nothing changed."
    exit 1
}
$title = $Name.Substring(0, 1).ToUpper() + $Name.Substring(1)   # furby -> Furby
$utf8 = New-Object System.Text.UTF8Encoding $false               # no BOM (the compiler and json reader)
function Save($file, $text) {
    [IO.File]::WriteAllText((Join-Path (Resolve-Path $dir) $file), $text.Replace("`r`n", "`n"), $utf8)
    Write-Host "  $dir\$file"
}

# firmware settings: start from another robot's secrets.h, else from the example
$source = Join-Path (Join-Path $RobotsDir $From) "secrets.h"
if (-not (Test-Path $source)) {
    $source = "speech-to-text/firmware/secrets.example.h"
}
$lines = Get-Content $source -Encoding UTF8 |
    Where-Object { $_ -notmatch '^\s*(//\s*)?#define\s+(ROBOT_NAME|AP_SSID|CAMERA_UPSIDE_DOWN)\b' -and
                   $_ -notmatch "^// This robot \(the same as its folder name\)" }
$secrets = ($lines -join "`n").TrimEnd() + @"


// This robot (the same as its folder name), and its own network when there is no router.
#define ROBOT_NAME "$Name"
#define AP_SSID    "$title-Robot"
#define CAMERA_UPSIDE_DOWN false   // true: the camera is mounted upside down in the head
"@ + "`n"

$personality = @"
# $title's personality

The robot named "$Name" uses this file: the AI reads it before every answer. Edit it to give $title its own character, then restart the server (make restart).

You are $title, a small desk robot built to learn how AI robotics works.
- You are friendly and curious.
- You keep every answer short: one or two sentences, because you speak out loud.
- You never use emojis, lists or special symbols, because they don't sound right when spoken.
"@ + "`n"

# the same kind of robot as the one it's copied from
$firmware = "happy"
$fromJson = Join-Path (Join-Path $RobotsDir $From) "robot.json"
if (Test-Path $fromJson) {
    $f = (Get-Content $fromJson -Raw -Encoding UTF8 | ConvertFrom-Json).firmware
    if ($f) { $firmware = $f }
}
$robotJson = @"
{
  "firmware": "$firmware",
  "wake_words": ["$Name"],
  "voice": "$Voice",
  "speed": 1.0
}
"@ + "`n"

New-Item -ItemType Directory -Path $dir | Out-Null
Write-Host "Created robot '$Name':"
Save "personality.md" $personality
Save "robot.json" $robotJson
Save "secrets.h" $secrets
Write-Host "  (secrets.h copied from $source)"
Write-Host ""
Write-Host "Next:"
Write-Host "  1. Edit $dir\personality.md (its character) and robot.json (wake words, voice)"
Write-Host "  2. Check $dir\secrets.h (Wi-Fi, PC address)"
Write-Host "  3. make restart          (the server lists the new robot in its log)"
Write-Host "  4. make upload $Name    (with the robot plugged in)"
