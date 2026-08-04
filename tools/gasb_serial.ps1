<#
.SYNOPSIS
    Resolve the GASB ONE USB CDC console port by USB VID:PID.

.DESCRIPTION
    Windows COM numbers are not stable, and this bench exposes two Raspberry Pi
    USB serial devices. Only the Pico 2 W's own native CDC interface carries the
    GASB ONE banner and CLI:

        2E8A:0009 interface 0  -> Pico 2 W native USB CDC   (the console)
        2E8A:000C interface 1  -> Debug Probe "U" UART port (unwired by design)

    This script picks the first one and refuses to silently hand back the second.

.PARAMETER Open
    Open a miniterm monitor on the resolved port instead of just printing it.

.PARAMETER BaudRate
    Nominal baud. USB CDC ignores it; tools still require a value.

.EXAMPLE
    pwsh -File tools/gasb_serial.ps1
    pwsh -File tools/gasb_serial.ps1 -Open
#>
[CmdletBinding()]
param(
    [switch] $Open,
    [int] $BaudRate = 115200
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

# Pico 2 W running a pico_stdio_usb application. MI_00 is the CDC data interface;
# MI_02 is the SDK reset interface and never a console.
$ConsolePattern = 'VID_2E8A&PID_0009&MI_00'
# Debug Probe composite: MI_00 is CMSIS-DAP (SWD), MI_01 is the UART bridge.
$ProbeUartPattern = 'VID_2E8A&PID_000C&MI_01'

function Get-PortsMatching {
    param([Parameter(Mandatory)] [string] $DeviceIdPattern)

    Get-CimInstance Win32_PnPEntity |
        Where-Object { $_.DeviceID -like "*$DeviceIdPattern*" -and $_.Name -match '\((COM\d+)\)' } |
        ForEach-Object {
            [pscustomobject]@{
                Port     = [regex]::Match($_.Name, '\((COM\d+)\)').Groups[1].Value
                DeviceId = $_.DeviceID
            }
        }
}

$console = @(Get-PortsMatching -DeviceIdPattern $ConsolePattern)

if ($console.Count -eq 0) {
    $probe = @(Get-PortsMatching -DeviceIdPattern $ProbeUartPattern)

    $message = @(
        'No Pico 2 W USB CDC console found (expected USB 2E8A:0009).'
        ''
        'Check that:'
        '  - the Pico 2 W native Micro-USB cable is connected (not only the Debug Probe),'
        '  - the cable carries data and is not charge-only,'
        '  - firmware with pico_stdio_usb is running and the board is not sitting in BOOTSEL,'
        '  - a previous GDB halt has not left the CDC interface dropped (resume, or replug).'
    )

    if ($probe.Count -gt 0) {
        $message += @(
            ''
            "Found only the Debug Probe UART bridge on $($probe[0].Port). That port is unwired by"
            'design - both RP2350 UARTs are allocated to CRSF and GPS - so it will never print.'
        )
    }

    Write-Error ($message -join [Environment]::NewLine)
    exit 1
}

if ($console.Count -gt 1) {
    $ports = ($console | ForEach-Object { $_.Port }) -join ', '
    Write-Warning "More than one Pico CDC device present ($ports); using $($console[0].Port)."
}

$port = $console[0].Port

if (-not $Open) {
    Write-Output $port
    exit 0
}

Write-Host "Opening $port at $BaudRate (USB CDC ignores baud). Ctrl+] to exit." -ForegroundColor Cyan
python -m serial.tools.miniterm $port $BaudRate
exit $LASTEXITCODE
