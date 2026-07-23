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

# The FreeWili2 debug device exposes multiple CMSIS-DAP USB interfaces, one per
# on-board processor; interface 0 is the display processor (RP2350B) that runs
# this firmware. Pin it — without the pin OpenOCD grabs whichever enumerates
# first, which can silently target the wrong chip.
#
# OpenOCD's RP2350 reset does NOT reset the DMA block, and firmware DMA channels
# that write SRAM keep running while the cores are halted (the uartkbd UART-RX
# ring runs in endless mode; audio RX streams too). A live channel scribbles over
# OpenOCD's SRAM flash-staging buffers, so keyboard frames end up written to QSPI
# and verify fails with a checksum mismatch. Stop every channel (CTRL.EN=0, then
# CHAN_ABORT) after reset-halt and before programming.
$tcl = @"
cmsis-dap usb interface 0
adapter speed $AdapterKHz
init
reset halt
for {set ch 0} {`$ch < 16} {incr ch} {
    mww [expr {0x50000000 + `$ch * 0x40 + 0x0c}] 0
}
mww 0x50000464 0xFFFF
program {$elfFwd} verify reset exit
"@
$tclFile = "$env:TEMP\fw2_flash.tcl"
Set-Content -Path $tclFile -Value $tcl -Encoding ascii

& $OpenOcd -s $OcdScripts `
    -f "interface/cmsis-dap.cfg" `
    -f "target/rp2350.cfg" `
    -f $tclFile
if ($LASTEXITCODE -ne 0) { throw "openocd program failed ($LASTEXITCODE)" }
Write-Host "FLASHED + reset -> $Elf"
