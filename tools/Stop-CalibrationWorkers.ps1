# Stop calibration workers still running on a data folder.
#
#   .\tools\Stop-CalibrationWorkers.ps1 -Directory live-calibration-data
#
# Start-LivePhysicsCalibration.ps1 starts a hidden worker and stops it when
# PlatoVision exits. Closing the launcher's window ends the launcher before
# that, and the worker keeps running and holds the folder's worker.lock. Every
# later worker on the folder then stops at once with "PermissionError:
# [Errno 13] Permission denied" (seen 2026-12-08: a worker started 2026-12-07
# 19:48 still held the lock through two later games). The launcher runs this
# first.
param(
    [Parameter(Mandatory = $true)][string]$Directory,
    [string]$Script = (Join-Path $PSScriptRoot "live_physics_calibration.py")
)

$ErrorActionPreference = "Stop"
$folder = [System.IO.Path]::GetFullPath($Directory).TrimEnd('\').ToLowerInvariant()
$scriptPath = [System.IO.Path]::GetFullPath($Script).ToLowerInvariant()

# A venv python.exe starts the base interpreter as its child with the same
# command line, so both processes match.
$workers = @(Get-CimInstance Win32_Process -Filter "Name = 'python.exe' OR Name = 'pythonw.exe'" |
    Where-Object {
        $line = "$($_.CommandLine)".ToLowerInvariant()
        $line.Contains($scriptPath) -and ($line.Contains("`"$folder`"") -or $line.Contains("`"$folder\`"") -or
            $line.Contains(" $folder ") -or $line.EndsWith(" $folder"))
    })
foreach ($worker in $workers) {
    Write-Host ("Stopping a calibration worker left running since {0:yyyy-MM-dd HH:mm} (process {1})." -f
        $worker.CreationDate, $worker.ProcessId)
    Stop-Process -Id $worker.ProcessId -Force -ErrorAction SilentlyContinue
}
foreach ($worker in $workers) {
    Wait-Process -Id $worker.ProcessId -Timeout 10 -ErrorAction SilentlyContinue
}
