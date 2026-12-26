[CmdletBinding()]
param([string]$EngineRoot = 'E:\Game\UE_5.8', [int]$TimeoutSeconds = 1500)
$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot -Parent
$id = 'B11-' + (Get-Date -Format 'yyyyMMdd-HHmmss') + '-' + [guid]::NewGuid().ToString('N').Substring(0,8)
$dir = (New-Item -ItemType Directory -Path (Join-Path $repo "Saved/BossTests/$id")).FullName
$path = Join-Path $dir 'result.json'
$log = Join-Path $dir 'events.jsonl'
$report = [ordered]@{stage='B11';runId=$id;map='L_BossMeadow';mode='PIE';fixedHz=60;screenshots=$false;result='RUNNING';failedStep=$null}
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
        # Keep first-use render stalls from skipping the entire 350 ms dodge window.
        '-UseFixedTimeStep','-FPS=60',
        '-RenderOffscreen','-NoSteam','-NoSaveConfig','-NoSound','-unattended','-NoTraceServer',
        '-NoLiveCoding','-NoSplash','-NoSourceControl','-SCCProvider=None','-NoCrashDialog',
        '-RTPSMeadowFireTest',('"-RTPSRuntimeTestDir={0}"' -f $dir),('"-abslog={0}"' -f (Join-Path $dir 'editor.log')))
    $child=Start-Process -FilePath $exe -ArgumentList $opts -WindowStyle Hidden -PassThru
    $step='timeout'
    if (!$child.WaitForExit($TimeoutSeconds*1000)) {
        if (!$child.HasExited) { $child.Kill() }
        throw 'Editor timeout'
    }
    $report.exitCode=$child.ExitCode
    $step='read_events'
    $rows = @(if (Test-Path $log) {Get-Content -LiteralPath $log -Encoding UTF8 | ForEach-Object { $_ | ConvertFrom-Json }})
    $report.cases=@($rows | Where-Object event -eq 'fire_result')
    $report.setup=@($rows | Where-Object event -eq 'fire_setup')
    $report.contact=@($rows | Where-Object event -eq 'fire_protection')
    $report.spread=@($rows | Where-Object event -eq 'fire_spread')
    $report.cut=@($rows | Where-Object event -eq 'fire_cut')
    $report.pcg=@($rows | Where-Object event -eq 'fire_pcg')
    $report.pcgBaseline=@($rows | Where-Object event -eq 'fire_baseline')
    $report.density=@($rows | Where-Object event -eq 'fire_density')
    # Distinguish graph authoring errors on unburned tiles from state restoration.
    $report.pcgErrors=@(Select-String -LiteralPath (Join-Path $dir 'editor.log') -Pattern 'LogPCG: Error:' |
        ForEach-Object { $_.Line -replace '^.*LogPCG: Error: ','' } | Sort-Object -Unique)
    $report.pcgDiagnostics=[ordered]@{
        savedDensityChanged=(@($report.pcgBaseline | Where-Object { $_.normal_saved -ne $_.normal_fresh }).Count -gt 0 -or
            @($report.density | Where-Object { $_.saved -ne $_.fresh -or [int]$_.changed_cells -ne 0 }).Count -gt 0)
        graphErrors=$report.pcgErrors.Count
        restorationReference='same PCG graph regenerated before ignition'
    }
    $report.masks=@($rows | Where-Object event -eq 'fire_masks')
    $report.hits=@($rows | Where-Object event -eq 'meadow_fire_hit')
    $report.damage=@()
    $step='editor_exit'
    if ($child.ExitCode -ne 0) { throw "Editor exit $($child.ExitCode)" }
    $step='pcg_graph'
    if ($report.pcgErrors.Count) { throw $report.pcgErrors[0] }
    $errorFile=Join-Path $dir 'pie-error.json'
    if (Test-Path $errorFile) { $step=(Get-Content $errorFile -Raw | ConvertFrom-Json).error; throw $step }
    $step='pcg_density'
    if ($report.density.Count -ne 3 -or $report.pcgDiagnostics.savedDensityChanged -or
        @($report.density | Where-Object { [int]$_.packed_roots -le 0 -or [int]$_.invalid_channels -ne 0 }).Count) {
        throw 'Check cell counts and the Scorch, Pitch and Roll channels after PCG regeneration'
    }
    $step='map'
    $report.loadErrors=@(Select-String -LiteralPath (Join-Path $dir 'editor.log') -Pattern 'LoadErrors:.*L_BossMeadow' | ForEach-Object { $_.Line })
    $ready=@($rows | Where-Object { $_.event -eq 'world_ready' -and $_.map -like '*L_BossMeadow' -and $_.standalone -eq '1' })
    if ($report.loadErrors.Count -or $ready.Count -ne 3) {throw 'Expected three standalone meadow worlds without load errors'}
    $step='retries'
    if ($report.cases.Count -ne 3 -or ($report.cases.case -join ',') -ne '1,2,3' -or
        @($report.cases.attempt_id | Sort-Object -Unique).Count -ne 3 -or
        ($report.cases.result -join ',') -ne 'PASS,PASS,PASS' -or
        $report.setup.Count -ne 3 -or $report.spread.Count -ne 3 -or
        @($report.setup.initial_wind | Sort-Object -Unique).Count -ne 1 -or
        @($report.setup.origin | Sort-Object -Unique).Count -ne 1) { throw 'Missing attempt, fresh world, or wind reset' }
    $step='protection'
    if (($report.contact.kind -join ',') -ne 'roll,platform,airborne') {throw 'Missing real immunity or floor case'}
    $step='pcg_and_masks'
    if ($report.pcg.Count -ne 1 -or $report.masks.Count -ne 4 -or $report.pcgBaseline.Count -ne 3 -or
        @($report.masks.root | Sort-Object -Unique).Count -ne 1) {throw 'PCG or retry samples missing or inconsistent'}
    foreach ($case in $report.cases) {
        $i=[int]$case.case-1
        $setup=$report.setup[$i]
        $spread=$report.spread[$i]
        foreach ($role in 'hero','knight') {
            $step="case_$($case.case)/$role/periodic_damage"
            $target=$setup.$role
            $hits=@($report.hits | Where-Object { $_.attempt_id -eq $case.attempt_id -and $_.target -eq $target })
            $gas=@($rows | Where-Object { $_.event -eq 'damage_applied' -and $_.attempt_id -eq $case.attempt_id -and
                $_.target -eq $target -and $_.kind -eq 'fire' -and $_.attack_id -eq '0' })
            if ($hits.Count -lt 2 -or $hits.Count -ne $gas.Count) { throw 'Expected matching periodic fire damage in GAS' }
            $gaps=@()
            for ($n=0; $n -lt $hits.Count; $n++) {
                $hit=$hits[$n]
                $loss=[double]$hit.before-[double]$hit.after
                if ($loss -ne [double]$setup.damage -or $loss -ne [double]$gas[$n].health_loss -or
                    [double]$gas[$n].poise_loss -ne 0) {throw 'Unexpected HP or poise loss'}
                if ($n -gt 0) {
                    $gap=[double]$hit.seconds-[double]$hits[$n-1].seconds
                    if ($gap -lt ([double]$setup.interval-0.00001) -or $gap -gt ([double]$setup.interval+1/60+.00001) -or
                        $hit.before -ne $hits[$n-1].after) {throw 'Unexpected tick interval or HP change'}
                    $gaps+=[Math]::Round($gap,5)
                }
            }
            if ([double]$hits[-1].after -ne [double]$spread."$($role)_hp") {throw 'Final HP mismatch'}
            $report.damage+=[ordered]@{case=$case.case;target=$role;count=$hits.Count;gaps=$gaps;hp=[double]$hits[-1].after}
        }
    }
    $step='wind_order'
    $x,$y,$calm=$report.spread
    if (!([double]$x.px -lt [double]$x.py -and [double]$x.px -lt [double]$x.ny -and
          [double]$x.nx -gt [double]$x.py -and [double]$x.nx -gt [double]$x.ny -and
          [double]$y.py -lt [double]$y.px -and [double]$y.py -lt [double]$y.nx -and
          [double]$y.ny -gt [double]$y.px -and [double]$y.ny -gt [double]$y.nx)) { throw 'Downwind axis did not rotate' }
    $step='calm_symmetry'
    $range=@($calm.px,$calm.nx,$calm.py,$calm.ny) | ForEach-Object {[double]$_} | Measure-Object -Maximum -Minimum
    $report.calmSkewSeconds=$range.Maximum-$range.Minimum
    if ($report.calmSkewSeconds -gt .25) { throw 'Calm spread asymmetry' }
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
