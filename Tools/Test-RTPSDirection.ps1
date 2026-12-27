[CmdletBinding()]
param([string]$EngineRoot = 'E:\Game\UE_5.8', [int]$TimeoutSeconds = 1500)
$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot -Parent
$id = 'B13-' + (Get-Date -Format 'yyyyMMdd-HHmmss') + '-' + [guid]::NewGuid().ToString('N').Substring(0,8)
$dir = (New-Item -ItemType Directory -Path (Join-Path $repo "Saved/BossTests/$id")).FullName
$path = Join-Path $dir 'result.json'
$log = Join-Path $dir 'events.jsonl'
$report = [ordered]@{stage='B13';runId=$id;map='L_BossMeadow';mode='PIE';fixedHz=60;screenshots=$false;result='RUNNING';failedStep=$null}
$ini = Join-Path $repo 'Saved/Config/WindowsEditor/EditorPerProjectUserSettings.ini'
$old = if (Test-Path $ini) {[regex]::Match([IO.File]::ReadAllText($ini),'(?m)^PlayNetMode=[^\r\n]+').Value}
function Write-MeadowReport {
    $report | ConvertTo-Json -Depth 9 | Set-Content -LiteralPath $path -Encoding UTF8
}
$step='launch'
Write-Host $path
Write-MeadowReport
try {
    $exe = Join-Path $EngineRoot 'Engine/Binaries/Win64/UnrealEditor-Cmd.exe'
    $opts = @(('"{0}"' -f (Join-Path $repo 'RTPS.uproject')), '/Engine/Maps/Entry',
        ('"-ExecutePythonScript={0}"' -f (Join-Path $PSScriptRoot 'Verify-RTPSBladeFire.py')),
        '-ini:EditorPerProjectUserSettings:[/Script/UnrealEd.LevelEditorPlaySettings]:PlayNetMode=PIE_Standalone',
        '-UseFixedTimeStep','-FPS=60',
        '-RenderOffscreen','-NoSteam','-NoSaveConfig','-AudioMixer','-NoAudioOutput','-unattended','-NoTraceServer',
        '-NoLiveCoding','-NoSplash','-NoSourceControl','-SCCProvider=None','-NoCrashDialog',
        '-RTPSDirectionTest',('"-RTPSRuntimeTestDir={0}"' -f $dir),('"-abslog={0}"' -f (Join-Path $dir 'editor.log')))
    $child=Start-Process -FilePath $exe -ArgumentList $opts -WindowStyle Hidden -PassThru
    $step='timeout'
    if (!$child.WaitForExit($TimeoutSeconds*1000)) {
        if (!$child.HasExited) { $child.Kill() }
        throw 'Editor timeout'
    }
    $report.exitCode=$child.ExitCode
    $step='read_events'
    $rows = @(if (Test-Path $log) {Get-Content -LiteralPath $log -Encoding UTF8 | ForEach-Object { $_ | ConvertFrom-Json }})
    $report.cases=@($rows | Where-Object event -eq 'direction_result')
    $report.environment=@($rows | Where-Object event -eq 'environment_sample')
    $report.aborted=@($rows | Where-Object event -eq 'scene_aborted')
    $step='editor_exit'
    if ($child.ExitCode -ne 0) {throw "Exit $($child.ExitCode)"}
    foreach ($c in $report.cases) {
        if ($c.result -ne 'PASS') { $step="case_$($c.case)/$($c.failedStep)";throw $step }
    }
    $step='playback'
    if (Test-Path "$dir/pie-error.json") {throw (Get-Content "$dir/pie-error.json" -Raw)}
    if (($report.cases.case -join ',') -ne '1,2,3,4,5,6,7,8,9' -or
        @($report.cases.attempt_id | Sort-Object -Unique).Count -ne 9) {throw 'Expected nine distinct attempts'}
    $step='level_teardown'
    if ($report.aborted.Count -ne 1 -or $report.aborted[0].attempt_id -ne $report.cases[7].attempt_id) {throw 'Missing abort'}
    $step='sky'
    $natural=@($report.environment|Where-Object attempt_id -eq $report.cases[0].attempt_id)
    foreach($label in 'morning','hp_85','hp_70','hp_55','night_return','hp_40','hp_20','victory_end'){
        $s=@($natural | Where-Object step -eq $label)
        if ($s.Count -ne 1 -or [math]::Abs([double]$s[0].target-[double]$s[0].display) -gt .001) { throw $label }
    }
    $expected=@{morning=@(100,6,0);hp_85=@(85,16,0);hp_70=@(70,9,0);hp_55=@(55,3,0)
        night_return=@(50,0,.45);hp_40=@(40,0,.43648);hp_20=@(20,0,.36576);victory_end=@(0,0,.32)}
    foreach ($s in $natural) {
        if (!$expected.ContainsKey($s.step)) {continue}
        $v=$expected[$s.step]
        if ([math]::Abs([double]$s.hp-$v[0]) -gt .01 -or [math]::Abs([double]$s.sun-$v[1]) -gt .001 -or
            [math]::Abs([double]$s.moon-$v[2]) -gt .001) {throw "Lighting mismatch $($s.step)"}
    }
    $step='skip_equivalence'
    $report.returns=@($report.environment | Where-Object { $_.step -eq 'night_return' -and $_.attempt_id -in $report.cases[1..4].attempt_id })
    if ($report.returns.Count -ne 4) {throw 'Missing skip/natural state'}
    foreach ($field in 'flaming','input','target','display','sun','moon','sky','wind','hp','fog','exposure') {
        if (@($report.returns.$field | Sort-Object -Unique).Count -ne 1) {throw "Mismatch in $field"}
    }
    foreach ($case in $report.cases[0..5]) {
        $samples=@($report.environment | Where-Object attempt_id -eq $case.attempt_id)
        $sunset=@($samples | Where-Object step -eq 'sunset_crossing')
        if ($sunset.Count -ne 1 -or [math]::Abs([double]$sunset[0].display-.45) -gt .002 -or
            [int]$case.activations -ne 1 -or [int]$case.requests -ne 1) { throw 'Sunset or ignition count' }
        if ($case.case -ne '1') {
            $healed=@($samples | Where-Object step -eq 'heal_60')
            if ($healed.Count -ne 1 -or [double]$healed[0].hp -ne 60 -or [double]$healed[0].minimum_ratio -ne .25) { throw 'Healing rewound the sky' }
        }
    }
    $report.result='PASS'
} catch {
    $report.result='FAIL'
    $report.failedStep=$step
    $report.error=$_.Exception.Message
    if (Test-Path $log) { $report.lastEvent=Get-Content $log -Encoding UTF8 -Tail 1 }
    throw
} finally {
    Write-MeadowReport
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
