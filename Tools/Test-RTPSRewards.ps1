[CmdletBinding()]
param([string]$PackageExe, [string]$EngineRoot = 'E:\Game\UE_5.8', [int]$TimeoutSeconds = 1500)
$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot -Parent
$id = 'B14-' + (Get-Date -Format 'yyyyMMdd-HHmmss') + '-' + [guid]::NewGuid().ToString('N').Substring(0,8)
$dir = (New-Item -ItemType Directory -Path (Join-Path $repo "Saved/BossTests/$id")).FullName
$path = Join-Path $dir 'result.json'
$log = Join-Path $dir 'events.jsonl'
$report = [ordered]@{stage='B14';runId=$id;map='L_BossMeadow';mode='PIE';fixedHz=60;screenshots=$false
    result='RUNNING';failedStep=$null;cases=@();processes=@()}
$ini = Join-Path $repo 'Saved/Config/WindowsEditor/EditorPerProjectUserSettings.ini'
$old = if (Test-Path $ini) {[regex]::Match([IO.File]::ReadAllText($ini),'(?m)^PlayNetMode=[^\r\n]+').Value}
function Write-RewardReport {
    $report | ConvertTo-Json -Depth 9 | Set-Content -LiteralPath $path -Encoding UTF8
}
$step='launch'
if ($PackageExe) { $report.mode='Win64' }
$report.totals=@()
Write-Host $path
Write-RewardReport
try {
    $exe = Join-Path $EngineRoot 'Engine/Binaries/Win64/UnrealEditor-Cmd.exe'
    if ($PackageExe) { $exe=(Resolve-Path -LiteralPath $PackageExe).Path }
    foreach ($mode in 'play','claim','restore') {
        $step="$mode.launch"
        $editorLog=Join-Path $dir "$mode.log"
        $opts = if ($PackageExe) { @('/Game/BossEncounter/Maps/L_BossMeadow','-windowed','-ResX=1280','-ResY=720') } else {
            @(('"{0}"' -f (Join-Path $repo 'RTPS.uproject')), '/Engine/Maps/Entry')
        }
        $opts+=@(
            '-NoSteam','-NoSaveConfig','-NoSound','-unattended','-NoTraceServer',
            '-NoLiveCoding','-NoSplash','-NoSourceControl','-SCCProvider=None','-NoCrashDialog',
            ('"-RTPSRuntimeTestDir={0}"' -f $dir),('"-abslog={0}"' -f $editorLog))
        $opts+=@('-UseFixedTimeStep','-FPS=60','-RenderOffscreen',"-RTPSRewardTest=$mode")
        if (!$PackageExe) {
            $opts+=@( ('"-ExecutePythonScript={0}"' -f (Join-Path $PSScriptRoot 'Verify-RTPSBladeFire.py')),
                '-ini:EditorPerProjectUserSettings:[/Script/UnrealEd.LevelEditorPlaySettings]:PlayNetMode=PIE_Standalone')
        }
        $child=Start-Process -FilePath $exe -ArgumentList $opts -WindowStyle Hidden -PassThru
        Write-Host $mode $child.Id
        $step="$mode.timeout"
        if (!$child.WaitForExit($TimeoutSeconds*1000)) {
            if (!$child.HasExited) { $child.Kill() }
            throw 'Process timeout'
        }
        $report.processes+=@([ordered]@{mode=$mode;pid=$child.Id;exitCode=$child.ExitCode})
        $step="$mode.exit"
        if ($child.ExitCode -ne 0) { throw "Process exit $($child.ExitCode)" }
        $step="$mode.read_events"
        $rows=@(if (Test-Path $log) {Get-Content -LiteralPath $log -Encoding UTF8 | ForEach-Object { $_ | ConvertFrom-Json }})
        $cases=@($rows | Where-Object event -eq 'reward_result')
        $report.cases+=$cases
        foreach ($case in $cases) {
            if ($case.result -ne 'PASS') { $step="$($case.case).$($case.failedStep)"; throw "Reward check failed" }
            if (!$case.map.EndsWith('L_BossMeadow') -or !$case.attempt_id) {throw 'Unexpected world'}
        }
        if (Test-Path "$dir/pie-error.json") { throw (Get-Content "$dir/pie-error.json" -Raw) }
        $expected=if ($mode -eq 'play') {'defeat,pending'} else {$mode}
        if (($cases.case -join ',') -ne $expected) {throw "Expected $expected"}
        $step="$mode.receipts"
        $received=@($rows|Where-Object event -eq 'reward_received')
        if ($mode -eq 'claim') {
            if ($received.Count -ne 1 -or $received[0].attempt_id -ne $cases[0].receipt) {throw 'Wrong claim event'}
        } elseif ($received.Count) {throw 'Unexpected payout'}
        if ($mode -eq 'play') {
            foreach ($case in $cases) {
                $step="$($case.case).totals"
                $events=@($rows|Where-Object attempt_id -eq $case.attempt_id)
                $start=@($events|Where-Object event -eq 'combat_start')
                $end=@($events|Where-Object event -eq 'duel_end')
                if ($start.Count -ne 1 -or $end.Count -ne 1) {throw 'Combat clock endpoints'}
                $elapsed=[double]$end[0].seconds-[double]$start[0].seconds
                $hits=@($events|Where-Object {$_.event -eq 'damage_applied' -and $_.target -eq $end[0].hero})
                $damage=($hits|Measure-Object health_loss -Sum).Sum
                $dodges=@($events|Where-Object {$_.event -eq 'strike_resolved' -and $_.defense -match 'Dodge$'}).Count
                $report.totals+=@([ordered]@{case=$case.case;elapsed=$elapsed;damage=$damage;dodges=$dodges})
                if ($elapsed -le 0 -or $damage -le 0 -or $dodges -ne 1 -or $dodges -ne [int]$case.dodges -or
                    [math]::Abs($elapsed-[double]$case.seconds) -gt .001 -or
                    [math]::Abs($damage-[double]$case.damage) -gt .001) {throw 'Event totals mismatch'}
            }
        }
        if (!(Test-Path "$dir/MeadowInventory.sav")) {throw 'Missing inventory snapshot'}
        Rename-Item -LiteralPath $log -NewName "$mode.jsonl"
        Write-RewardReport
    }
    $step='persistence'
    $loss,$pending,$claim,$restore=$report.cases
    if (@($report.cases.attempt_id|Sort-Object -Unique).Count -ne 4 -or
        $loss.sets -ne '0' -or $loss.contents -or $loss.potions -ne '3' -or $loss.seals -ne '0' -or
        $pending.receipt -ne $pending.attempt_id -or $pending.claimed -ne 'false' -or
        $pending.seals -ne '0' -or $pending.potions -ne '117' -or $pending.contents -ne 'Potionx3,AshSealx1') {
        throw 'Unexpected defeat or pending contents'
    }
    foreach ($case in $claim,$restore) {
        foreach ($field in 'receipt','contents','seconds','damage','dodges','sets') {
            if ($case.$field -ne $pending.$field) {throw "Changed receipt field $field"}
        }
        if ($case.claimed -ne 'true' -or $case.potions -ne '110' -or $case.seals -ne '1' -or $case.sets -ne '1') {
            throw 'Unexpected payout'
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
    Write-RewardReport
    Write-Host $report.result $path
    if (!$PackageExe -and $old -and (Test-Path $ini)) {
        $text=[IO.File]::ReadAllText($ini)
        $nl=if ($text.Contains("`r`n")) {"`r`n"} else {"`n"}
        $section='[/Script/UnrealEd.LevelEditorPlaySettings]'+$nl
        if ($text.Contains($section) -and $text -notmatch '(?m)^PlayNetMode=') {
            [IO.File]::WriteAllText($ini,$text.Replace($section,$section+$old+$nl),[Text.UTF8Encoding]::new($false))
        }
    }
}
