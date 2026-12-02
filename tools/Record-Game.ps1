# Record a game from the timed scrcpy stream to recordings\<date>_<time>.mp4,
# with the live preview, and without calibration.
#
#   .\tools\Record-Game.ps1
#   .\tools\Record-Game.ps1 -Name break-shots
#
# Start the scrcpy server first, as for training. Close the PlatoVision window
# (or press Esc) to finish; the file is completed when the program exits.
# Replay a recording through the analysis with:
#   .\build\Release\replay_video.exe recordings\<file>.mp4 replay-output
param(
    [string]$Engine = "x64\Release\PlatoVision.exe",
    [string]$Name = ""
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
Push-Location -LiteralPath $root
try {
    $enginePath = (Resolve-Path -LiteralPath $Engine).Path
    $stamp = "{0:yyyy-MM-dd_HH-mm-ss}" -f (Get-Date)
    $file = if ($Name) { "{0}_{1}.mp4" -f $stamp, $Name } else { "$stamp.mp4" }
    $recording = Join-Path "recordings" $file
    Write-Host "Recording to $recording"
    & $enginePath --scrcpy-timed --record $recording
    exit $LASTEXITCODE
}
finally {
    Pop-Location
}
