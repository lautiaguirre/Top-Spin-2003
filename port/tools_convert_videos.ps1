# One-time conversion of the disc's XMV videos (WMV2 + WMA/ADPCM) to MP4 (H.264 + AAC) next to them
# (game\media\videos\pc\<name>.mp4). The runtime decodes those with Windows Media Foundation (no FFmpeg needed).
param([string]$Game = (Join-Path (Split-Path $PSScriptRoot -Parent) "game"), [switch]$Force)
$ffmpeg = Join-Path (Split-Path $PSScriptRoot -Parent) "third_party\ffmpeg\ffmpeg.exe"
$src = Join-Path $Game "media\videos"
$dst = Join-Path $src "pc"
New-Item -ItemType Directory -Force $dst | Out-Null
$files = Get-ChildItem $src -Filter *.xmv
$i = 0
foreach ($f in $files) {
    $i++
    $out = Join-Path $dst ($f.BaseName + ".mp4")
    if ((Test-Path $out) -and -not $Force) { continue }
    & $ffmpeg -hide_banner -loglevel error -y -i $f.FullName -c:v libx264 -preset veryfast -crf 18 -pix_fmt yuv420p -c:a aac -b:a 160k -movflags +faststart $out
    if ($LASTEXITCODE -ne 0) { Write-Host "FAILED $($f.Name)" } else { Write-Host "[$i/$($files.Count)] $($f.Name)" }
}
