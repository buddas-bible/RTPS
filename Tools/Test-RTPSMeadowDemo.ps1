[CmdletBinding()]
param(
    [string]$PackageDirectory,
    [ValidateSet('All','Flow','Performance')][string]$Suite='All',
    [ValidateRange(1,20)][int]$Repeat=3,
    [int]$TimeoutSeconds=600,
    [string]$OutputRoot
)
$ErrorActionPreference='Stop'
if (!$PackageDirectory) {
    $PackageDirectory=if (Test-Path "$PSScriptRoot/MeadowBuild.json") {$PSScriptRoot} else {
        Join-Path (Split-Path $PSScriptRoot -Parent) 'Saved/B16Stage/Windows'
    }
}
$PackageDirectory=[IO.Path]::GetFullPath($PackageDirectory)
if (!$OutputRoot) { $OutputRoot=Join-Path $PackageDirectory 'RTPS/Saved/BossTests' }
$id='B16-'+(Get-Date -Format yyyyMMdd-HHmmss)+'-'+[guid]::NewGuid().ToString('N').Substring(0,8)
$dir=(New-Item -ItemType Directory -Path (Join-Path $OutputRoot $id)).FullName
$path=Join-Path $dir 'result.json'
$report=[ordered]@{stage='B16';runId=$id;map='L_BossMeadow';mode='Win64 Development';screenshots=$false
    steam='NOT_RUN';video='NOT_RUN';visualQuality='NOT_RUN';suite=$Suite;repeat=$Repeat;fixedHz=60
    result='RUNNING';failedStep=$null;flow='NOT_RUN';performance='NOT_RUN';budget='NOT_RUN'
    targetFrameP95Ms=16.7;trials=@()}
function Save-DemoReport {
    $report|ConvertTo-Json -Depth 14|Set-Content -LiteralPath $path -Encoding UTF8
}
function Assert-DemoValue($Name,$Expected,$Actual) {
    if ([string]$Actual -cne [string]$Expected) {
        $report.expected=$Expected
        $report.actual=$Actual
        $report.failedStep="$step.$Name"
        throw "Expected $Name = $Expected, got $Actual"
    }
}
function Measure-DemoTimes($Rows) {
    $timing=[ordered]@{}
    foreach ($field in 'frame','game','render','gpu') {
        $values=[double[]]@($Rows|ForEach-Object {[double]$_.$field})
        [Array]::Sort($values)
        $n=$values.Count
        if (!$n -or $values[0] -le 0 -or [double]::IsInfinity($values[-1]) -or [double]::IsNaN($values[0])) { throw "Invalid $field timer" }
        $timing[$field]=[ordered]@{p50=$values[[Math]::Ceiling(.50*$n)-1];p95=$values[[Math]::Ceiling(.95*$n)-1];max=$values[-1]}
    }
    return $timing
}
function Check-DemoFlow {
    $steps=@($events|Where-Object event -eq 'demo_step')
    $trial.steps=$steps
    foreach ($row in $steps) {
        $report.attempt=$row.attempt_id
        Assert-DemoValue $row.step 'true' $row.ok
    }
    Assert-DemoValue route 'title,hud_saved,encounter,night,defeat,retry_morning,encounter,night,victory,ending' ($steps.step -join ',')
    $loss=$steps[0].attempt_id
    $win=$steps[-1].attempt_id
    Assert-DemoValue uniqueAttempts 2 @($steps.attempt_id|Sort-Object -Unique).Count
    Assert-DemoValue entry 1 @($events|Where-Object event -eq 'meadow_enter').Count
    $edited=@($events|Where-Object event -eq 'demo_hud')
    Assert-DemoValue editor 1 $edited.Count
    $trial.hudOffset=$edited[0].offset
    $trial.receipt=$win
    $restore=@($events|Where-Object event -eq 'demo_restored')
    if ($trial.profile -eq 'relaunch') {
        Assert-DemoValue restore 2 $restore.Count
        Assert-DemoValue restoredReceipt $previous.receipt $restore[0].receipt
        Assert-DemoValue restoredHUD $previous.hudOffset $restore[0].offset
        Assert-DemoValue restoredSeals $previous.steps[-1].seals $steps[0].seals
        Assert-DemoValue restoredPotions $previous.steps[-1].potions $steps[0].potions
    } else {
        Assert-DemoValue fresh 0 $restore.Count
        Assert-DemoValue newSeals 0 $steps[0].seals
        Assert-DemoValue newPotions 3 $steps[0].potions
    }
    $trial.attempts=@()
    foreach ($attempt in $loss,$win) {
        $report.attempt=$attempt
        $same=@($events|Where-Object attempt_id -eq $attempt)
        $samples=@($same|Where-Object event -eq 'environment_sample')
        $route='morning,meet_end,sunset_crossing,sword_ignited,first_contact,night_return'
        if ($attempt -eq $win) { $route+=',victory_end' }
        Assert-DemoValue scenes $route ($samples.step -join ',')
        Assert-DemoValue morning ($true) ([double]$samples[0].sun -gt 0 -and [double]$samples[0].moon -eq 0 -and $samples[0].flaming -eq 'false')
        Assert-DemoValue sunset ($true) ([math]::Abs([double]$samples[2].display-.45) -lt .002)
        Assert-DemoValue moon ($true) ([double]$samples[5].moon -gt 0 -and [double]$samples[5].sun -eq 0 -and $samples[5].flaming -eq 'true')
        $phase=@($same|Where-Object event -eq 'phase_changed')
        Assert-DemoValue phaseTransitions 1 $phase.Count
        Assert-DemoValue crossedHalf ($true) ([double]$phase[0].hp -le 50 -and [double]$phase[0].hp -gt 0 -and $phase[0].phase -eq '2')
        $combat=@($same|Where-Object event -eq 'combat_start')
        Assert-DemoValue combat 1 $combat.Count
        $hits=@($same|Where-Object {$_.event -eq 'damage_applied' -and $_.target -like '*AshKnight*' -and [int]$_.attack_id -gt 0 -and [double]$_.health_loss -gt 0})
        Assert-DemoValue weaponHits ($true) ($hits.Count -ge 2)
        $ends=@($same|Where-Object event -eq 'duel_end')
        $receipts=@($same|Where-Object event -eq 'reward_received')
        Assert-DemoValue endCount 1 $ends.Count
        if ($attempt -eq $loss) {
            Assert-DemoValue result 'defeat' $ends[0].result
            Assert-DemoValue lossRewards 0 $receipts.Count
        } else {
            Assert-DemoValue result 'victory' $ends[0].result
            Assert-DemoValue victoryRewards 1 $receipts.Count
        }
        $trial.attempts+=@([ordered]@{id=$attempt;result=$ends[0].result;phaseHp=[double]$phase[0].hp
            hits=$hits.Count;grants=$receipts.Count;scenes=$samples.step})
    }
    Assert-DemoValue totalGrants 1 @($events|Where-Object event -eq 'reward_received').Count
    Assert-DemoValue inventory $true (Test-Path "$run/MeadowInventory.sav")
    Assert-DemoValue hud $true (Test-Path "$run/MeadowHUD.json")
}
function Check-DemoPerformance {
    $data=@($events|Where-Object event -eq 'benchmark')
    Assert-DemoValue eventCount 1 $data.Count
    $b=$data[0]
    $trial.workload=$b
    Assert-DemoValue "benchmark_$($b.failedStep)" 'PASS' $b.result
    Assert-DemoValue width 1920 $b.width
    Assert-DemoValue height 1080 $b.height
    Assert-DemoValue quality 2 $b.quality
    Assert-DemoValue resolution 100 ([int][double]$b.resolutionScale)
    Assert-DemoValue slash $true ([int]$b.slash -gt 0 -and [int]$b.pressure -gt 0)
    Assert-DemoValue massCut $true ([int]$b.cut -ge 100 -and [int]$b.pieces -gt 0)
    $all=@(Import-Csv -LiteralPath "$run/frames.csv")
    $trial.statsMs=[ordered]@{}
    $trial.counts=[ordered]@{}
    $trial.comparable=$true
    $trial.reasons=@()
    $sizes=[ordered]@{morning=120;swing=120;sunset=120;ignition=24;mass_fire=90}
    foreach ($stage in $sizes.Keys) {
        $stageRows=@($all|Where-Object stage -eq $stage)
        Assert-DemoValue $stage $sizes[$stage] $stageRows.Count
        $expectedBurning=if ($stage -in 'ignition','mass_fire') {49} else {0}
        $counts=@($stageRows.burning|Sort-Object -Unique)
        $trial.counts[$stage]=$counts
        if (($counts -join ',') -ne "$expectedBurning") { $trial.reasons+="$stage.burning" }
        $trial.statsMs[$stage]=Measure-DemoTimes $stageRows
    }
    if ($reference) {
        foreach ($key in 'gpu','cpu','camera','width','height','seed','quality','resolutionScale','slash','pressure','cut','pieces') {
            if ($b.$key -ne $reference.$key) { $trial.reasons+=$key }
        }
    }
    $trial.comparable=!$trial.reasons.Count
}
Write-Host $path
Save-DemoReport
$step='package'
try {
    $manifest=Get-Content "$PackageDirectory/MeadowBuild.json" -Raw -Encoding UTF8|ConvertFrom-Json
    $exe=Join-Path $PackageDirectory 'RTPS/Binaries/Win64/RTPS.exe'
    $report.exeSHA256=(Get-FileHash -LiteralPath $exe).Hash
    $report.baseCommit=$manifest.baseCommit
    Assert-DemoValue binary $manifest.exeSHA256 $report.exeSHA256
    $modes=if ($Suite -eq 'All') {'Flow','Performance'} else {$Suite}
    foreach ($mode in $modes) {
        $previous=$null
        $reference=$null
        for ($i=1; $i -le $Repeat; $i++) {
            $step="$mode.$i"
            $report.attempt=$null
            $run=(New-Item -ItemType Directory -Path "$dir/$mode-$i").FullName
            $log="$run/events.jsonl"
            $trial=[ordered]@{suite=$mode;round=$i;result='RUNNING';profile='fresh'}
            $report.trials+=$trial
            $url='/Game/BossEncounter/Maps/L_BossMeadow'
            if ($mode -eq 'Flow') {
                if ($i%2 -eq 0) {
                    $trial.profile='relaunch'
                    foreach ($file in 'MeadowInventory.sav','MeadowHUD.json') {
                        Copy-Item -LiteralPath "$dir/Flow-$($i-1)/$file" -Destination $run
                    }
                }
                $url+='?MeadowDemo'
                $flag='-MeadowFlow'
            } else { $flag='-MeadowBench' }
            Save-DemoReport
            Write-Host "$step $($trial.profile)"
            $opts=@($url,$flag,'-NoSteam','-NoSaveConfig','-RenderOffscreen','-Unattended','-NoCrashDialog',
                '-NoSplash','-NoTraceServer','-NoVSync','-windowed','-ResX=1920','-ResY=1080','-ForceRes',
                '-UseFixedTimeStep','-FPS=60','-FixedSeed',('"-RTPSRuntimeTestDir={0}"' -f $run),('"-abslog={0}/game.log"' -f $run))
            $p=Start-Process -FilePath $exe -ArgumentList $opts -WorkingDirectory $PackageDirectory -WindowStyle Hidden -PassThru
            $trial.pid=$p.Id
            if (!$p.WaitForExit($TimeoutSeconds*1000)) {
                if (!$p.HasExited) { $p.Kill() }
                throw "Timeout after $TimeoutSeconds seconds"
            }
            $trial.exitCode=$p.ExitCode
            Assert-DemoValue exit 0 $p.ExitCode
            $problems=@(Select-String -Path "$run/game.log" -Pattern 'Fatal error|Unhandled Exception|Ensure condition failed|Failed to compile Material|LogMaterial: Error|LogShaderCompilers: Error|\[BossMeadow\].*(missing|invalid|failed|cannot|incomplete)|Missing Meadow shot|((Failed to find|Failed to load|Couldn.t find file|Can.t find file|Could not find|Missing package|SkipPackage|Could not find package).*/Game/(BossEncounter|Materials|Characters))'|ForEach-Object {$_.Line})
            $trial.assetOrRuntimeErrors=$problems
            Assert-DemoValue assetsAndRuntime 0 $problems.Count
            $events=@(Get-Content -LiteralPath $log -Encoding UTF8|ForEach-Object {$_|ConvertFrom-Json})
            $worlds=@($events|Where-Object event -eq 'world_ready')
            $expectedWorlds=if ($mode -eq 'Flow') {2} else {1}
            foreach ($world in $worlds) {
                Assert-DemoValue map $report.map $world.map
                Assert-DemoValue offline $true ($world.standalone -eq '1' -and $world.net_driver -eq '0' -and $world.provider -ne 'STEAM')
                Assert-DemoValue actors $true ($world.heroes -eq '1' -and $world.knights -eq '1' -and $world.meshes -eq '2')
            }
            if ($mode -eq 'Flow') { Check-DemoFlow } else { Check-DemoPerformance }
            Assert-DemoValue worlds $expectedWorlds $worlds.Count
            if ($mode -eq 'Performance' -and !$reference -and $trial.comparable) { $reference=$trial.workload }
            $trial.result=if ($mode -eq 'Performance' -and !$trial.comparable) {'EXCLUDED'} else {'PASS'}
            $previous=$trial
            Save-DemoReport
        }
        if ($mode -eq 'Performance') {
            $valid=@($report.trials|Where-Object {$_.suite -eq 'Performance' -and $_.comparable})
            $report.comparableRuns=$valid.Count
            $step='performance'
            Assert-DemoValue comparable $Repeat $valid.Count
            $report.peakSunsetMs=($valid|ForEach-Object {$_.statsMs.sunset.frame.max}|Measure-Object -Maximum).Maximum
            $report.peakIgnitionMs=($valid|ForEach-Object {$_.statsMs.ignition.frame.max}|Measure-Object -Maximum).Maximum
            $report.worstP95Ms=($valid|ForEach-Object {$_.statsMs.Values|ForEach-Object {$_.frame.p95}}|Measure-Object -Maximum).Maximum
            $report.budget=if ($report.worstP95Ms -le $report.targetFrameP95Ms) {'PASS'} else {'MISS'}
            $report.performance='PASS'
        } else { $report.flow='PASS' }
    }
    $report.attempt=$null
    $report.result=if ($Suite -eq 'All' -and $Repeat -ge 3) {'PASS'} else {'PARTIAL'}
} catch {
    if (!$report.failedStep) { $report.failedStep=$step }
    $report.result='FAIL'
    $report.error=$_.Exception.Message
    if ($trial -and $trial.result -eq 'RUNNING') {$trial.result='FAIL'}
    if ($log -and (Test-Path $log)) {
        $report.lastEvent=Get-Content $log -Encoding UTF8 -Tail 1
        $last=Get-Content $log -Encoding UTF8|Select-String '"attempt_id"'|Select-Object -Last 1
        if ($last -match '"attempt_id":"([^"]+)"') { $report.attempt=$Matches[1] }
    }
    throw
} finally {
    Save-DemoReport
    Write-Host $report.result $path
}
