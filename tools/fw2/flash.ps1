# tools/fw2/flash.ps1 — flash + reset the FreeWili2 firmware over the RP debug probe (SWD)
# with OpenOCD. Programs QSPI flash, verifies, resets to run. No BOOTSEL/picotool race.
#
# Usage: powershell -File tools/fw2/flash.ps1
param(
    [string]$Elf       = "C:/buildfiles/wili8jam_fw2/wili8jam_freewili2.elf",
    [int]$AdapterKHz   = 5000
)
$ErrorActionPreference = 'Stop'

$PicoRoot   = "$env:USERPROFILE/.pico-sdk"
$OpenOcd    = "$PicoRoot/openocd/0.12.0+dev/openocd.exe"
$OcdScripts = "$PicoRoot/openocd/0.12.0+dev/scripts"
foreach ($p in @($OpenOcd, $OcdScripts)) { if (-not (Test-Path $p)) { throw "Missing: $p" } }
if (-not (Test-Path $Elf)) { throw "ELF not found: $Elf (build first)" }

$elfFwd = $Elf -replace '\\','/'
& $OpenOcd -s $OcdScripts `
    -f "interface/cmsis-dap.cfg" `
    -c "adapter speed $AdapterKHz" `
    -f "target/rp2350.cfg" `
    -c "program {$elfFwd} verify reset exit"
if ($LASTEXITCODE -ne 0) { throw "openocd program failed ($LASTEXITCODE)" }
Write-Host "FLASHED + reset -> $Elf"
