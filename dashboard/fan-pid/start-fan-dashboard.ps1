<#
.SYNOPSIS
  Starts the fan PID dashboard (Control Theory line C) on this laptop.

.DESCRIPTION
  Creates dashboard\fan-pid\.venv on the first run, installs requirements.txt (pyserial, matplotlib)
  and runs fan_dashboard.py. Close the Arduino IDE Serial Monitor first: the serial port is exclusive.

.EXAMPLE
  .\dashboard\fan-pid\start-fan-dashboard.ps1                 # first CH340 / CP210x port found
  .\dashboard\fan-pid\start-fan-dashboard.ps1 -Port COM7
  .\dashboard\fan-pid\start-fan-dashboard.ps1 -Sim            # no hardware: simulated fan
#>
param(
    [string]$Port = "",
    [int]$Baud = 115200,
    [switch]$Sim
)

$ErrorActionPreference = "Stop"
$here = $PSScriptRoot
$venv = Join-Path $here ".venv"
$py = Join-Path $venv "Scripts\python.exe"

if (-not (Test-Path $py)) {
    Write-Host "Creating $venv ..."
    if (Get-Command py -ErrorAction SilentlyContinue) { py -3 -m venv $venv } else { python -m venv $venv }
    if (-not (Test-Path $py)) { throw "Could not create the virtual environment (is Python 3 installed?)." }
    & $py -m pip install --upgrade pip | Out-Null
    & $py -m pip install -r (Join-Path $here "requirements.txt")
    if ($LASTEXITCODE -ne 0) { throw "pip install failed." }
}

$dashArgs = @((Join-Path $here "fan_dashboard.py"), "--baud", "$Baud")
if ($Port) { $dashArgs += @("--port", $Port) }
if ($Sim) { $dashArgs += "--sim" }
& $py @dashArgs
