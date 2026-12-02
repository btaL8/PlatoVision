param(
    [string]$Python = "python.exe",
    [string]$Engine = "x64\Release\PlatoVision.exe",
    # Also save the phone video to recordings\<date>_<time>.mp4.
    [switch]$Record
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
Push-Location -LiteralPath $root
try {
    $pythonPath = (Get-Command $Python -CommandType Application).Source
    $enginePath = (Resolve-Path -LiteralPath $Engine).Path
    $scriptPath = Join-Path $PSScriptRoot "live_physics_calibration.py"
    $directory = Join-Path $root "live-calibration-data"
    New-Item -ItemType Directory -Path $directory -Force | Out-Null

    & $pythonPath -c "import numpy, scipy, sklearn"
    if ($LASTEXITCODE -ne 0) {
        throw "Install numpy, scipy and scikit-learn in the Python environment selected by -Python."
    }

    $arguments = '"{0}" "{1}" --engine "{2}" --watch' -f $scriptPath, $directory, $enginePath
    $worker = Start-Process -FilePath $pythonPath -ArgumentList $arguments -WorkingDirectory $root `
        -PassThru -WindowStyle Hidden -RedirectStandardOutput (Join-Path $directory "worker.log") `
        -RedirectStandardError (Join-Path $directory "worker-errors.log")
    try {
        if (-not $worker.HasExited) {
            $worker.PriorityClass = "BelowNormal"
        }
        $engineArguments = @("--scrcpy-timed", "--live-calibrate", "live-calibration-data")
        $sessionsBefore = @(Get-ChildItem -LiteralPath (Join-Path $directory "sessions") -Directory -ErrorAction SilentlyContinue |
            ForEach-Object Name)
        $recording = $null
        if ($Record) {
            $recording = Join-Path "recordings" ("{0:yyyy-MM-dd_HH-mm-ss}.mp4" -f (Get-Date))
            $engineArguments += @("--record", $recording)
        }
        & $enginePath @engineArguments
        $engineResult = $LASTEXITCODE
    }
    finally {
        if (-not $worker.HasExited) {
            Stop-Process -InputObject $worker
            $worker.WaitForExit()
        }
    }

    if ($recording -and -not (Test-Path -LiteralPath $recording)) {
        # PlatoVision ended before it could complete the file. The partial
        # recording is readable up to its last complete fragment.
        $partial = [System.IO.Path]::ChangeExtension($recording, ".part.mp4")
        if (Test-Path -LiteralPath $partial) {
            Move-Item -LiteralPath $partial -Destination $recording
        }
    }
    # Import even when PlatoVision reported an error, for example a lost
    # stream: the frames recorded until then are still a game.
    if ($recording -and (Test-Path -LiteralPath $recording)) {
        # The recording keeps every frame; its replay saves the shots that the
        # live analysis dropped and replaces this game's live session.
        $newSessions = @(Get-ChildItem -LiteralPath (Join-Path $directory "sessions") -Directory |
            Where-Object { $sessionsBefore -notcontains $_.Name } | ForEach-Object Name)
        & (Join-Path $PSScriptRoot "Import-Recording.ps1") -Recording $recording -Replace $newSessions -Engine $enginePath
    }
    if ($engineResult -ne 0) {
        exit $engineResult
    }
    # The collector flushes the last completed shot when PlatoVision exits.
    & $pythonPath $scriptPath $directory --engine $enginePath
    exit $LASTEXITCODE
}
finally {
    Pop-Location
}
