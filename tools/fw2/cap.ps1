# tools/fw2/cap.ps1 — grab a single frame from the EMEET camera aimed at the FreeWili2 LCD.
# Optionally crop to the panel region for display-content verification.
#
# Usage:
#   powershell -File tools/fw2/cap.ps1 -Out shot.png
#   powershell -File tools/fw2/cap.ps1 -Out panel.png -Crop "1300:560:1150:0"   # w:h:x:y (orig 3840x2160)
param(
    [string]$Out  = "C:/buildfiles/wili8jam_fw2/shot.png",
    [string]$Cam  = "EMEET SmartCam C960 4K",
    [string]$Crop = "",      # ffmpeg crop "w:h:x:y" in source pixels; empty = full frame
    [int]$Warmup  = 8        # discard N frames so auto-exposure settles
)
$ErrorActionPreference = 'Stop'
$dir = Split-Path -Parent $Out
if ($dir -and -not (Test-Path $dir)) { New-Item -ItemType Directory -Force -Path $dir | Out-Null }

$vf = "select=gte(n\,$Warmup)"
if ($Crop -ne "") { $vf = "$vf,crop=$Crop" }

& ffmpeg -y -hide_banner -loglevel error -f dshow -rtbufsize 128M -i "video=$Cam" `
    -vf $vf -frames:v 1 $Out
if (-not (Test-Path $Out)) { throw "capture failed" }
Write-Host "CAP OK -> $Out ($((Get-Item $Out).Length) bytes)"
