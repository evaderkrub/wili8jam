# tools/fw2/rtt.ps1 — capture SEGGER RTT channel-0 output over the debug probe for N seconds.
# Starts OpenOCD (leaving the target running), searches RAM for the RTT control block,
# serves channel 0 on a TCP port, reads it, then shuts everything down.
#
# Usage: powershell -File tools/fw2/rtt.ps1 -Seconds 6
param(
    [int]$Seconds = 6,
    [int]$Port    = 9090,
    [int]$AdapterKHz = 5000
)
$ErrorActionPreference = 'Stop'
$PicoRoot   = "$env:USERPROFILE/.pico-sdk"
$OpenOcd    = "$PicoRoot/openocd/0.12.0+dev/openocd.exe"
$OcdScripts = "$PicoRoot/openocd/0.12.0+dev/scripts"

# RP2350 SRAM: 0x20000000, 512 KB.
$ocdArgs = @(
    "-s", $OcdScripts,
    "-f", "interface/cmsis-dap.cfg",
    "-c", "adapter speed $AdapterKHz",
    "-f", "target/rp2350.cfg",
    "-c", "init",
    "-c", "rtt setup 0x20000000 0x80000 `"SEGGER RTT`"",
    "-c", "rtt start",
    "-c", "rtt server start $Port 0"
)
$proc = Start-Process -FilePath $OpenOcd -ArgumentList $ocdArgs -PassThru -NoNewWindow -RedirectStandardError "$env:TEMP\fw2_ocd_err.txt"
Start-Sleep -Milliseconds 1500
try {
    $client = New-Object System.Net.Sockets.TcpClient
    $client.Connect("127.0.0.1", $Port)
    $stream = $client.GetStream()
    $stream.ReadTimeout = 500
    $buf = New-Object byte[] 4096
    $deadline = (Get-Date).AddSeconds($Seconds)
    $sb = New-Object System.Text.StringBuilder
    while ((Get-Date) -lt $deadline) {
        try {
            $n = $stream.Read($buf, 0, $buf.Length)
            if ($n -gt 0) { [void]$sb.Append([System.Text.Encoding]::ASCII.GetString($buf, 0, $n)) }
        } catch [System.IO.IOException] { Start-Sleep -Milliseconds 100 }
    }
    Write-Host "===== RTT channel 0 ====="
    Write-Host $sb.ToString()
    Write-Host "========================="
    $client.Close()
} finally {
    if ($proc -and -not $proc.HasExited) { Stop-Process -Id $proc.Id -Force }
}
