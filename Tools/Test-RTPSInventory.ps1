[CmdletBinding()]
param([string]$EngineRoot = 'E:\Game\UE_5.8', [int]$TimeoutSeconds = 1500)
$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot -Parent
$id = 'B12-' + (Get-Date -Format 'yyyyMMdd-HHmmss') + '-' + [guid]::NewGuid().ToString('N').Substring(0,8)
$dir = (New-Item -ItemType Directory -Path (Join-Path $repo "Saved/BossTests/$id")).FullName
$path = Join-Path $dir 'result.json'
$log = Join-Path $dir 'events.jsonl'
$report = [ordered]@{stage='B12';runId=$id;map='L_BossMeadow';mode='PIE';fixedHz=60;screenshots=$false
    result='RUNNING';failedStep=$null;cases=@();processes=@()}
$ini = Join-Path $repo 'Saved/Config/WindowsEditor/EditorPerProjectUserSettings.ini'
$old = if (Test-Path $ini) {[regex]::Match([IO.File]::ReadAllText($ini),'(?m)^PlayNetMode=[^\r\n]+').Value}
function Write-InventoryReport {
    $report | ConvertTo-Json -Depth 9 | Set-Content -LiteralPath $path -Encoding UTF8
}
$step='launch'
Write-Host $path
Write-InventoryReport
try {
    $exe = Join-Path $EngineRoot 'Engine/Binaries/Win64/UnrealEditor-Cmd.exe'
    foreach ($mode in 'play','restore','unit') {
        $step="$mode.launch"
        $editorLog=Join-Path $dir "$mode.log"
        $opts = @(('"{0}"' -f (Join-Path $repo 'RTPS.uproject')), '/Engine/Maps/Entry',
            '-NoSteam','-NoSaveConfig','-NoSound','-unattended','-NoTraceServer',
            '-NoLiveCoding','-NoSplash','-NoSourceControl','-SCCProvider=None','-NoCrashDialog',
            ('"-RTPSRuntimeTestDir={0}"' -f $dir),('"-abslog={0}"' -f $editorLog))
        if ($mode -eq 'unit') {
            $opts+=@('-NullRHI','"-ExecCmds=Automation RunTests RTPS.Boss.Inventory.Stacks; Quit"',
                '"-TestExit=Automation Test Queue Empty"')
        } else {
            $opts+=@( ('"-ExecutePythonScript={0}"' -f (Join-Path $PSScriptRoot 'Verify-RTPSBladeFire.py')),
                '-ini:EditorPerProjectUserSettings:[/Script/UnrealEd.LevelEditorPlaySettings]:PlayNetMode=PIE_Standalone',
                '-UseFixedTimeStep','-FPS=60','-RenderOffscreen',"-RTPSInventoryTest=$mode")
        }
        $child=Start-Process -FilePath $exe -ArgumentList $opts -WindowStyle Hidden -PassThru
        Write-Host $mode $child.Id
        $step="$mode.timeout"
        if (!$child.WaitForExit($TimeoutSeconds*1000)) {
            if (!$child.HasExited) { $child.Kill() }
            throw 'Editor timeout'
        }
        $report.processes+=@([ordered]@{mode=$mode;pid=$child.Id;exitCode=$child.ExitCode})
        $step="$mode.exit"
        if ($child.ExitCode -ne 0) { throw "Editor exit $($child.ExitCode)" }
        if ($mode -eq 'unit') {
            $step='unit.stacks'
            if (!(Select-String -LiteralPath $editorLog -Pattern 'Test Completed. Result=\{Success\}.*RTPS\.Boss\.Inventory\.Stacks' -Quiet)) {
                throw 'Missing successful automation result'
            }
            $report.unit='RTPS.Boss.Inventory.Stacks PASS'
            continue
        }
        $step="$mode.read_events"
        $rows=@(if (Test-Path $log) {Get-Content -LiteralPath $log -Encoding UTF8 | ForEach-Object { $_ | ConvertFrom-Json }})
        $cases=@($rows | Where-Object event -eq 'inventory_result')
        $report.cases+=$cases
        foreach ($case in $cases) {
            if ($case.result -ne 'PASS') { $step="$($case.case).$($case.failedStep)"; throw "Inventory check failed" }
            if (!$case.map.EndsWith('L_BossMeadow') -or [int]$case.potions -ne 8 -or $case.hand -ne 'None' -or
                [int]$case.swordsInBag -ne 1 -or !$case.attempt_id) { throw 'Unexpected restored inventory or map' }
        }
        $errorFile=Join-Path $dir 'pie-error.json'
        if (Test-Path $errorFile) {throw (Get-Content $errorFile -Raw)}
        $expected=if ($mode -eq 'play') {'play,retry'} else {'restore'}
        if (($cases.case -join ',') -ne $expected) {throw "Expected $expected"}
        if (!(Test-Path "$dir/MeadowInventory.sav") -or !(Test-Path "$dir/MeadowHUD.json")) {throw 'Missing save files'}
        # Keep both save files in place. Only rotate the stream between editor processes.
        Rename-Item -LiteralPath $log -NewName "$mode.jsonl"
        Write-InventoryReport
    }
    $step='attempt_ids'
    if (@($report.cases.attempt_id | Sort-Object -Unique).Count -ne 3) {throw 'Expected three distinct worlds'}
    $report.result='PASS'
} catch {
    $report.result='FAIL'
    $report.failedStep=$step
    $report.error=$_.Exception.Message
    if (Test-Path $log) { $report.lastEvent=Get-Content $log -Encoding UTF8 -Tail 1 }
    throw
} finally {
    Write-InventoryReport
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
