[CmdletBinding()]
param([string]$EngineRoot = 'E:\Game\UE_5.8', [int]$TimeoutSeconds = 1500)
$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot -Parent
$id = 'B09-' + (Get-Date -Format 'yyyyMMdd-HHmmss') + '-' + [guid]::NewGuid().ToString('N').Substring(0,8)
$dir = (New-Item -ItemType Directory -Path (Join-Path $repo "Saved/BossTests/$id")).FullName
$path = Join-Path $dir 'result.json'
$log = Join-Path $dir 'events.jsonl'
$report = [ordered]@{stage='B09';runId=$id;map='L_BossMeadow';mode='PIE';screenshots=$false;result='RUNNING';failedStep=$null}
$ini = Join-Path $repo 'Saved/Config/WindowsEditor/EditorPerProjectUserSettings.ini'
$old = if (Test-Path $ini) {[regex]::Match([IO.File]::ReadAllText($ini),'(?m)^PlayNetMode=[^\r\n]+').Value}
function Write-KnightReport {
    $report | ConvertTo-Json -Depth 9 | Set-Content -LiteralPath $path -Encoding UTF8
}
$step='launch'
Write-Host $path
Write-KnightReport
try {
    $exe = Join-Path $EngineRoot 'Engine/Binaries/Win64/UnrealEditor-Cmd.exe'
    $opts = @(('"{0}"' -f (Join-Path $repo 'RTPS.uproject')), '/Engine/Maps/Entry',
        ('"-ExecutePythonScript={0}"' -f (Join-Path $PSScriptRoot 'Verify-RTPSKnightPatterns.py')),
        '"-ExecCmds=Automation RunTests RTPS.Boss.Patterns.Selection"',
        '-ini:EditorPerProjectUserSettings:[/Script/UnrealEd.LevelEditorPlaySettings]:PlayNetMode=PIE_Standalone',
        '-RenderOffscreen','-NoSteam','-NoSaveConfig','-NoSound','-unattended','-NoTraceServer',
        '-NoLiveCoding','-NoSplash','-NoSourceControl','-SCCProvider=None','-NoCrashDialog',
        '-RTPSPatternTest',('"-RTPSRuntimeTestDir={0}"' -f $dir),('"-abslog={0}"' -f (Join-Path $dir 'editor.log')))
    $child=Start-Process -FilePath $exe -ArgumentList $opts -WindowStyle Hidden -PassThru
    $step='timeout'
    if (!$child.WaitForExit($TimeoutSeconds*1000)) {
        if (!$child.HasExited) { $child.Kill() }
        throw 'Editor timeout'
    }
    $report.exitCode=$child.ExitCode
    $step='read_events'
    $rows = @(if (Test-Path $log) {Get-Content -LiteralPath $log -Encoding UTF8 | ForEach-Object { $_ | ConvertFrom-Json }})
    $report.unit=@($rows | Where-Object event -eq 'pattern_unit')
    $report.cases=@($rows | Where-Object event -eq 'pattern_result')
    $report.checkpoints=@($rows | Where-Object event -eq 'pattern_checkpoint')
    $report.attacks=@($rows | Where-Object event -eq 'pattern_exercised')
    $report.transitions=@($rows | Where-Object event -eq 'phase_changed')
    $report.cancellations=@($rows | Where-Object event -eq 'attack_cancelled')
    $report.starts=@($rows | Where-Object event -eq 'pattern_started')
    $report.gusts=@($rows | Where-Object event -eq 'gust')
    $step='editor_exit'
    if ($child.ExitCode -ne 0) { throw "Editor exit $($child.ExitCode)" }
    $errorFile=Join-Path $dir 'pie-error.json'
    if (Test-Path $errorFile) { $step=(Get-Content $errorFile -Raw | ConvertFrom-Json).error; throw $step }
    $step='unit'
    if ($report.unit.Count -ne 1 -or $report.unit[0].result -ne 'PASS') {throw 'Selection test missing or failed'}
    $step='attempts'
    if ($report.cases.Count -ne 3 -or @($report.cases.attempt_id|Sort-Object -Unique).Count -ne 3) {throw 'Expected three attempts'}
    foreach ($case in $report.cases) {
        if ($case.result -ne 'PASS') { $step=$case.failedStep; throw $step }
    }
    $step='coverage'
    if (@($report.attacks.pattern|Sort-Object -Unique).Count -ne 9) {throw 'Missing pattern'}
    if ($report.transitions.Count -ne 2 -or @($report.transitions.attempt_id|Sort-Object -Unique).Count -ne 2) {throw 'Expected one transition per surviving crossing'}
    foreach ($reason in 'phase_transition','knight_dead','player_dead') {
        if ($report.cancellations.reason -notcontains $reason) {throw "Missing cancellation $reason"}
    }
    $step='trace'
    foreach ($event in ($report.starts+$report.transitions+$report.cancellations)) {
        if (!$event.reason -or !$event.seconds -or !$event.attempt_id -or !$event.seq) {throw 'Incomplete trace'}
    }
    $report.result='PASS'
} catch {
    $report.result='FAIL'
    $report.failedStep=$step
    $report.error=$_.Exception.Message
    if (Test-Path $log) { $report.lastEvent=Get-Content $log -Encoding UTF8 -Tail 1 }
    throw
} finally {
    Write-KnightReport
    Write-Host $report.result $path
    if ($old -and (Test-Path $ini)) {
        $text=[IO.File]::ReadAllText($ini)
        $nl=if ($text.Contains("`r`n")) {"`r`n"} else {"`n"}
        $section='[/Script/UnrealEd.LevelEditorPlaySettings]'+$nl
        if ($text.Contains($section) -and $text -notmatch '(?m)^PlayNetMode=') {
            [IO.File]::WriteAllText($ini,$text.Replace($section,$section+$old+$nl),[Text.UTF8Encoding]::new($false))
        }
    }
}
