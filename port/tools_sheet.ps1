# Builds a contact sheet (4 columns, 240x180 thumbnails with frame labels) from screenshot_*.bmp -> sheet.png
#   -Dir defaults to bin\ (a test run passes its own folder)
param([string]$Pattern = "screenshot_*.bmp", [string]$Out = "sheet.png", [string]$Dir = "")
Add-Type -AssemblyName System.Drawing
$dir = if ($Dir) { $Dir } else { Join-Path $PSScriptRoot "bin" }
$files = Get-ChildItem (Join-Path $dir $Pattern) | Sort-Object LastWriteTime, Name
if (-not $files) { "no screenshots"; exit }
$cols = 4; $tw = 240; $th = 180
$rows = [Math]::Ceiling($files.Count / $cols)
$sheet = New-Object System.Drawing.Bitmap ($cols * $tw), ($rows * $th)
$g = [System.Drawing.Graphics]::FromImage($sheet)
$font = New-Object System.Drawing.Font "Arial", 9
$i = 0
foreach ($f in $files) {
    $img = [System.Drawing.Image]::FromFile($f.FullName)
    $x = ($i % $cols) * $tw; $y = [Math]::Floor($i / $cols) * $th
    $g.DrawImage($img, $x, $y, $tw, $th)
    $g.DrawString(($f.BaseName -replace 'screenshot_TopSpin_', '' -replace 'screenshot_', ''), $font, [System.Drawing.Brushes]::Yellow, $x + 2, $y + 2)
    $img.Dispose(); $i++
}
$g.Dispose()
$sheet.Save((Join-Path $dir $Out), [System.Drawing.Imaging.ImageFormat]::Png)
$sheet.Dispose()
"sheet: $($files.Count) images"
