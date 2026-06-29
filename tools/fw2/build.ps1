# tools/fw2/build.ps1 — configure + build the FreeWili2 wili8 firmware (wili8jam_freewili2)
# using the Pico VS Code extension's installed toolchain. No global env changes.
#
# Usage:
#   powershell -File tools/fw2/build.ps1            # incremental
#   powershell -File tools/fw2/build.ps1 -Clean     # wipe build dir first
param(
    [string]$BuildDir = "C:/buildfiles/wili8jam_fw2",
    [switch]$Clean
)
$ErrorActionPreference = 'Stop'

$PicoRoot    = "$env:USERPROFILE/.pico-sdk"
$SdkPath     = "$PicoRoot/sdk/2.2.0"
$Toolchain   = "$PicoRoot/toolchain/14_2_Rel1"
$NinjaDir    = "$PicoRoot/ninja/v1.12.1"
$CMakeBin    = "$PicoRoot/cmake/v3.31.5/bin"
$PicotoolDir = "$PicoRoot/picotool/2.2.0-a4/picotool"

foreach ($p in @($SdkPath, $Toolchain, $NinjaDir, $CMakeBin)) {
    if (-not (Test-Path $p)) { throw "Missing Pico tool path: $p" }
}

# Repo root = parent of tools/ (this script is tools/fw2/build.ps1 -> up two).
$RepoRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

$env:Path = "$CMakeBin;$NinjaDir;$Toolchain/bin;$PicotoolDir;$env:Path"
$env:PICO_SDK_PATH = $SdkPath
$env:PICO_TOOLCHAIN_PATH = $Toolchain

if ($Clean -and (Test-Path $BuildDir)) { Remove-Item -Recurse -Force $BuildDir }

cmake -G Ninja -B $BuildDir -S $RepoRoot `
    -DCMAKE_BUILD_TYPE=Release `
    -DPICO_SDK_PATH="$SdkPath" `
    -DPICO_TOOLCHAIN_PATH="$Toolchain" `
    -DPICO_PLATFORM=rp2350 `
    -DWILI8_TARGET=freewili2
if ($LASTEXITCODE -ne 0) { throw "cmake configure failed ($LASTEXITCODE)" }

cmake --build $BuildDir --target wili8jam_freewili2
if ($LASTEXITCODE -ne 0) { throw "build failed ($LASTEXITCODE)" }

$elf = "$BuildDir/wili8jam_freewili2.elf"
if (Test-Path $elf) { Write-Host "BUILD OK -> $elf ($((Get-Item $elf).Length) bytes)" }
else { throw "ELF not produced" }
