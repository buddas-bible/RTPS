# B07 layout or B08 hotbars. Use a separate profile per run, shared only with its restore process.
[CmdletBinding()]
param(
    [string]$Executable,
    [switch]$Hotbar,
    [string]$EngineRoot = 'E:\Game\UE_5.8',
    [int]$TimeoutSeconds = 1800
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot -Parent
$stage = if ($Hotbar) {'B08'} else {'B07'}
$runId = "$stage-" + (Get-Date -Format 'yyyyMMdd-HHmmss') + '-' + [guid]::NewGuid().ToString('N').Substring(0,8)
$run = (New-Item -ItemType Directory -Path (Join-Path $repo "Saved/BossTests/$runId") -Force).FullName
$result = Join-Path $run 'result.json'
$pie = [string]::IsNullOrEmpty($Executable)
$playSettings = Join-Path $repo 'Saved/Config/WindowsEditor/EditorPerProjectUserSettings.ini'
$oldMode = $null
$report = [ordered]@{
    stage=$stage; runId=$runId; result='RUNNING'; failedStep=$null; screenshots=$false
    map='L_BossMeadow'; mode=$(if ($pie) {'PIE'} else {'Win64 Development'}); tests=@()
}
function Write-LayoutReport {
    $report | ConvertTo-Json -Depth 10 | Set-Content -LiteralPath $result -Encoding UTF8
}
function Test-LayoutRun([string]$Label,[string]$Mode,[int]$Width,[int]$Height) {
    $dir = (New-Item -ItemType Directory -Path (Join-Path $run $Label) -Force).FullName
    $script:step = "$Label/$Mode/launch"
    $entry = [ordered]@{name=$Label; mode=$Mode; result='RUNNING'}
    $report.tests += $entry
    Write-LayoutReport
    Write-Host $step
    $events = Join-Path $dir 'events.jsonl'
    if ($Mode -eq 'recover') {
        [IO.File]::WriteAllText((Join-Path $dir 'MeadowHUD.json'), '{"version":1,"active":')
    }
    $argsList = @()
    if ($pie) {
        $argsList += @(('"{0}"' -f (Join-Path $repo 'RTPS.uproject')), '/Engine/Maps/Entry',
            ('"-ExecutePythonScript={0}"' -f (Join-Path $PSScriptRoot 'Verify-RTPSHUDLayout.py')),
            '-ini:EditorPerProjectUserSettings:[/Script/UnrealEd.LevelEditorPlaySettings]:PlayNetMode=PIE_Standalone')
    } else {
        $argsList += @('/Game/BossEncounter/Maps/L_BossMeadow', '-Windowed','-ForceRes',"-ResX=$Width","-ResY=$Height")
    }
    $probeMode = if ($Hotbar) {"bar-$Mode"} else {$Mode}
    $argsList += @('-RenderOffscreen','-NoSteam','-NoSaveConfig','-NoSound','-unattended','-NoTraceServer',
        '-NoLiveCoding','-NoSplash','-NoUdpMessaging','-NoSourceControl','-SCCProvider=None','-NoCrashDialog',
        "-RTPSHUDTest=$probeMode", ('"-RTPSRuntimeTestDir={0}"' -f $dir),
        ('"-abslog={0}"' -f (Join-Path $dir "$Mode.log")))
    $child = Start-Process -FilePath $exe -ArgumentList $argsList -WindowStyle Hidden -PassThru
    $script:step = "$Label/$Mode/timeout"
    if (!$child.WaitForExit($TimeoutSeconds * 1000)) {
        if (!$child.HasExited) { $child.Kill() }
        throw "Timed out running $Mode"
    }
    $script:step = "$Label/$Mode/exit"
    $entry.exitCode = $child.ExitCode
    if ($child.ExitCode -ne 0) { throw "Exit code $($child.ExitCode)" }
    $script:step = "$Label/$Mode/events"
    $rows = @(Get-Content -LiteralPath $events -Encoding UTF8 | ForEach-Object { $_ | ConvertFrom-Json } |
        Where-Object { $_.mode -eq $probeMode })
    $done = @($rows | Where-Object event -eq 'layout_result')
    if ($done.Count -ne 1) { throw 'Expected one layout_result' }
    $entry.checks = [int]$done[0].checks
    $entry.passedSteps = @($done[0].steps -split ',' | Where-Object { $_ })
    if ($done[0].result -ne 'PASS') {
        $script:step = "$Label/$Mode/" + $done[0].failedStep
        throw $step
    }
    $sample = @($rows | Where-Object event -eq 'layout_sample')
    if ($sample.Count -ne 1) { throw 'Expected one layout_sample' }
    $entry.sample = $sample[0]
    $script:step = "$Label/$Mode/viewport"
    if (!$pie -and ([double]$entry.sample.width -ne $Width -or [double]$entry.sample.height -ne $Height)) {
        throw 'Viewport does not match requested resolution'
    }
    if ($Hotbar) {
        $script:step = "$Label/$Mode/hotbar"
        $entry.refusals = @($rows | Where-Object event -eq 'hotbar_refusal')
        if ($entry.refusals.Count -ne 3 -or $entry.sample.slots -ne '24') { throw 'Missing hotbar measurements' }
        foreach ($row in $entry.refusals) {
            if ($row.key -ne $row.expected -or $row.click -ne $row.expected -or $row.macro -ne $row.expected) {
                throw "Inconsistent rejection for $($row.expected)"
            }
        }
        if ($Mode -eq 'restore' -and $report.tests[-2].sample.mapping -ne $entry.sample.mapping) {
            throw 'Hotbar bindings or actions changed after restart'
        }
    } elseif ($Mode -eq 'restore') {
        $script:step = "$Label/$Mode/restore"
        $prior = $report.tests[-2].sample
        $entry.positionErrorPx = [math]::Sqrt([math]::Pow(([double]$prior.x - [double]$entry.sample.x),2) +
            [math]::Pow(([double]$prior.y - [double]$entry.sample.y),2))
        if ($entry.positionErrorPx -gt 2) { throw 'Restored position drifted beyond 2 px' }
        foreach ($field in 'dpi','scale','opacity','hp','stamina','wind','effects','preset') {
            if ($prior.$field -ne $entry.sample.$field) { throw "Changed field $field" }
        }
    }
    $entry.result='PASS'
    Write-LayoutReport
}
Write-Host $result
$step='prepare'
try {
    if ($pie) {
        $exe = Join-Path $EngineRoot 'Engine/Binaries/Win64/UnrealEditor-Cmd.exe'
        if (Test-Path -LiteralPath $playSettings) {
            $oldMode = [regex]::Match([IO.File]::ReadAllText($playSettings),'(?m)^PlayNetMode=[^\r\n]+').Value
        }
        Test-LayoutRun 'PIE' 'edit' 0 0
    } else {
        $exe = (Resolve-Path -LiteralPath $Executable).Path
        $sizes = if ($Hotbar) { '1920x1080' } else { '1280x720','1920x1080','2560x1080' }
        foreach ($size in $sizes) {
            $w,$h = $size.Split('x')
            Test-LayoutRun $size 'edit' $w $h
            Test-LayoutRun $size 'restore' $w $h
        }
        if (!$Hotbar) { Test-LayoutRun 'damaged-profile' 'recover' 1280 720 }
    }
    $report.result='PASS'
} catch {
    $report.result='FAIL'
    $report.failedStep=$step
    $report.error=$_.Exception.Message
    if ($report.tests.Count) { $report.tests[-1].result='FAIL' }
    throw
} finally {
    Write-LayoutReport
    Write-Host $report.result $result
    # UE can omit the overridden key when it writes user settings on shutdown.
    # Preserve any other editor changes, including a newly selected play mode.
    if ($oldMode -and (Test-Path -LiteralPath $playSettings)) {
        $ini = [IO.File]::ReadAllText($playSettings)
        $newline = if ($ini.Contains("`r`n")) { "`r`n" } else { "`n" }
        $section = '[/Script/UnrealEd.LevelEditorPlaySettings]' + $newline
        if ($ini.Contains($section) -and $ini -notmatch '(?m)^PlayNetMode=') {
            [IO.File]::WriteAllText($playSettings, $ini.Replace($section, $section + $oldMode + $newline),
                [Text.UTF8Encoding]::new($false))
        }
    }
}
