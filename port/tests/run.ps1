# F1 test bench: runs scenarios from tests\scenarios\*.psd1 unattended and writes a report.
#   .\tests\run.ps1                       -> every scenario
#   .\tests\run.ps1 -Only exh_melbourne   -> one (or several, comma separated)
#   .\tests\run.ps1 -List
# Each run gets tests\runs\<stamp>\<scenario>\ with events.log (all processes of the run), log_<Module>_<n>.txt,
# fps_<Module>_<n>.csv, screenshots, sheet.png; tests\runs\<stamp>\report.md summarizes everything.
param(
    [string[]]$Only = @(),
    [switch]$List,
    [switch]$Profile,
    [switch]$KeepShots,          # keep the BMP captures (exploration)
    [int]$ShotEvery = 0,         # overrides the scenario capture period
    [int]$TimeoutSec = 0,        # overrides the scenario timeout (quick checks)
    [switch]$Sound,              # audible runs (default: master volume 0, the audio path still runs)
    [switch]$NoShaderCache       # start with an empty shader cache (default: copy bin\shadercache, like the player's)
)
$ErrorActionPreference = "Stop"
$port = Split-Path $PSScriptRoot -Parent
$scenDir = Join-Path $PSScriptRoot "scenarios"
$scenarios = Get-ChildItem $scenDir -Filter *.psd1 | Sort-Object Name | ForEach-Object {
    $s = Import-PowerShellDataFile $_.FullName
    $s.Name = $_.BaseName
    $s
}
if ($List) { $scenarios | ForEach-Object { "{0,-28} {1}" -f $_.Name, $_.Description }; return }
if ($Only.Count) { $want = $Only | ForEach-Object { $_ -split ',' }; $scenarios = $scenarios | Where-Object { $want -contains $_.Name } }
if (-not $scenarios) { throw "no scenarios selected" }

$stamp = Get-Date -Format "yyyyMMdd_HHmmss"
$root = Join-Path $PSScriptRoot "runs\$stamp"
New-Item -ItemType Directory -Force $root | Out-Null
# Snapshot of the binaries: the port can be rebuilt while a long run is going on.
$bin = Join-Path $root "bin"
New-Item -ItemType Directory -Force $bin | Out-Null
Copy-Item (Join-Path $port "bin\TopSpin.exe"), (Join-Path $port "bin\TopSpinCore.dll"), (Join-Path $port "bin\TopSpinCore.pdb") $bin
Copy-Item (Join-Path $port "bin\symbols") $bin -Recurse
Copy-Item (Join-Path $port "bin\launchdata_*.bin") $bin
if (Test-Path (Join-Path $port "bin\override")) { Copy-Item (Join-Path $port "bin\override") $bin -Recurse }   # disc file replacements (mods)
if (-not $NoShaderCache -and (Test-Path (Join-Path $port "bin\shadercache"))) { Copy-Item (Join-Path $port "bin\shadercache") $bin -Recurse }   # same cache the player has
$exe = Join-Path $bin "TopSpin.exe"
$gameDir = Join-Path (Split-Path $port -Parent) "game"
$results = @()

function Stop-Game { Get-Process TopSpin -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue }

function Resolve-Script([string]$v) {
    # "@file" is relative to tests\scenarios
    if ($v.StartsWith("@")) { return "@" + (Join-Path $scenDir $v.Substring(1)) }
    return $v
}

foreach ($s in $scenarios) {
    Stop-Game
    $dir = Join-Path $root $s.Name
    New-Item -ItemType Directory -Force $dir | Out-Null
    Write-Host "== $($s.Name): $($s.Description)"

    # environment for this run (inherited by relaunched processes)
    $vars = @{}
    $vars.TOPSPIN_RUNDIR = $dir
    $vars.TOPSPIN_HANG_SEC = if ($s.HangSec) { $s.HangSec } else { 30 }
    $vars.TOPSPIN_TEST_END = if ($s.End) { $s.End } else { "Menu@2:300" }
    $vars.TOPSPIN_SHOTEVERY = if ($ShotEvery) { $ShotEvery } elseif ($s.ShotEvery) { $s.ShotEvery } else { 900 }
    if ($Profile) { $vars.TOPSPIN_PROFILE = "1" }
    if (-not $Sound) { $vars.TOPSPIN_VOLUME = "0" }
    if ($s.Input) { foreach ($k in $s.Input.Keys) { $vars["TOPSPIN_INPUT_$k"] = Resolve-Script $s.Input[$k] } }
    if ($s.Env) { foreach ($k in $s.Env.Keys) { $vars[$k] = $s.Env[$k] } }
    $saved = @{}
    foreach ($k in $vars.Keys) { $saved[$k] = [Environment]::GetEnvironmentVariable($k); [Environment]::SetEnvironmentVariable($k, [string]$vars[$k]) }

    # clean emulated hard disk for every scenario (reproducible: no saves/caches from earlier runs)
    Remove-Item (Join-Path $bin "xboxhdd") -Recurse -Force -ErrorAction SilentlyContinue
    $argList = @("--game", "`"$gameDir`"")
    if ($s.Xbe) { $argList += @("--xbe", "`"$($s.Xbe)`"") }
    if ($s.LaunchData) { $argList += @("--launchdata", "`"$(Join-Path $bin $s.LaunchData)`"") }
    $timeout = if ($TimeoutSec) { $TimeoutSec } elseif ($s.TimeoutSec) { $s.TimeoutSec } else { 900 }
    $t0 = Get-Date
    Start-Process -FilePath $exe -ArgumentList $argList -WorkingDirectory $bin | Out-Null   # never minimized: a hidden swap chain distorts frame pacing
    foreach ($k in $saved.Keys) { [Environment]::SetEnvironmentVariable($k, $saved[$k]) }

    $events = Join-Path $dir "events.log"
    $result = "TIMEOUT"
    $idle = 0
    while (((Get-Date) - $t0).TotalSeconds -lt $timeout) {
        Start-Sleep -Seconds 2
        $ev = if (Test-Path $events) { Get-Content $events -Raw } else { "" }
        if ($ev -match " PASS ") { $result = "PASS"; break }
        if ($ev -match " FAIL ") { $result = "FAIL"; Start-Sleep -Seconds 2; break }
        if (-not (Get-Process TopSpin -ErrorAction SilentlyContinue)) { $idle++ } else { $idle = 0 }
        if ($idle -ge 3) { $result = "EXITED"; break }
    }
    if ($result -eq "TIMEOUT") {
        # ask the running process for a clean stop so it writes its summary
        New-Item -ItemType File -Force (Join-Path $dir "stop") | Out-Null
        for ($i = 0; $i -lt 10 -and (Get-Process TopSpin -ErrorAction SilentlyContinue); $i++) { Start-Sleep -Milliseconds 500 }
    }
    Start-Sleep -Seconds 1
    Stop-Game
    $secs = [int]((Get-Date) - $t0).TotalSeconds

    # contact sheet
    $shots = Get-ChildItem $dir -Filter "screenshot_*.bmp" -ErrorAction SilentlyContinue
    if ($shots) { & (Join-Path $port "tools_sheet.ps1") -Dir $dir -Out "sheet.png" | Out-Null; if (-not $KeepShots) { $shots | Remove-Item } }

    $ev = if (Test-Path $events) { Get-Content $events } else { @() }
    $results += [pscustomobject]@{ Name = $s.Name; Description = $s.Description; Result = $result; Seconds = $secs; Dir = $dir; Events = $ev }
    Write-Host ("   -> {0} in {1}s" -f $result, $secs)
}

# ---- report
$md = @("# Banco de pruebas $stamp", "", "| Escenario | Resultado | Tiempo | Detalle |", "|---|---|---|---|")
foreach ($r in $results) {
    $why = ($r.Events | Where-Object { $_ -match " (PASS|FAIL) " } | Select-Object -First 1) -replace '^.*? (PASS|FAIL) ', ''
    $md += "| $($r.Name) | **$($r.Result)** | $($r.Seconds) s | $why |"
}
foreach ($r in $results) {
    $md += @("", "## $($r.Name)", "", $r.Description, "", "Carpeta: ``$($r.Dir)``", "")
    $chain = $r.Events | Where-Object { $_ -match " (start|relaunch|end) " } | ForEach-Object { ($_ -split ' ', 5)[3..4] -join ' ' }
    if ($chain) { $md += "Procesos:"; $md += ($chain | ForEach-Object { "- $_" }); $md += "" }
    $perf = $r.Events | Where-Object { $_ -match " frames \d+ avg_fps" } | ForEach-Object { ($_ -split ' ', 5)[3..4] -join ' ' }
    if ($perf) { $md += "Frames:"; $md += ($perf | ForEach-Object { "- $_" }); $md += "" }
    $cnt = $r.Events | Where-Object { $_ -match " count " } | ForEach-Object { ($_ -split ' ', 5)[3..4] -join ' ' }
    if ($cnt) { $md += "Contadores (funciones/características no soportadas):"; $md += ($cnt | ForEach-Object { "- $_" }); $md += "" }
    if (Test-Path (Join-Path $r.Dir "sheet.png")) { $md += "![capturas]($($r.Name)/sheet.png)" }
}
$md | Set-Content -Encoding utf8 (Join-Path $root "report.md")
Write-Host "report: $root\report.md"
foreach ($r in $results) { "{0,-28} {1,-8} {2,5} s" -f $r.Name, $r.Result, $r.Seconds }
