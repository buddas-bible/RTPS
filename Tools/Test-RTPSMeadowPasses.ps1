# SH05. Record four matched GPU traces separately from the B16 frame budget trials.
[CmdletBinding()]
param(
    [string]$PackageDirectory,
    [string]$EngineRoot='E:\Game\UE_5.8',
    [string]$OutputRoot,
    [int]$TimeoutSeconds=600
)
$ErrorActionPreference='Stop'
$repo=Split-Path $PSScriptRoot -Parent
if (!$PackageDirectory) { $PackageDirectory=Join-Path $repo 'Saved/B16Stage/Windows' }
$package=(Resolve-Path $PackageDirectory).Path
if (!$OutputRoot) { $OutputRoot=Join-Path $repo 'Saved/BossTests' }
$id='SH05-'+(Get-Date -Format yyyyMMdd-HHmmss)+'-'+[guid]::NewGuid().ToString('N').Substring(0,8)
$dir=(New-Item -ItemType Directory -Path (Join-Path $OutputRoot $id)).FullName
$path="$dir/result.json"
$report=[ordered]@{result='RUNNING';stage='SH05';failedStep=$null;map='L_BossMeadow';screenshots=$false
    mode='Win64 Development';visualQuality='NOT_RUN';passes=[ordered]@{}}
function Save-PassReport {
    $report|ConvertTo-Json -Depth 15|Set-Content -LiteralPath $path -Encoding UTF8
}
function Invoke-PassTool($File,$Options) {
    $p=Start-Process -FilePath $File -ArgumentList $Options -WindowStyle Hidden -WorkingDirectory $package -PassThru
    if (!$p.WaitForExit($TimeoutSeconds*1000)) {
        if (!$p.HasExited) {$p.Kill()}
        throw "$step timed out"
    }
    if ($p.ExitCode -ne 0) {throw "$step exited $($p.ExitCode)"}
}
function Measure-PassTrace($Run,$Expected) {
    # In UE 5.8 RDG can expose only the format string. Count consecutive draws per
    # frame instead of attributing that generic label to a specific asset.
    $cmd='TimingInsights.ExportTimingEvents "'+$Run.Replace('\','/')+'/pass.csv" -columns=ThreadName,TimerName,StartTime,EndTime,Depth,Duration -timers=*PostProcessMaterial*'
    [IO.File]::WriteAllText("$Run/export.txt",$cmd,[Text.UTF8Encoding]::new($false))
    $options=@(('-OpenTraceFile="'+$Run+'\gpu.utrace"'),'-NoUI','-AutoQuit','-unattended','-nosplash',
        ('-ExecOnAnalysisCompleteCmd="@='+$Run+'\export.txt"'),('-abslog="'+$Run+'\insights.log"'))
    Invoke-PassTool "$EngineRoot/Engine/Binaries/Win64/UnrealInsights.exe" $options
    $groups=[Collections.Generic.List[object]]::new()
    $end=-1
    $culture=[Globalization.CultureInfo]::InvariantCulture
    foreach ($entry in (Import-Csv -LiteralPath "$Run/pass.csv")) {
        if ($entry.ThreadName -notlike 'GPU*-Graphics*' -or $entry.TimerName -notlike 'PostProcessMaterial *') {continue}
        $start=[double]::Parse($entry.StartTime,$culture)
        if ($start-$end -gt .001) {
            $group=[pscustomobject]@{count=0;ms=0.0}
            $groups.Add($group)
        }
        $end=[double]::Parse($entry.EndTime,$culture)
        $group.count++
        $group.ms+=[double]::Parse($entry.Duration,$culture)*1000
    }
    # Last 90 benchmark frames have 49 cells. Ignore 15 on both sides
    # to avoid the cut and render/query latency at shutdown.
    if ($groups.Count -lt 474) {throw "Incomplete GPU trace ($($groups.Count) frames)"}
    $window=$groups.GetRange($groups.Count-75,60)
    if (@($window|Where-Object {$_.count -ne $Expected -or $_.ms -le 0}).Count) {
        throw "Expected $Expected post-process draws per frame"
    }
    $ms=@($window.ms|Sort-Object)
    return [ordered]@{draws=$Expected;sampleCount=$ms.Count;gpuP50Ms=$ms[29];gpuP95Ms=$ms[56]}
}

$step='package'
Write-Host $path
Save-PassReport
try {
    $exe="$package/RTPS/Binaries/Win64/RTPS.exe"
    $report.binary=(Get-FileHash -LiteralPath $exe).Hash
    $manifest=Get-Content "$package/MeadowBuild.json" -Raw -Encoding UTF8|ConvertFrom-Json
    if ($manifest.exeSHA256 -ne $report.binary) {throw 'Package mismatch'}
    $report.baseCommit=$manifest.baseCommit
    $report.modified=$manifest.modified
    foreach ($mode in 'Grade','Ink','Split','Fused') {
        $step="$mode.trace"
        Write-Host $step
        $run=(New-Item -ItemType Directory -Path "$dir/$mode").FullName
        $opts=@('/Game/BossEncounter/Maps/L_BossMeadow','-MeadowBench',"-MeadowPass=$mode",'-NoSteam',
            '-NoSaveConfig','-RenderOffscreen','-Unattended','-NoCrashDialog','-NoSplash','-NoTraceServer',
            '-NoVSync','-windowed','-ResX=1920','-ResY=1080','-ForceRes','-UseFixedTimeStep','-FPS=60',
            '-FixedSeed','-trace=frame,gpu,bookmark','-statnamedevents',('"-tracefile={0}/gpu.utrace"' -f $run),
            ('"-RTPSRuntimeTestDir={0}"' -f $run),('"-abslog={0}/game.log"' -f $run))
        Invoke-PassTool $exe $opts
        $step="$mode.load"
        if (Select-String -Path "$run/game.log" -Pattern 'Failed to compile Material|LogMaterial: Error|LogShaderCompilers: Error|Missing cel lighting pass|Ensure condition failed') {
            throw 'Shader or runtime failure'
        }
        $work=Get-Content "$run/events.jsonl" -Encoding UTF8|ForEach-Object {$_|ConvertFrom-Json}|Where-Object event -eq benchmark
        $frames=@(Import-Csv "$run/frames.csv")
        $mass=@($frames|Where-Object {$_.stage -eq 'mass_fire' -and $_.burning -eq '49'})
        if ($work.result -ne 'PASS' -or $work.map -ne $report.map -or $work.width -ne 1920 -or $work.height -ne 1080 -or
            $work.quality -ne 2 -or [double]$work.resolutionScale -ne 100 -or $frames.Count -ne 474 -or $mass.Count -ne 90) {
            throw 'Benchmark workload mismatch'
        }
        if (!$report.reference) {$report.reference=$work}
        foreach ($key in 'camera','gpu','cpu','seed','cut','pieces','slash','pressure') {
            if ($work.$key -ne $report.reference.$key) {throw "Workload changed at $key"}
        }
        $step="$mode.export"
        $count=if ($mode -eq 'Split') {2} else {1}
        $report.passes[$mode]=Measure-PassTrace $run $count
        Save-PassReport
    }
    $report.savedGpuP50Ms=$report.passes.Split.gpuP50Ms-$report.passes.Fused.gpuP50Ms
    $step='B16'
    # Keep trace overhead out of the three frame-budget measurements.
    & "$PSScriptRoot/Test-RTPSMeadowDemo.ps1" -PackageDirectory $package -Suite Performance -Repeat 3 -OutputRoot $dir -TimeoutSeconds $TimeoutSeconds
    $demo=Get-Content "$dir/B16-*/result.json" -Raw -Encoding UTF8|ConvertFrom-Json
    if ($demo.performance -ne 'PASS' -or $demo.comparableRuns -ne 3) {throw 'B16 sample count'}
    foreach ($trial in $demo.trials) {
        foreach ($key in 'camera','gpu','cpu','seed','cut','pieces','slash','pressure') {
            if ($trial.workload.$key -ne $report.reference.$key) {throw "B16 workload changed at $key"}
        }
    }
    $report.frameP95Ms=@($demo.trials | ForEach-Object {($_.statsMs.PSObject.Properties.Value.frame.p95 | Measure-Object -Maximum).Maximum})
    $report.budget=$demo.budget
    $report.targetFrameP95Ms=$demo.targetFrameP95Ms
    $report.worstP95Ms=$demo.worstP95Ms
    $report.benchmark=$demo.runId
    $step='budget'
    if ($report.budget -ne 'PASS') {throw 'B16 frame budget exceeded'}
    $report.result='PASS'
} catch {
    $report.failedStep=$step
    $report.result='FAIL'
    $report.error=$_.Exception.Message
    throw
} finally {
    Save-PassReport
    Write-Host $report.result $path
}
