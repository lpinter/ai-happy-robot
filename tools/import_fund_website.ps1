# Imports the public pages of https://afmsagaftrafund.org/ into a robot's documents, so it can answer
# questions about the AFM & SAG-AFTRA Fund: make import-fund-website [robot]
#   -Robot furby      another robot (default: happy)
#
# The site builds its pages in the browser (JavaScript), so a plain download has no text in it:
# headless Edge (or Chrome) opens each page and the finished page is turned into Markdown. The files
# go to robots/<robot>/documents/AFM SAG-AFTRA Fund/, and the running server picks up the changes by
# itself within about 10 seconds. Only files whose text changed are written again.
#
# Left out: login and registration pages, the news feed (other sites' headlines that change every
# day), and the PDFs and zip files (pictures without text, press scans, financial statements).

param(
    [string]$Robot = "happy",
    [int]   $PageSeconds = 90      # the most one page may take to load
)

$ErrorActionPreference = "Stop"
$site = "https://afmsagaftrafund.org"
$repo = Split-Path $PSScriptRoot -Parent
$robotDir = Join-Path $repo "speech-to-text\robots\$Robot"
$target = Join-Path $robotDir "documents\AFM SAG-AFTRA Fund"

# page on the site -> file name; the name is what the robot says when it tells where an answer is from
$pages = [ordered]@{
    "/"                               = "Fund home page"
    "/AboutUs/AboutTheFund"           = "About the Fund"
    "/AboutUs/ExecutiveLetter"        = "Letter from the Chief Executive"
    "/AboutUs/OurTeam"                = "Fund team and trustees"
    "/AboutUs/PresidentLetter"        = "Letter from the President"
    "/AboutUs/Reports"                = "Fund annual reports"
    "/Funds/AV"                       = "Audiovisual fund"
    "/Funds/SR"                       = "Sound recording fund"
    "/Funds/SRDF"                     = "Sound recordings distribution fund SRDF"
    "/Funds/SRGuidelines"             = "Sound recording distribution guidelines"
    "/Funds/SYM"                      = "Symphonic fund"
    "/Funds/SYMGuidelines"            = "Symphonic distribution guidelines"
    "/NewsAndMedia/Photos"            = "Fund photos"
    "/NewsAndMedia/Videos"            = "Fund videos"
    "/NewsAndMedia/PressArticles"     = "Fund press articles"
    "/Resources/BeneficiaryInformation" = "Beneficiary information"
    "/Resources/Forms"                = "Fund forms"
    "/Resources/Links"                = "Fund links"
    "/Resources/SRDFForms"            = "SRDF forms"
    "/Search/Covered"                 = "Covered recordings"
    "/Search/SRDFCovered"             = "SRDF covered recordings"
    "/Search/Unclaimed"               = "Unclaimed royalties"
}
$notImported = "/NewsAndMedia/Newsfeed", "/Home/Contact"   # the contact page is only a form: see below

# The contact page is a form, so this file is written from the details in the site's footer.
$contact = @"
# Contact | AFM SAG AFTRA

Source: $site/Home/Contact (contact details from the website's footer)

# Contacting the AFM & SAG-AFTRA Fund

AFM & SAG-AFTRA IPRD Fund (Intellectual Property Rights Distribution Fund)
4705 Laurel Canyon Blvd. Suite 400, Valley Village, CA 91607

Phone: 1 (818) 255-7980
- Press 1 for Artist Relations
- Press 2 for the Beneficiary Department

Email: info@afmsagaftrafund.org
Questions about claims on covered recordings: repertoireclaims@afmsagaftrafund.org
Direct deposit questions (handled by EP): directdeposit@ep.com, or www.ep.com/myep

The website also has a contact form at $site/Home/Contact (name, email, phone and message).
Facebook: facebook.com/AFMSAGAFTRAFUND. Instagram: instagram.com/afmsagaftrafund

The AFM & SAG-AFTRA Intellectual Property Rights Distribution Fund, a 501(c)(6) organization, was established by The American Federation of Musicians and Screen Actors Guild - American Federation of Television and Radio Artists.
"@

# Rendered page -> Markdown: headings, paragraphs, lists and tables; menu, footer, forms and the
# login pop-up are left out. Arguments: folder with pages.tsv and the .html files, folder for the .md
$converter = @'
import html.parser, re, sys
from pathlib import Path

SKIP = {"script", "style", "noscript", "svg", "head", "nav", "header", "footer", "form", "button",
        "select", "iframe"}
BLOCK = {"p", "div", "section", "article", "li", "tr", "br", "h1", "h2", "h3", "h4", "h5", "h6",
         "table", "ul", "ol", "dd", "dt", "blockquote", "main"}

class Md(html.parser.HTMLParser):
    def __init__(self):
        super().__init__(convert_charrefs=True)
        self.skip, self.out = 0, []
    def handle_starttag(self, tag, attrs):
        if tag in SKIP:
            self.skip += 1
        elif not self.skip:
            if tag in BLOCK:
                self.out.append("\n")
            if re.fullmatch(r"h[1-6]", tag):
                self.out.append("#" * int(tag[1]) + " ")
            elif tag == "li":
                self.out.append("- ")
            elif tag in ("td", "th"):
                self.out.append(" | ")
    def handle_endtag(self, tag):
        if tag in SKIP:
            self.skip = max(0, self.skip - 1)
        elif not self.skip and tag in BLOCK:
            self.out.append("\n")
    def handle_startendtag(self, tag, attrs):
        if tag == "br" and not self.skip:
            self.out.append("\n")
    def handle_data(self, data):
        if not self.skip:
            self.out.append(re.sub(r"\s+", " ", data))

def convert(src, url):
    p = Md()
    p.feed(src)
    md, last = [], None
    for line in "".join(p.out).split("\n"):
        line = re.sub(r"^(\| )+", "| ", re.sub(r" +", " ", line).strip())
        if line in ("-", "|", "#", "##", "###"):
            line = ""
        if not (line == "" and last == ""):
            md.append(line)
        last = line
    text = "\n".join(md).strip()
    text = re.sub(r"\n\n(?=- )", "\n", text)   # list items on consecutive lines
    text = re.sub(r"\n*Your session has expired\s*Please log in to continue, or logout\.\s*", "\n", text)
    title = re.search(r"<title>(.*?)</title>", src, re.S)
    title = title.group(1).strip() if title else ""
    if title:
        text = re.sub("^" + re.escape(title) + r"\n+", "", text.strip())
    return (f"# {title}\n\n" if title else "") + f"Source: {url}\n\n" + text.strip() + "\n"

rendered, out = Path(sys.argv[1]), Path(sys.argv[2])
for row in (rendered / "pages.tsv").read_text(encoding="utf-8").splitlines():
    key, url, name = row.split("\t")
    md = convert((rendered / f"{key}.html").read_text(encoding="utf-8"), url)
    (out / f"{name}.md").write_text(md, encoding="utf-8", newline="\n")
'@

function Stop-Now($message) {
    Write-Host "ERROR: $message" -ForegroundColor Red
    exit 1
}

function Find-Browser {
    foreach ($p in "${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe",
                   "$env:ProgramFiles\Microsoft\Edge\Application\msedge.exe",
                   "$env:ProgramFiles\Google\Chrome\Application\chrome.exe",
                   "$env:LOCALAPPDATA\Google\Chrome\Application\chrome.exe") {
        if ($p -and (Test-Path -LiteralPath $p)) { return $p }
    }
    Stop-Now "neither Edge nor Chrome was found: one is needed to open the site's pages"
}

# The finished page as the browser shows it (UTF-8), or "" if it didn't load in time.
function Get-RenderedPage([string]$browser, [string]$url, [string]$profile) {
    $info = New-Object System.Diagnostics.ProcessStartInfo $browser
    $info.Arguments = "--headless=new --disable-gpu --no-first-run --virtual-time-budget=15000 " +
                      "--user-data-dir=`"$profile`" --dump-dom `"$url`""
    $info.UseShellExecute = $false
    $info.CreateNoWindow = $true
    $info.RedirectStandardOutput = $true
    $info.RedirectStandardError = $true
    $info.StandardOutputEncoding = [Text.Encoding]::UTF8
    $process = [Diagnostics.Process]::Start($info)
    $process.StandardError.ReadToEndAsync() | Out-Null   # read, or a full pipe blocks the browser
    $html = $process.StandardOutput.ReadToEndAsync()
    if (-not $process.WaitForExit($PageSeconds * 1000)) {
        try { $process.Kill() } catch {}
        return ""
    }
    $html.Result
}

function Write-IfChanged([string]$path, [string]$text) {
    if ((Test-Path -LiteralPath $path) -and
        [IO.File]::ReadAllText($path, [Text.Encoding]::UTF8) -eq $text) { return $false }
    [IO.File]::WriteAllText($path, $text, (New-Object Text.UTF8Encoding $false))
    $true
}

if (-not (Test-Path -LiteralPath $robotDir)) { Stop-Now "there is no robot '$Robot' in $(Split-Path $robotDir)" }
$python = Join-Path $repo "speech-to-text\brain\.venv\Scripts\python.exe"
if (-not (Test-Path -LiteralPath $python)) {
    $python = (Get-Command py, python -ErrorAction SilentlyContinue | Select-Object -First 1).Source
    if (-not $python) { Stop-Now "Python was not found (speech-to-text\brain\.venv, py or python)" }
}
$browser = Find-Browser

# Pages the site lists that this script doesn't know yet: worth adding to $pages above.
try {
    $sitemap = [xml](Invoke-WebRequest "$site/sitemap.xml" -UseBasicParsing -TimeoutSec 30).Content
    $new = @($sitemap.urlset.url.loc | ForEach-Object { ([uri]$_).AbsolutePath } |
        Where-Object { $_ -notlike "/Account/*" -and -not $pages.Contains($_) -and $notImported -notcontains $_ })
    if ($new) { Write-Host "Not imported, new on the site: $($new -join ', ')" -ForegroundColor Yellow }
} catch {
    Write-Host "(couldn't read the site's sitemap: $($_.Exception.Message))" -ForegroundColor DarkGray
}

$work = Join-Path ([IO.Path]::GetTempPath()) ("fund-website-" + [guid]::NewGuid().ToString("N"))
$rendered = Join-Path $work "rendered"
$converted = Join-Path $work "md"
New-Item -ItemType Directory -Force $rendered, $converted | Out-Null
try {
    Write-Host "Opening $($pages.Count) pages of $site ..."
    $rows = @(); $failed = @(); $i = 0
    foreach ($path in $pages.Keys) {
        $i++
        $url = $site + $path
        Write-Host ("  {0,2}/{1}  {2}" -f $i, $pages.Count, $path)
        $page = Get-RenderedPage $browser $url (Join-Path $work "browser")
        if ($page.Length -lt 1000) { $failed += $path; continue }
        $key = "page$i"
        [IO.File]::WriteAllText((Join-Path $rendered "$key.html"), $page, (New-Object Text.UTF8Encoding $false))
        $rows += "$key`t$url`t$($pages[$path])"
    }
    if (-not $rows) { Stop-Now "no page of $site could be opened. Is the PC online?" }
    [IO.File]::WriteAllText((Join-Path $rendered "pages.tsv"), ($rows -join "`n"), (New-Object Text.UTF8Encoding $false))

    $script = Join-Path $work "to_markdown.py"
    [IO.File]::WriteAllText($script, $converter, (New-Object Text.UTF8Encoding $false))
    & $python -I $script $rendered $converted
    if ($LASTEXITCODE -ne 0) { Stop-Now "the pages could not be turned into text (see the Python error above)" }

    New-Item -ItemType Directory -Force $target | Out-Null
    $changed = 0; $same = 0; $thin = @()
    foreach ($file in Get-ChildItem -LiteralPath $converted -Filter *.md) {
        $text = [IO.File]::ReadAllText($file.FullName, [Text.Encoding]::UTF8)
        if (($text -split "`n").Count -lt 6) { $thin += $file.BaseName }   # only a title: the page didn't render
        if (Write-IfChanged (Join-Path $target $file.Name) $text) { $changed++ } else { $same++ }
    }
    if (Write-IfChanged (Join-Path $target "Contacting the Fund.md") ($contact.Replace("`r`n", "`n") + "`n")) { $changed++ } else { $same++ }

    # files of pages that are no longer imported (this folder holds only what this script writes)
    $keep = @($pages.Values | ForEach-Object { "$_.md" }) + "Contacting the Fund.md"
    $removed = @(Get-ChildItem -LiteralPath $target -Filter *.md |
        Where-Object { $keep -notcontains $_.Name })
    $removed | Remove-Item -Force

    Write-Host ""
    Write-Host "Saved in $target" -ForegroundColor Green
    Write-Host "  $changed files new or changed, $same unchanged, $($removed.Count) removed"
    foreach ($p in $failed) { Write-Host "  Didn't load, the old copy is kept: $p" -ForegroundColor Yellow }
    foreach ($p in $thin) { Write-Host "  Almost no text, check it: $p.md" -ForegroundColor Yellow }
    Write-Host "  The server reads the changes within about 10 seconds. Check with: make check-documents $Robot"
} finally {
    Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue
}
