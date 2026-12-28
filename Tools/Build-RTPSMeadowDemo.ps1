[CmdletBinding()]
param([string]$EngineRoot='E:\Game\UE_5.8',[string]$StageDirectory)
$ErrorActionPreference='Stop'
$repo=Split-Path $PSScriptRoot -Parent
if (!$StageDirectory) { $StageDirectory=Join-Path $repo 'Saved/B16Stage' }
$StageDirectory=[IO.Path]::GetFullPath($StageDirectory)
$project=Join-Path $repo 'RTPS.uproject'
$map='/Game/BossEncounter/Maps/L_BossMeadow'
$bin=Join-Path $EngineRoot 'Engine/Build/BatchFiles'
$dir=(New-Item -Path (Join-Path $repo ('Saved/BossTests/B16-build-'+(Get-Date -Format yyyyMMdd-HHmmss))) -ItemType Directory).FullName
$windows=Join-Path $StageDirectory 'Windows'
$exe=Join-Path $windows 'RTPS/Binaries/Win64/RTPS.exe'
$summary=[ordered]@{result='RUNNING';failedStep=$null;baseCommit=(git -C $repo rev-parse HEAD)
    modified=@(git -C $repo status --porcelain -uall -- Config Source Content Plugins)
    engine=(Get-Content "$EngineRoot/Engine/Build/Build.version" -Raw|ConvertFrom-Json).Changelist
    configuration='Win64 Development';map=$map}
$step='editor'
Write-Host $dir
try {
    & "$bin/Build.bat" RTPSEditor Win64 Development "-Project=$project" -WaitMutex -NoHotReloadFromIDE *> "$dir/editor.log"
    if ($LASTEXITCODE) {throw "Editor build failed. See $dir/editor.log"}
    $step='package'
    & "$bin/RunUAT.bat" BuildCookRun "-project=$project" -target=RTPS -platform=Win64 -clientconfig=Development `
        -build -cook "-map=$map" -stage "-stagingdirectory=$StageDirectory" -package -pak -iostore -nodebuginfo `
        '-ubtargs=-NoHotReloadFromIDE -MaxParallelActions=4' -unattended -nop4 *> "$dir/package.log"
    if ($LASTEXITCODE -or !(Test-Path -LiteralPath $exe)) {throw "Package failed. See $dir/package.log"}
    $step='launcher'
    @(
        '@echo off'
        'cd /d "%~dp0"'
        ('start "" "%~dp0RTPS\Binaries\Win64\RTPS.exe" '+$map+'?MeadowDemo -NoSteam -windowed -ResX=1920 -ResY=1080')
    )|Set-Content "$windows/Play-Meadow.cmd" -Encoding ASCII
    Copy-Item -LiteralPath "$PSScriptRoot/Test-RTPSMeadowDemo.ps1" -Destination $windows
    $summary.exeSHA256=(Get-FileHash -LiteralPath $exe).Hash
    $summary.result='PASS'
    $summary|ConvertTo-Json -Depth 6|Set-Content "$windows/MeadowBuild.json" -Encoding UTF8
    Write-Host "Demo ready at $windows/Play-Meadow.cmd"
} catch {
    $summary.result='FAIL'
    $summary.failedStep=$step
    $summary.error=$_.Exception.Message
    throw
} finally {
    $summary|ConvertTo-Json -Depth 6|Set-Content "$dir/result.json" -Encoding UTF8
}
