# Analyze every frame of a recorded game and add its shots to the calibration data.
#
#   .\tools\Import-Recording.ps1 recordings\2026-12-02_08-45-32.mp4
#   .\tools\Import-Recording.ps1 recordings\<file>.mp4 -Replace 1796190332311585-1288322660
#
# The live preview skips frames when the analysis falls behind, and a shot
# with too few samples is not saved. The recording keeps every frame, so its
# replay usually saves more shots. -Replace moves the live sessions of the same
# game to live-calibration-data\superseded, so no shot is counted twice. The
# replay is kept only when it saved at least as many shots as those sessions.
param(
    [Parameter(Mandatory = $true)][string]$Recording,
    [string[]]$Replace = @(),
    [string]$Engine = "x64\Release\PlatoVision.exe",
    [string]$Directory = "live-calibration-data"
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
Push-Location -LiteralPath $root
try {
    $enginePath = (Resolve-Path -LiteralPath $Engine).Path
    $recordingPath = (Resolve-Path -LiteralPath $Recording).Path
    $data = Join-Path $root $Directory
    $sessions = Join-Path $data "sessions"
    $staging = Join-Path $data ("replay-staging-{0:yyyyMMddHHmmss}" -f (Get-Date))

    Write-Host "Analyzing every frame of $recordingPath ..."
    # A recording cut short ends in a damaged packet; the decoder reports it
    # on stderr, which must not stop the import. The exit code decides.
    $ErrorActionPreference = "Continue"
    & $enginePath --replay $recordingPath $staging
    $ErrorActionPreference = "Stop"
    if ($LASTEXITCODE -ne 0) {
        throw "The replay failed ($LASTEXITCODE)."
    }

    $countShots = { param($dir) @(Get-ChildItem -LiteralPath $dir -Filter "*.csv" |
        Where-Object { $_.BaseName -match '^\d+$' }).Count }
    $replayed = @(Get-ChildItem -LiteralPath (Join-Path $staging "sessions") -Directory)
    $replayShots = 0
    foreach ($dir in $replayed) { $replayShots += & $countShots $dir.FullName }

    $liveShots = 0
    $liveDirs = @()
    foreach ($id in $Replace) {
        $dir = Join-Path $sessions $id
        if (Test-Path -LiteralPath $dir) {
            $liveDirs += $dir
            $liveShots += & $countShots $dir
        }
    }

    if ($replayShots -eq 0 -or $replayShots -lt $liveShots) {
        Write-Host "Kept the live session: the replay saved $replayShots shots, live saved $liveShots."
        Remove-Item -LiteralPath $staging -Recurse -Force
        exit 0
    }

    if ($liveDirs.Count -gt 0) {
        $superseded = Join-Path $data "superseded"
        New-Item -ItemType Directory -Path $superseded -Force | Out-Null
        foreach ($dir in $liveDirs) {
            Move-Item -LiteralPath $dir -Destination $superseded
        }
    }
    New-Item -ItemType Directory -Path $sessions -Force | Out-Null
    foreach ($dir in $replayed) {
        Move-Item -LiteralPath $dir.FullName -Destination $sessions
    }
    Remove-Item -LiteralPath $staging -Recurse -Force
    Write-Host "Saved $replayShots shots from the recording (live saved $liveShots)."
    exit 0
}
finally {
    Pop-Location
}
