[CmdletBinding()]
param(
    [Parameter(Mandatory)][ValidatePattern('^[0-9a-fA-F]{7,40}$')][string]$Commit,
    [string]$EngineRoot = 'E:/Game/UE_5.8',
    [string]$OutputDirectory = "$env:SystemDrive/RTPS-G",
    [ValidateRange(30, 3600)][int]$EditorTimeoutSeconds = 900
)

$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
$runId = "$(Get-Date -Format yyyyMMdd-HHmmss)-$([guid]::NewGuid().ToString('N').Substring(0, 8))"
$run = (New-Item -ItemType Directory -Path (Join-Path $OutputDirectory $runId) -Force).FullName
$worktree = Join-Path $run 'Source'
$runtimeReport = Join-Path $run 'editor-result.json'
$progressFile = Join-Path $run 'editor-stage.txt'
$editorLog = Join-Path $run 'Editor.log'
$report = [ordered]@{
    commit = $Commit
    result = 'FAIL'
    stage = 'preflight'
    message = $null
    editor_log = $editorLog
    graph = $null
    cases = @()
    s05 = $null
    s06 = $null
    s07 = $null
    s08 = $null
    s09 = $null
    s10 = $null
    s11 = $null
    s12 = $null
}
$checkedOut = $false
$editor = $null

function Invoke-GrassStage($name, $verifier, $featureFile, $directoryVariable) {
    $key = $name.ToLowerInvariant()
    if (!(Test-Path -LiteralPath (Join-Path $worktree "Tools/$verifier")) -and
        (!$featureFile -or !(Test-Path -LiteralPath (Join-Path $worktree $featureFile)))) {
        $report[$key] = @{ result = 'SKIPPED'; reason = "The selected commit predates $name." }
        return
    }

    $report.stage = "$key/editor_startup"
    $directory = (New-Item -ItemType Directory -Path (Join-Path $run $name)).FullName
    $runtimeReport = Join-Path $directory "$name-result.json"
    $log = Join-Path $directory 'Editor.log'
    $cuts = Join-Path $directory 'cuts.jsonl'
    $record = [ordered]@{ editor_log = $log; runtime_report = $runtimeReport; observation = $null }
    $report[$key] = $record
    Write-Host "Running $name grass verification"
    # Keep PIE collision and timer steps independent of the hidden editor's background throttle.
    $arguments = @(('"{0}"' -f $project), ('-ExecutePythonScript="{0}"' -f (Join-Path $PSScriptRoot $verifier)),
        ('-abslog="{0}"' -f $log),
        '-unattended', '-NoSplash', '-NoSourceControl', '-NoSound', '-benchmark', '-fps=60')
    if ($key -in 's09', 's10') {
        $arguments += '-NullRHI'
    } elseif ($key -ne 's11') {
        $record.cuts = $cuts
        $arguments += '-RTPSGrassCutJson="{0}"' -f $cuts
    }
    if ($key -eq 's06') {
        $record.removals = Join-Path $directory 'removals.jsonl'
        $arguments += '-RTPSGrassStumpJson="{0}"' -f $record.removals
    }
    $previousDirectory = [Environment]::GetEnvironmentVariable($directoryVariable)
    try {
        [Environment]::SetEnvironmentVariable($directoryVariable, $directory)
        $process = Start-Process -FilePath $editorExe -ArgumentList $arguments -WorkingDirectory $worktree -WindowStyle Hidden -PassThru
    } finally {
        [Environment]::SetEnvironmentVariable($directoryVariable, $previousDirectory)
    }
    try {
        $exited = $process.WaitForExit($EditorTimeoutSeconds * 1000)
        if (Test-Path -LiteralPath $runtimeReport -PathType Leaf) {
            $result = Get-Content -LiteralPath $runtimeReport -Raw | ConvertFrom-Json
            $record.observation = $result
            $report.stage = "$key/$($result.stage)"
            if ($result.result -eq 'FAIL') { throw $result.error }
        }
        if (!$exited) { throw "$name editor verification timed out after $EditorTimeoutSeconds seconds." }
        if ($record.observation.result -ne 'PASS') {
            throw "$name editor exited with code $($process.ExitCode) before verification completed. See $name/Editor.log."
        }
        if ($process.ExitCode -ne 0) {
            $report.stage = "$key/editor_shutdown"
            throw "$name editor exited with code $($process.ExitCode). See $name/Editor.log."
        }
    } finally {
        if (!$process.HasExited) {
            Stop-Process -Id $process.Id
            $process.WaitForExit()
        }
    }
}

try {
    $sha = git -C $repo rev-parse --verify --quiet "${Commit}^{commit}"
    if ($LASTEXITCODE -ne 0) { throw "Commit $Commit is unavailable locally." }
    $report.commit = $sha
    $engine = (Resolve-Path -LiteralPath $EngineRoot).Path
    $version = Get-Content -LiteralPath (Join-Path $engine 'Engine/Build/Build.version') -Raw | ConvertFrom-Json
    $editorExe = Join-Path $engine 'Engine/Binaries/Win64/UnrealEditor.exe'
    $build = Join-Path $engine 'Engine/Build/BatchFiles/Build.bat'
    if ($version.MajorVersion -ne 5 -or $version.MinorVersion -ne 8 -or
        !(Test-Path -LiteralPath $editorExe -PathType Leaf) -or !(Test-Path -LiteralPath $build -PathType Leaf)) {
        throw 'EngineRoot must point to an Unreal Engine 5.8 installation.'
    }
    $report.engine_version = "$($version.MajorVersion).$($version.MinorVersion).$($version.PatchVersion)"

    $report.stage = 'checkout'
    Write-Host "Checking out $sha"
    git -C $repo worktree add --detach $worktree $sha *> (Join-Path $run 'Checkout.log')
    if ($LASTEXITCODE -ne 0) { throw 'Git worktree checkout failed. See Checkout.log.' }
    $checkedOut = $true
    git -C $worktree lfs pull -I 'Content/**' *> (Join-Path $run 'LFS.log')
    if ($LASTEXITCODE -ne 0) { throw 'Git LFS download failed. See LFS.log.' }

    $report.stage = 'build'
    Write-Host 'Building the UE 5.8 editor target'
    $project = Join-Path $worktree 'RTPS.uproject'
    & $build RTPSEditor Win64 Development "-Project=$project" -WaitMutex -NoHotReloadFromIDE -MaxParallelActions=2 *> (Join-Path $run 'Build.log')
    if ($LASTEXITCODE -ne 0) { throw 'Editor target build failed. See Build.log.' }

    $report.stage = 'editor_startup'
    Write-Host 'Running grass verification in the editor'
    $python = Join-Path $run 'VerifyGrass.py'
    Copy-Item -LiteralPath "$PSScriptRoot/Verify-RTPSGrass.py" -Destination $python
    $arguments = @(('"{0}"' -f $project), ('-ExecutePythonScript="{0}"' -f $python),
        ('-abslog="{0}"' -f $editorLog), '-unattended', '-NoSplash', '-NoSourceControl', '-NoSound')
    $editor = Start-Process -FilePath $editorExe -ArgumentList $arguments -WorkingDirectory $worktree -WindowStyle Hidden -PassThru
    if (!$editor.WaitForExit($EditorTimeoutSeconds * 1000)) {
        if (Test-Path -LiteralPath $progressFile) { $report.stage = Get-Content -LiteralPath $progressFile -Raw }
        throw "Editor verification timed out after $EditorTimeoutSeconds seconds."
    }
    if (!(Test-Path -LiteralPath $runtimeReport -PathType Leaf)) {
        if (Test-Path -LiteralPath $progressFile) { $report.stage = Get-Content -LiteralPath $progressFile -Raw }
        throw "Editor exited with code $($editor.ExitCode) without a result. See Editor.log."
    }
    $result = Get-Content -LiteralPath $runtimeReport -Raw | ConvertFrom-Json
    $report.stage = $result.stage
    $report.graph = $result.graph
    $report.cases = @($result.cases)
    if ($result.result -ne 'PASS') { throw $result.message }
    if ($editor.ExitCode -ne 0) {
        $report.stage = 'editor_shutdown'
        throw "Editor exited with code $($editor.ExitCode). See Editor.log."
    }

    Invoke-GrassStage 'S05' 'Verify-RTPSGrassCutPieces.py' 'Content/Materials/NS_GrassCutPieces.uasset' 'RTPS_GRASS_PIECE_TEST_DIR'
    Invoke-GrassStage 'S06' 'Verify-RTPSGrassStumps.py' 'Source/RTPS/Private/Grass/RTPSGrassStumpSubsystem.cpp' 'RTPS_GRASS_STUMP_TEST_DIR'
    Invoke-GrassStage 'S07' 'Verify-RTPSGrassMoisture.py' $null 'RTPS_GRASS_MOISTURE_TEST_DIR'
    Invoke-GrassStage 'S08' 'Verify-RTPSVegetationGrid.py' 'Source/RTPS/Private/Grass/RTPSVegetationGridSubsystem.cpp' 'RTPS_VEGETATION_GRID_TEST_DIR'
    Invoke-GrassStage 'S09' 'Verify-RTPSVegetationFire.py' 'Source/RTPS/Private/Grass/RTPSVegetationFire.cpp' 'RTPS_VEGETATION_FIRE_TEST_DIR'
    Invoke-GrassStage 'S10' 'Verify-RTPSBurntVegetation.py' $null 'RTPS_BURNT_VEGETATION_TEST_DIR'
    Invoke-GrassStage 'S11' 'Verify-RTPSVegetationFireEffects.py' 'Content/Materials/VegetationFire/NS_VegetationFire.uasset' 'RTPS_FIRE_EFFECT_TEST_DIR'
    Invoke-GrassStage 'S12' 'Verify-RTPSBurningGrassCuts.py' $null 'RTPS_BURNING_CUT_TEST_DIR'
    $report.stage = 'complete'
    $report.result = 'PASS'
} catch {
    $report.message = $_.Exception.Message
} finally {
    if ($editor -and !$editor.HasExited) {
        Stop-Process -Id $editor.Id
        $editor.WaitForExit()
    }
    if ($checkedOut) {
        git -C $repo worktree remove $worktree *> (Join-Path $run 'Cleanup.log')
        if ($LASTEXITCODE -ne 0) {
            $report.retained_worktree = $worktree
            if ($report.result -eq 'PASS') {
                $report.result = 'FAIL'
                $report.stage = 'cleanup'
                $report.message = 'Worktree cleanup failed. See Cleanup.log.'
            }
        }
    }
    $path = Join-Path $run 'result.json'
    $report | ConvertTo-Json -Depth 12 | Set-Content -LiteralPath $path -Encoding utf8
    Write-Host "$($report.result) [$($report.stage)] $path"
}
if ($report.result -eq 'PASS') { exit 0 }
exit 1
