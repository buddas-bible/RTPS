[CmdletBinding()]
param(
    [Parameter(Mandatory)][ValidatePattern('^[0-9a-fA-F]{7,40}$')][string]$Commit,
    [string]$EngineRoot = 'E:/Game/UE_5.8',
    [string]$OutputDirectory = "$env:SystemDrive/RTPS-G",
    [ValidateRange(30, 3600)][int]$EditorTimeoutSeconds = 480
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
}
$checkedOut = $false
$editor = $null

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

    # Older revisions still support the original wind and cut checks.
    $s05Script = Join-Path $worktree 'Tools/Verify-RTPSGrassCutPieces.py'
    $s05Asset = Join-Path $worktree 'Content/Materials/NS_GrassCutPieces.uasset'
    if ((Test-Path -LiteralPath $s05Script) -or (Test-Path -LiteralPath $s05Asset)) {
        $report.stage = 's05/editor_startup'
        $s05Dir = (New-Item -ItemType Directory -Path (Join-Path $run 'S05')).FullName
        $s05Report = Join-Path $s05Dir 'S05-result.json'
        $s05Log = Join-Path $s05Dir 'Editor.log'
        $cuts = Join-Path $s05Dir 'cuts.jsonl'
        $report.s05 = [ordered]@{ editor_log = $s05Log; runtime_report = $s05Report; cuts = $cuts; observation = $null }
        Write-Host 'Running S05 grass piece verification'
        $arguments = @(('"{0}"' -f $project), ('-ExecutePythonScript="{0}"' -f "$PSScriptRoot/Verify-RTPSGrassCutPieces.py"),
            ('-abslog="{0}"' -f $s05Log), ('-RTPSGrassCutJson="{0}"' -f $cuts),
            '-unattended', '-NoSplash', '-NoSourceControl', '-NoSound')
        $previousTestDirectory = $env:RTPS_GRASS_PIECE_TEST_DIR
        try {
            $env:RTPS_GRASS_PIECE_TEST_DIR = $s05Dir
            $editor = Start-Process -FilePath $editorExe -ArgumentList $arguments -WorkingDirectory $worktree -WindowStyle Hidden -PassThru
        } finally {
            $env:RTPS_GRASS_PIECE_TEST_DIR = $previousTestDirectory
        }

        $exited = $editor.WaitForExit($EditorTimeoutSeconds * 1000)
        if (Test-Path -LiteralPath $s05Report -PathType Leaf) {
            $s05 = Get-Content -LiteralPath $s05Report -Raw | ConvertFrom-Json
            $report.s05.observation = $s05
            $report.stage = "s05/$($s05.stage)"
            if ($s05.result -eq 'FAIL') { throw $s05.error }
        }
        if (!$exited) { throw "S05 editor verification timed out after $EditorTimeoutSeconds seconds." }
        if ($report.s05.observation.result -ne 'PASS') {
            throw "S05 editor exited with code $($editor.ExitCode) before verification completed. See S05/Editor.log."
        }
        if ($editor.ExitCode -ne 0) {
            $report.stage = 's05/editor_shutdown'
            throw "S05 editor exited with code $($editor.ExitCode). See S05/Editor.log."
        }
    } else {
        $report.s05 = @{ result = 'SKIPPED'; reason = 'The selected commit predates the S05 assets and verifier.' }
    }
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
