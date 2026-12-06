# Dot-source this file, then call Find-ArduinoCli: it returns the path of an arduino-cli.exe
# that Windows will run, or $null if there isn't one.
# Smart App Control blocks unsigned programs, and the standalone arduino-cli download isn't
# signed. The copy bundled with the Arduino IDE is signed, so a signed copy is used first.
# The bundled copy uses the same boards, libraries and sketchbook (Arduino15).
function Find-ArduinoCli {
    $candidates = @(
        (Get-Command arduino-cli.exe -All -ErrorAction SilentlyContinue | ForEach-Object Source)
        "$env:LOCALAPPDATA\Programs\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe"
        "$env:ProgramFiles\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe"
    ) | Where-Object { $_ -and (Test-Path $_) } | Select-Object -Unique

    $signed = $candidates | Where-Object { (Get-AuthenticodeSignature $_).Status -eq 'Valid' } |
        Select-Object -First 1
    if ($signed) { return $signed }
    return $candidates | Select-Object -First 1   # unsigned: works only with Smart App Control off
}
