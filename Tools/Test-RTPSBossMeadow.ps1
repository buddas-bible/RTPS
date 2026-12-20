# B01. Use the editor's standalone game or pass the packaged Win64 Development executable.
[CmdletBinding()]
param(
    [string]$Executable,
    [string]$EngineRoot = 'E:\Game\UE_5.8',
    [int]$TimeoutSeconds = 1800
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot -Parent
$id = 'B01-' + (Get-Date -Format 'yyyyMMdd-HHmmss') + '-' + [guid]::NewGuid().ToString('N').Substring(0,8)
$dir = (New-Item -ItemType Directory -Path (Join-Path $repo "Saved/BossTests/$id") -Force).FullName
$events = Join-Path $dir 'events.jsonl'
$result = Join-Path $dir 'result.json'
$report = [ordered]@{
    runId=$id; stage='B01'; result='RUNNING'; failedStep=$null; screenshots=$false
    mode='Standalone'; map='/Game/BossEncounter/Maps/L_BossMeadow'; runs=@()
}
function Write-MeadowReport {
    $report | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath $result -Encoding UTF8
}
function Confirm-MeadowCheck($condition, $step) {
    if (!$condition) { throw "Failed check $step" }
}
Write-Host $result
try {
    $step='launch'
    $options=@()
    if ($Executable) {
        $report.mode='Win64 Development'
    } else {
        $Executable=Join-Path $EngineRoot 'Engine/Binaries/Win64/UnrealEditor-Cmd.exe'
        $options+=('"{0}"' -f (Join-Path $repo 'RTPS.uproject'))
    }
    $exe=(Resolve-Path -LiteralPath $Executable).Path
    $options+=@($report.map,'-game','-NoSteam','-RTPSVerifyMeadow','-unattended','-RenderOffscreen',
        '-NoSound','-NoSplash','-NoLiveCoding','-NoUdpMessaging','-NoSourceControl','-NoCrashDialog',
        ('-RTPSRuntimeTestDir="{0}"' -f $dir),('-abslog="{0}/Game.log"' -f $dir))
    Write-MeadowReport
    $child=Start-Process -FilePath $exe -ArgumentList $options -WorkingDirectory (Split-Path $exe -Parent) -WindowStyle Hidden -PassThru
    $step='startup'
    $deadline=(Get-Date).AddSeconds($TimeoutSeconds)
    while (!$child.WaitForExit(2000)) {
        if ((Get-Date) -gt $deadline) {throw "Timeout at $step"}
        if (!(Test-Path -LiteralPath $events)) {continue}
        $lines=Get-Content -LiteralPath $events
        if ($lines -match 'world_failed') {
            $step='world_failed'
            throw ($lines | Where-Object {$_ -match 'world_failed'} | Select-Object -Last 1)
        }
        if ($lines -match 'map_loaded') {$step='world_ready'}
        if ($lines -match 'meadow_sampled') {$step='reload_or_exit'}
    }
    $report.exitCode=$child.ExitCode
    Confirm-MeadowCheck ($child.ExitCode -eq 0) 'exit_code'
    $step='events'
    $records=@(Get-Content -LiteralPath $events | ForEach-Object {$_ | ConvertFrom-Json})
    $loaded=@($records | Where-Object event -eq 'map_loaded')
    Confirm-MeadowCheck ($loaded.Count -eq 3 -and !($loaded | Where-Object map -ne 'L_BossMeadow')) 'map_loads'
    $step='offline'
    $report.sessionRequests=@($records | Where-Object event -eq 'session_request').Count
    Confirm-MeadowCheck ($report.sessionRequests -eq 0) 'session_requests'
    $samples=$null
    foreach ($row in $records) {
        switch ($row.event) {
            'world_ready' {
                Confirm-MeadowCheck ($null -eq $samples) 'duplicate_ready'
                $samples=[ordered]@{attempt=$report.runs.Count+1; ready=$row; lights=@(); cells=@()}
            }
            'meadow_light' {$samples.lights+=$row}
            'meadow_cell' {$samples.cells+=$row}
            'meadow_sampled' {$report.runs+=$samples; $samples=$null}
        }
    }
    $step='three_loads'
    Confirm-MeadowCheck ($report.runs.Count -eq 3 -and $null -eq $samples) $step
    $initial=$null
    foreach ($run in $report.runs) {
        $r=$run.ready
        $step='offline'
        Confirm-MeadowCheck ($r.provider -in @('NULL','None') -and $r.standalone -eq '1' -and $r.net_driver -eq '0') $step
        $step='spawn'
        Confirm-MeadowCheck ($r.map -eq 'L_BossMeadow' -and $r.mode -eq 'RTPSBossGameMode' -and $r.controller -eq 'RTPSBossPlayerController') 'classes'
        Confirm-MeadowCheck ($r.pawn_class -eq 'RTPSHero' -and $r.knight_class -eq 'RTPSAshKnight' -and [double]$r.hero_scale -eq 1) 'characters'
        foreach($property in 'local_players','heroes','knights','possessed') {Confirm-MeadowCheck ($r.$property -eq '1') $property}
        Confirm-MeadowCheck ($r.meshes -eq '2' -and $r.widgets -eq '0') 'meshes_and_ui'
        $step='facing'
        Confirm-MeadowCheck ([double]$r.hero_dot -gt 0.99 -and [double]$r.knight_dot -gt 0.99 -and [math]::Abs([double]$r.distance_cm-1400) -lt 1 -and [math]::Abs([double]$r.knight_scale-1.7) -lt 0.01) $step
        $step='morning'
        $sun=@($run.lights | Where-Object role -eq 'sun')
        $moon=@($run.lights | Where-Object role -eq 'moon')
        Confirm-MeadowCheck ($sun.Count -eq 1 -and $sun[0].visible -eq '1' -and [double]$sun[0].intensity -gt 0 -and [math]::Abs([double]$sun[0].pitch+15) -lt 0.1) 'sun'
        Confirm-MeadowCheck ([double]$sun[0].kelvin -eq 4400) 'temperature'
        Confirm-MeadowCheck ($moon.Count -eq 1 -and [double]$moon[0].intensity -eq 0) 'moon'
        $step='grass'
        foreach ($kind in 'Normal','Dry') {
            $cell=@($run.cells | Where-Object kind -eq $kind)
            Confirm-MeadowCheck ($cell.Count -eq 1 -and [int]$cell[0].roots -gt 0 -and [double]$cell[0].fuel -gt 0 -and $cell[0].source -eq 'Landscape') $kind
        }
        $empty=@($run.cells | Where-Object kind -eq 'None')
        Confirm-MeadowCheck ($empty.Count -eq 1 -and $empty[0].roots -eq '0' -and [double]$empty[0].fuel -eq 0) 'empty_ground'
        $step='repeatability'
        # Compare actual state. Each load has its own timestamps and actor iteration order.
        $signature=ConvertTo-Json -InputObject ([ordered]@{
            cells=@($run.cells | Sort-Object kind | Select-Object position,kind,source,roots,fuel)
            lights=@($run.lights | Sort-Object role | Select-Object role,pitch,intensity,visible,kelvin)
            hero=$r.hero
            knight=$r.knight
        }) -Depth 6 -Compress
        if (!$initial) {$initial=$signature}
        Confirm-MeadowCheck ($signature -eq $initial) $step
    }
    $report.result='PASS'
} catch {
    $report.result='FAIL'
    $report.failedStep=$step
    $report.reason=$_.Exception.Message
    if ($child -and !$child.HasExited) {$child.Kill()}
    throw
} finally {
    Write-MeadowReport
    Write-Host "B01 $($report.result) $result"
}
