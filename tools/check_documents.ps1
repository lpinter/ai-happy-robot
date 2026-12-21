# Shows the documents Happy can answer from: make check-documents
#   -Robot furby       only this robot (default: all)
#   -Question "..."    also show the passages the server finds for a question

param(
    [string]$Robot = "",
    [string]$Question = "",
    [int]   $Port = 8000
)

$ErrorActionPreference = "Stop"
$base = "http://127.0.0.1:$Port"   # not localhost: Windows tries IPv6 first, which costs 2 s
$types = ".pdf", ".txt", ".md"     # as in documents.py

function Stop-Now($message) {
    Write-Host "ERROR: $message" -ForegroundColor Red
    exit 1
}

function Format-Short([string]$text, [int]$width) {
    if ($text.Length -le $width) { return $text }
    $text.Substring(0, $width - 3) + "..."
}

function Write-Row([string]$status, [string]$color, [string]$count, [string]$file, [string]$note = "") {
    Write-Host "  " -NoNewline
    Write-Host $status.PadRight(9) -ForegroundColor $color -NoNewline
    Write-Host ("{0,8}  {1}" -f $count, $file)
    if ($note) { Write-Host (" " * 21 + $note) -ForegroundColor DarkGray }
}

try { $health = Invoke-RestMethod "$base/health" -TimeoutSec 10 }
catch { Stop-Now "Happy's server doesn't answer on port $Port. Start it with: make restart" }
$names = if ($Robot) { @($Robot) } else { @($health.robots) }

foreach ($name in $names) {
    $url = "$base/documents?robot=" + [uri]::EscapeDataString($name)
    if ($Question) { $url += "&q=" + [uri]::EscapeDataString($Question) }
    try { $answer = Invoke-RestMethod $url -TimeoutSec 30 }
    catch {
        $code = if ($_.Exception.Response) { [int]$_.Exception.Response.StatusCode } else { 0 }
        if ($code -eq 404) { Stop-Now "the running server is an old version without documents. Restart it with: make restart" }
        if ($code -eq 503) { Stop-Now "documents are turned off (--no-documents), or the search model isn't loaded yet. See the server log." }
        Stop-Now $_.Exception.Message
    }

    Write-Host ""
    Write-Host "Documents of $name" -ForegroundColor Cyan
    Write-Host "  $($answer.folder)" -ForegroundColor DarkGray
    Write-Host ""

    # files that are in the folder but not in the server's index yet
    $indexed = @($answer.files | ForEach-Object { $_.file })
    $waiting = @()
    if (Test-Path -LiteralPath $answer.folder) {
        $root = (Get-Item -LiteralPath $answer.folder).FullName.TrimEnd('\')
        $waiting = @(Get-ChildItem -LiteralPath $root -Recurse -File |
            Where-Object { $types -contains $_.Extension.ToLower() } |
            ForEach-Object { $_.FullName.Substring($root.Length + 1).Replace('\', '/') } |
            Where-Object { $indexed -notcontains $_ })
    }

    if (-not $indexed -and -not $waiting) {
        Write-Host "  No documents. Copy .pdf, .txt or .md files into the folder above."
    } else {
        Write-Host ("  {0,-9}{1,8}  {2}" -f "STATUS", "PASSAGES", "FILE") -ForegroundColor DarkGray
        $passages = 0; $ready = 0
        foreach ($f in $answer.files) {
            if ($f.error) { Write-Row "PROBLEM" Red "-" $f.file $f.error }
            else { Write-Row "ready" Green $f.passages $f.file; $passages += $f.passages; $ready++ }
        }
        foreach ($f in $waiting) { Write-Row "waiting" Yellow "-" $f "not read yet: try again in a minute, or see the server log" }
        Write-Host ""
        Write-Host "  $ready of $($indexed.Count + $waiting.Count) files ready, $passages passages"
    }

    if ($Question -and $indexed) {
        Write-Host ""
        Write-Host "  Best passages for: $Question" -ForegroundColor Cyan
        Write-Host "  Happy uses those with a score of $($answer.min_score.ToString('0.00')) or more (green)." -ForegroundColor DarkGray
        foreach ($p in $answer.found) {
            $color = if ($p.score -ge $answer.min_score) { "Green" } else { "DarkGray" }
            $where = $p.file + $(if ($p.page) { ", page $($p.page)" })
            Write-Host ""
            Write-Host ("  {0:0.00}  " -f $p.score) -ForegroundColor $color -NoNewline
            Write-Host $where
            Write-Host ("        " + (Format-Short ($p.text -replace '\s+', ' ') 160)) -ForegroundColor DarkGray
        }
    }
}
Write-Host ""
