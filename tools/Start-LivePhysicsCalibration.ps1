param(
    [string]$Python = "python.exe",
    [string]$Engine = "x64\Release\PlatoVision.exe",
    # Also save the phone video to recordings\<date>_<time>.mp4.
    [switch]$Record,
    # Show the helps on every turn, not only on your own.
    [switch]$AllTurns
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
Push-Location -LiteralPath $root
try {
    # With two Pythons on the PATH, Get-Command returns both: take the first
    # that has the packages, or the first one for the error message below.
    $pythons = @(Get-Command $Python -CommandType Application | ForEach-Object Source)
    $pythonPath = $pythons[0]
    if ($pythons.Count -gt 1) {
        $hasPackages = "import importlib.util as u, sys; sys.exit(any(u.find_spec(m) is None for m in ('numpy', 'scipy', 'sklearn')))"
        foreach ($candidate in $pythons) {
            & $candidate -c $hasPackages
            if ($LASTEXITCODE -eq 0) {
                $pythonPath = $candidate
                break
            }
        }
    }
    $enginePath = (Resolve-Path -LiteralPath $Engine).Path
    $scriptPath = Join-Path $PSScriptRoot "live_physics_calibration.py"
    $matchLogs = Join-Path $PSScriptRoot "match_logs.py"
    $directory = Join-Path $root "live-calibration-data"
    New-Item -ItemType Directory -Path $directory -Force | Out-Null

    & $pythonPath -c "import numpy, scipy, sklearn"
    if ($LASTEXITCODE -ne 0) {
        throw "Install numpy, scipy and scikit-learn in the Python environment selected by -Python."
    }

    # One folder per match in MatchLogs. A match left by a run that was cut
    # off is archived now, marked incomplete.
    $archive = {
        & $pythonPath -I $matchLogs archive --data $directory --out (Join-Path $root "MatchLogs") `
            --recordings (Join-Path $root "recordings") --engine $enginePath
        if ($LASTEXITCODE -ne 0) {
            Write-Warning "The match folders could not be written ($LASTEXITCODE)."
        }
    }
    & $archive

    # A worker from a launcher window that was closed early still holds the
    # folder's lock, and this run's worker would stop with PermissionError.
    & (Join-Path $PSScriptRoot "Stop-CalibrationWorkers.ps1") -Directory $directory -Script $scriptPath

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
        if ($AllTurns) {
            $engineArguments += "--all-turns"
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

    # Every ball's path, for the match folder, runs beside the replay.
    $tracker = $null
    $tracksFile = $null
    $trackExport = Join-Path $root "build\Release\track_export.exe"
    if ($recording -and (Test-Path -LiteralPath $recording)) {
        if (Test-Path -LiteralPath $trackExport) {
            $tracks = Join-Path $directory "tracks"
            New-Item -ItemType Directory -Path $tracks -Force | Out-Null
            $tracksFile = Join-Path $tracks ([System.IO.Path]::GetFileNameWithoutExtension($recording) + ".csv")
            $tracker = Start-Process -FilePath $trackExport -ArgumentList ('"{0}"' -f (Resolve-Path -LiteralPath $recording).Path) `
                -WorkingDirectory $root -PassThru -WindowStyle Hidden `
                -RedirectStandardOutput "$tracksFile.part" -RedirectStandardError "$tracksFile.log"
            # Without its handle held from the start, the process object
            # reports no exit code once it has exited.
            $null = $tracker.Handle
            if (-not $tracker.HasExited) {
                $tracker.PriorityClass = "BelowNormal"
            }
        }
        else {
            Write-Warning "$trackExport is missing (build it with CMake); the match folder will lack object-ball paths."
        }
    }

    # Import even when PlatoVision reported an error, for example a lost
    # stream: the frames recorded until then are still a game.
    if ($recording -and (Test-Path -LiteralPath $recording)) {
        # The recording keeps every frame; its replay saves the shots that the
        # live analysis dropped and replaces this game's live session.
        $newSessions = @(Get-ChildItem -LiteralPath (Join-Path $directory "sessions") -Directory |
            Where-Object { $sessionsBefore -notcontains $_.Name } | ForEach-Object Name)
        $clock = [Diagnostics.Stopwatch]::StartNew()
        try {
            & (Join-Path $PSScriptRoot "Import-Recording.ps1") -Recording $recording -Replace $newSessions -Engine $enginePath
        }
        catch {
            Write-Warning "The replay import failed: $_"
        }
        Write-Host ("Replay import: {0:N0} s" -f $clock.Elapsed.TotalSeconds)
    }
    $workerResult = 0
    if ($engineResult -eq 0) {
        # The collector flushes the last completed shot when PlatoVision exits.
        $clock = [Diagnostics.Stopwatch]::StartNew()
        & $pythonPath $scriptPath $directory --engine $enginePath
        $workerResult = $LASTEXITCODE
        Write-Host ("Calibration pass: {0:N0} s" -f $clock.Elapsed.TotalSeconds)
    }
    if ($tracker) {
        $clock = [Diagnostics.Stopwatch]::StartNew()
        Write-Host "Waiting for the object-ball paths ..."
        $tracker.WaitForExit()
        if ($tracker.ExitCode -eq 0) {
            Move-Item -LiteralPath "$tracksFile.part" -Destination $tracksFile -Force
        }
        else {
            Write-Warning "track_export failed ($($tracker.ExitCode)); see $tracksFile.log"
        }
        Write-Host ("Extra wait for the object-ball paths: {0:N0} s" -f $clock.Elapsed.TotalSeconds)
    }
    $clock = [Diagnostics.Stopwatch]::StartNew()
    & $archive
    Write-Host ("Match folders: {0:N0} s" -f $clock.Elapsed.TotalSeconds)

    # Where each new match's lines and balls parted, and why. Measures only:
    # it changes no profile, law or learning.
    $clock = [Diagnostics.Stopwatch]::StartNew()
    & $pythonPath -I (Join-Path $PSScriptRoot "shot_diagnosis.py") --out (Join-Path $root "MatchLogs") --engine $enginePath
    if ($LASTEXITCODE -ne 0) {
        Write-Warning "The diagnosis failed ($LASTEXITCODE); the match folders are complete."
    }
    Write-Host ("Diagnosis: {0:N0} s" -f $clock.Elapsed.TotalSeconds)
    if ($engineResult -ne 0) {
        exit $engineResult
    }
    exit $workerResult
}
finally {
    Pop-Location
}
