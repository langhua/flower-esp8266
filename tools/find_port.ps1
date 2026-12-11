<#
  find_port.ps1 - locate the USB-serial port of the ESP8266 board.

  Why: Windows keeps Bluetooth virtual ports (COM3/COM4/COM6/COM7 ...) that look
  exactly like a board in `arduino-cli board list`. This script separates the
  real USB-serial chips (CH340 / CP210x / FTDI / PL2303) from those fakes.

  Usage:
    powershell -ExecutionPolicy Bypass -File tools\find_port.ps1
    powershell -ExecutionPolicy Bypass -File tools\find_port.ps1 -Watch
    powershell -ExecutionPolicy Bypass -File tools\find_port.ps1 -Watch -Seconds 120

  -Watch: prints a baseline, then waits for a NEW usb-serial port to appear
          (i.e. you plug the board in while it runs). Ctrl+C to stop.
#>
param(
    [switch]$Watch,
    [int]$Seconds = 60
)

$USB_RE = 'CH34|CH910|CP21|FTDI|FT23|Silicon|PL2303|USB.*(Serial|串行)'

function Get-Ports {
    Get-PnpDevice -Class Ports -PresentOnly -ErrorAction SilentlyContinue
}

function Get-UsbSerialPorts {
    Get-Ports | Where-Object { $_.FriendlyName -match $USB_RE }
}

function Show-Ports {
    $all = Get-Ports
    if (-not $all) {
        Write-Host 'No COM port at all (Windows sees nothing).'
        return
    }
    foreach ($p in $all) {
        if ($p.FriendlyName -match $USB_RE) {
            Write-Host ("  [USB-SERIAL] {0}  <-- board?" -f $p.FriendlyName) -ForegroundColor Green
        }
        else {
            Write-Host ("  [other]      {0}" -f $p.FriendlyName) -ForegroundColor DarkGray
        }
    }
    $bad = Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue |
        Where-Object { $_.Status -ne 'OK' }
    if ($bad) {
        Write-Host ''
        Write-Host 'Devices with a problem (driver missing / not started):' -ForegroundColor Yellow
        foreach ($b in $bad) { Write-Host ("  {0}  {1}  [{2}]" -f $b.Status, $b.FriendlyName, $b.Class) }
    }
}

function Get-PortName {
    param($dev)
    if ($dev.FriendlyName -match '\((COM\d+)\)') { return $Matches[1] }
    return $null
}

Write-Host '=== current COM ports ==='
Show-Ports
Write-Host ''

$usb = Get-UsbSerialPorts
if ($usb) {
    Write-Host 'Board-like port(s) found right now:' -ForegroundColor Green
    foreach ($d in $usb) { Write-Host ("  {0} -> {1}" -f $d.FriendlyName, (Get-PortName $d)) }
    Write-Host ''
    $first = Get-PortName $usb[0]
    if ($first) { Write-Host ("Next step:  tools\flash.cmd {0} esp8266-rc522-modes" -f $first) }
    exit 0
}

if (-not $Watch) {
    Write-Host 'No USB-serial chip is present.' -ForegroundColor Yellow
    Write-Host 'Plug the board in and re-run, or use -Watch to wait for it:' -ForegroundColor Yellow
    Write-Host '  powershell -ExecutionPolicy Bypass -File tools\find_port.ps1 -Watch'
    exit 1
}

$before = @{}
foreach ($d in Get-UsbSerialPorts) { $before[$d.InstanceId] = $true }

Write-Host ("Watching for {0}s - plug the board in now (USB data cable, port on the PC itself)..." -f $Seconds) -ForegroundColor Cyan
$deadline = (Get-Date).AddSeconds($Seconds)
while ((Get-Date) -lt $deadline) {
    foreach ($d in Get-UsbSerialPorts) {
        if (-not $before.ContainsKey($d.InstanceId)) {
            $name = Get-PortName $d
            Write-Host ''
            Write-Host ("FOUND: {0}  ->  {1}" -f $d.FriendlyName, $name) -ForegroundColor Green
            if ($name) { Write-Host ("Next step:  tools\flash.cmd {0} esp8266-rc522-modes" -f $name) }
            exit 0
        }
    }
    Start-Sleep -Milliseconds 400
}

Write-Host ''
Write-Host 'Timed out - nothing appeared on USB.' -ForegroundColor Red
Write-Host 'Check in this order:'
Write-Host '  1) is the power LED on the board lit?           (no -> cable / port / board)'
Write-Host '  2) charge-only cable? use a known data cable     (most common cause)'
Write-Host '  3) rear USB port on the PC, no hub / front panel'
Write-Host '  4) any "unknown device" above? -> CH340 driver missing'
Show-Ports
exit 2
