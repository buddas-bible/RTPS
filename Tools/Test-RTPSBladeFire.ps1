[CmdletBinding()]
param([string]$EngineRoot = 'E:\Game\UE_5.8', [int]$TimeoutSeconds = 1500)
$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot -Parent
$id = 'B10-' + (Get-Date -Format 'yyyyMMdd-HHmmss') + '-' + [guid]::NewGuid().ToString('N').Substring(0,8)
$dir = (New-Item -ItemType Directory -Path (Join-Path $repo "Saved/BossTests/$id")).FullName
$path = Join-Path $dir 'result.json'
$log = Join-Path $dir 'events.jsonl'
$report = [ordered]@{stage='B10';runId=$id;map='L_BossMeadow';mode='PIE';screenshots=$false;result='RUNNING';failedStep=$null}
$ini = Join-Path $repo 'Saved/Config/WindowsEditor/EditorPerProjectUserSettings.ini'
$old = if (Test-Path $ini) {[regex]::Match([IO.File]::ReadAllText($ini),'(?m)^PlayNetMode=[^\r\n]+').Value}
function Write-BladeReport {
    $report | ConvertTo-Json -Depth 9 | Set-Content -LiteralPath $path -Encoding UTF8
}

function Get-CleaveRoots($attack, $events) {
    $batches = @($events | Where-Object {
        $_.event -eq 'blade_roots' -and $_.attempt_id -eq $attack.attempt_id -and
        $_.attack_id -eq $attack.attack_id -and $_.strike -eq $attack.strike
    })
    $points = [Collections.Generic.List[string]]::new()
    $previous = 0
    foreach ($batch in $batches) {
        $xyz = @($batch.xyz_cm -split ';')
        $sample = [int]$batch.through_sample
        if ($sample -le $previous -or $sample -gt [int]$attack.samples -or $xyz.Count -ne [int]$batch.count) {
            throw "Invalid cut batch for $($attack.strike) at sample $sample"
        }
        foreach ($point in $xyz) {
            if ($point -notmatch '^-?\d+(?:\.\d+)?(?:e[+-]?\d+)?(?:,-?\d+(?:\.\d+)?(?:e[+-]?\d+)?){2}$') {
                throw "Invalid world coordinate for $($attack.strike)"
            }
            $points.Add($point)
        }
        $previous = $sample
    }
    if (!$points.Count -or $points.Count -ne [int]$attack.roots) {
        throw "Incomplete coordinates for $($attack.strike): $($points.Count) of $($attack.roots)"
    }
    # Preserve multiplicity, even if two instances share a root. Never round or deduplicate.
    $first = $points[0]
    $points.Sort([StringComparer]::Ordinal)
    [ordered]@{count=$points.Count;first=$first;batchSizes=@($batches | ForEach-Object { [int]$_.count })
        throughSamples=@($batches.through_sample);xyz_cm=$points.ToArray()}
}

function Compare-CleaveRoots($cold, $hot, $events) {
    $a = Get-CleaveRoots $cold $events
    $b = Get-CleaveRoots $hot $events
    $diff = @(Compare-Object -ReferenceObject $a.xyz_cm -DifferenceObject $b.xyz_cm -CaseSensitive)
    [ordered]@{physical=$a;flaming=$b;firstMatches=($a.first -ceq $b.first);match=($diff.Count -eq 0)
        physicalOnly=@($diff | Where-Object SideIndicator -eq '<=' | ForEach-Object InputObject)
        flamingOnly=@($diff | Where-Object SideIndicator -eq '=>' | ForEach-Object InputObject)}
}

$step='launch'
Write-Host $path
Write-BladeReport
try {
    $exe = Join-Path $EngineRoot 'Engine/Binaries/Win64/UnrealEditor-Cmd.exe'
    $opts = @(('"{0}"' -f (Join-Path $repo 'RTPS.uproject')), '/Engine/Maps/Entry',
        ('"-ExecutePythonScript={0}"' -f (Join-Path $PSScriptRoot 'Verify-RTPSBladeFire.py')),
        '-ini:EditorPerProjectUserSettings:[/Script/UnrealEd.LevelEditorPlaySettings]:PlayNetMode=PIE_Standalone',
        '-RenderOffscreen','-NoSteam','-NoSaveConfig','-NoSound','-unattended','-NoTraceServer',
        '-NoLiveCoding','-NoSplash','-NoSourceControl','-SCCProvider=None','-NoCrashDialog',
        '-RTPSBladeFireTest',('"-RTPSRuntimeTestDir={0}"' -f $dir),('"-abslog={0}"' -f (Join-Path $dir 'editor.log')))
    $child=Start-Process -FilePath $exe -ArgumentList $opts -WindowStyle Hidden -PassThru
    $step='timeout'
    if (!$child.WaitForExit($TimeoutSeconds*1000)) {
        if (!$child.HasExited) { $child.Kill() }
        throw 'Editor timeout'
    }
    $report.exitCode=$child.ExitCode
    $step='read_events'
    $rows = @(if (Test-Path $log) {Get-Content -LiteralPath $log -Encoding UTF8 | ForEach-Object { $_ | ConvertFrom-Json }})
    $report.cases=@($rows | Where-Object event -eq 'blade_result')
    $report.attacks=@($rows | Where-Object event -eq 'blade_check')
    $report.heat=@($rows | Where-Object event -eq 'blade_heat')
    $report.sparks=@($rows | Where-Object event -eq 'blade_spark')
    $report.transitions=@($rows | Where-Object event -eq 'phase_changed')
    $report.traces=@($rows | Where-Object event -eq 'weapon_trace')
    $report.hits=@($rows | Where-Object event -eq 'blade_hit')
    $report.recovery=@($rows | Where-Object event -eq 'blade_recovery')
    $report.lateFrame=@($rows | Where-Object event -eq 'blade_late_frame')
    $step='editor_exit'
    if ($child.ExitCode -ne 0) { throw "Editor exit $($child.ExitCode)" }
    $step='meadow_dependencies'
    $report.loadErrors=@(Select-String -LiteralPath (Join-Path $dir 'editor.log') -Pattern 'LoadErrors:.*(L_BossMeadow|981E1DE555941BC4)' | ForEach-Object { $_.Line })
    if ($report.loadErrors.Count) {throw 'L_BossMeadow package dependencies failed to load'}
    $step='blade_materials'
    $report.materialErrors=@(Select-String -Path (Join-Path $dir 'editor.log') -Pattern 'Failed to compile.*(M_AshFissures|M_KnightEmber)|Failed to (find|load).*(M_AshFissures|M_KnightEmber|S_KnightDraw)' | ForEach-Object { $_.Line })
    if ($report.materialErrors.Count) {throw 'Blade or armor asset unavailable'}
    $errorFile=Join-Path $dir 'pie-error.json'
    if (Test-Path $errorFile) { $step=(Get-Content $errorFile -Raw | ConvertFrom-Json).error; throw $step }
    $step='attempts'
    if ($report.cases.Count -ne 2 -or @($report.cases.attempt_id|Sort-Object -Unique).Count -ne 2 -or
        $report.cases.result -contains 'FAIL' -or $report.transitions.Count -ne 1) { throw 'Expected physical and flaming attempts' }
    $step='recovery'
    if ($report.recovery.Count -ne 3 -or @($report.recovery | Where-Object {
        [double]$_.peak -le 0 -or [double]$_.rest -ne 0
    }).Count) {throw 'Missing bend field recovery'}
    $step='late_sweep'
    if ($report.lateFrame.Count -ne 1 -or $report.lateFrame[0].samples -ne '36') {
        throw 'Late-frame trace missing'
    }
    $step='same_slash'
    $cold,$hot,$drag=$report.attacks[1..3]
    if ($report.attacks.Count -ne 4 -or $cold.strike -ne 'ERTPSStrike::Cleave' -or $hot.strike -ne 'ERTPSStrike::FlameCleave' -or
        $cold.samples -ne '48' -or $cold.samples -ne $hot.samples -or
        $cold.phase -ne '1' -or $hot.phase -ne '2') {
        throw 'Expected matching physical and flame cleave windows'
    }
    $report.sameSlash=Compare-CleaveRoots $cold $hot $rows
    if (!$report.sameSlash.match) {throw 'The cleaves cut different world roots'}
    $step='contact_window'
    foreach ($attack in $cold,$hot,$drag) {
        $hits=@($report.hits | Where-Object { $_.attempt_id -eq $attack.attempt_id -and $_.attack_id -eq $attack.attack_id })
        $damage=@($rows | Where-Object { $_.event -eq 'damage_applied' -and $_.attempt_id -eq $attack.attempt_id -and
            $_.attack_id -eq $attack.attack_id -and [double]$_.health_loss -gt 0 })
        if ($hits.Count -ne 1 -or $damage.Count -ne 1 -or [double]$hits[0].time -lt [double]$hits[0].open -or
            [double]$hits[0].time -gt [double]$hits[0].close + .0001) {throw "Hit window or damage count for $($attack.strike)"}
    }
    $step='heat_per_cell'
    foreach ($attack in $hot,$drag) {
        $thermal=@($report.heat | Where-Object { $_.attempt_id -eq $attack.attempt_id -and $_.attack_id -eq $attack.attack_id })
        if ($thermal.Count -ne [int]$attack.heat_cells -or
            @($thermal | Where-Object ignited -eq 'true').Count -ne [int]$attack.ignitions) {throw 'Incomplete ignition trace'}
    }
    if (@($report.heat | Group-Object attempt_id,attack_id,cell | Where-Object Count -gt 1).Count -or
        @($report.heat | Where-Object attempt_id -eq $cold.attempt_id).Count) { throw 'Duplicate or phase one heat' }
    $step='drag_contacts'
    $tips=@($rows | Where-Object { $_.event -eq 'drag_tip' -and $_.attack_id -eq $drag.attack_id })
    $ground=@($tips | Where-Object {[int]$_.ground_points -gt 0})
    $air=@($tips | Where-Object {[int]$_.ground_points -eq 0})
    $sparks=@($report.sparks | Where-Object attack_id -eq $drag.attack_id)
    $requests=@($report.heat | Where-Object { $_.attack_id -eq $drag.attack_id -and $_.source -eq 'ground' })
    $report.drag=[ordered]@{groundSamples=$ground.Count;airSamples=$air.Count;groundRequests=$requests.Count;sparks=$sparks.Count}
    if (!$ground.Count -or !$air.Count -or !$requests.Count -or !$sparks.Count -or $tips.Count -ne [int]$drag.samples) {
        throw 'Missing ground or raised-blade observations'
    }
    foreach ($e in ($sparks+$requests)) {
        if ($ground.sample -notcontains $e.sample) {throw 'Air gap received ground effect'}
    }
    foreach ($e in $sparks) {
        if ([math]::Abs([double]$e.gap_cm) -gt [double]$e.radius_cm) {throw 'Spark outside blade'}
    }
    $step='interruption'
    if (!@($report.traces | Where-Object { $_.strike -eq 'ERTPSStrike::DragRush' -and $_.interrupted -eq 'true' }).Count) {
        throw 'Interrupted drag missing'
    }
    $report.result='PASS'
} catch {
    $report.result='FAIL'
    $report.failedStep=$step
    $report.error=$_.Exception.Message
    if (Test-Path $log) { $report.lastEvent=Get-Content $log -Encoding UTF8 -Tail 1 }
    throw
} finally {
    Write-BladeReport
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
