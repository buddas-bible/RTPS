[CmdletBinding()]
param([string]$EngineRoot = 'E:\Game\UE_5.8', [int]$TimeoutSeconds = 1800)
$ErrorActionPreference='Stop'
$repo=Split-Path $PSScriptRoot -Parent
$id='B15-'+(Get-Date -Format 'yyyyMMdd-HHmmss')+'-'+[guid]::NewGuid().ToString('N').Substring(0,8)
$dir=(New-Item -ItemType Directory -Path (Join-Path $repo "Saved/BossTests/$id")).FullName
$path=Join-Path $dir 'result.json'
$log=Join-Path $dir 'editor.log'
$report=[ordered]@{stage='B15';runId=$id;map='L_BossMeadow';mode='PIE';fixedHz=60;screenshots=$false
    result='RUNNING';failedStep=$null;visualQuality='NOT_RUN'}
$ini=Join-Path $repo 'Saved/Config/WindowsEditor/EditorPerProjectUserSettings.ini'
$previous=if(Test-Path $ini){[regex]::Match([IO.File]::ReadAllText($ini),'(?m)^PlayNetMode=[^\r\n]+').Value}
$step='launch'
Write-Host $path
$report|ConvertTo-Json|Set-Content $path -Encoding UTF8
try {
    $exe=Join-Path $EngineRoot 'Engine/Binaries/Win64/UnrealEditor-Cmd.exe'
    $opts=@(('"{0}"' -f (Join-Path $repo 'RTPS.uproject')), '/Engine/Maps/Entry',
        ('"-ExecutePythonScript={0}"' -f (Join-Path $PSScriptRoot 'Verify-RTPSMeadowVisuals.py')),
        '-ini:EditorPerProjectUserSettings:[/Script/UnrealEd.LevelEditorPlaySettings]:PlayNetMode=PIE_Standalone',
        '-UseFixedTimeStep','-FPS=60','-RenderOffscreen','-NoSteam','-NoSaveConfig','-NoSound',
        '-unattended','-NoTraceServer','-NoLiveCoding','-NoSplash','-NoSourceControl','-SCCProvider=None',
        '-NoCrashDialog','-RTPSVisualTest',('"-RTPSRuntimeTestDir={0}"' -f $dir),('"-abslog={0}"' -f $log))
    $child=Start-Process -FilePath $exe -ArgumentList $opts -WindowStyle Hidden -PassThru
    $step='timeout'
    if (!$child.WaitForExit($TimeoutSeconds*1000)) {
        if (!$child.HasExited) { $child.Kill() }
        throw 'Editor timeout'
    }
    $report.exitCode=$child.ExitCode
    $step='editor_exit'
    if ($child.ExitCode -ne 0) {throw "Exit $($child.ExitCode)"}
    $step='shader'
    $errors=@(Select-String -Path $log -Pattern 'Failed to compile Material|LogShaderCompilers: Error|LogMaterial: Error|Missing cel lighting pass')
    if ($errors.Count) {throw $errors[0].Line}
    $step='observations'
    $obs=Get-Content "$dir/observations.json" -Raw -Encoding UTF8|ConvertFrom-Json
    $report.SH01=$obs.SH01
    $report.SH02=$obs.SH02
    $report.SH03=$obs.SH03
    $report.SH04=$obs.SH04
    $report.SH05=$obs.SH05
    $report.SH06=$obs.SH06
    $report.samples=$obs.samples
    $report.gpu=$obs.gpu
    if ($obs.result -ne 'PASS') { $step=$obs.failedStep; throw ($obs.error|Out-String) }
    $step='complete'
    if ($report.SH01.result -ne 'PASS' -or $report.SH01.samples.Count -ne 9) {throw 'Incomplete SH01 lighting matrix'}
    if ($report.SH02.result -ne 'PASS' -or $report.SH02.samples.Count -ne 3 -or $report.SH02.transitions.Count -ne 2) {
        throw 'Incomplete SH02 ramp matrix'
    }
    if ($report.samples.Count -ne 8 -or $report.gpu.Count -ne 4) {throw 'Incomplete matrix'}
    if ($report.SH03.result -ne 'PASS' -or $report.SH03.lighting.Count -ne 4 -or $report.SH03.cases.Count -ne 9) {
        throw 'Incomplete SH03 leaf checks'
    }
    if ($report.SH04.result -ne 'PASS' -or !$report.SH04.pcgOverride -or !$report.SH04.sharedTextures -or
        $report.SH04.edgeMix.Count -ne 6) {throw 'Incomplete SH04 soil and blade comparison'}
    $step='SH05_contours'
    if ($report.SH05.result -ne 'PASS' -or $report.SH05.activePasses -ne 1 -or
        $report.SH05.samples.Count -ne 4) {throw 'Incomplete SH05 contour matrix'}
    $step='SH06_motion'
    if ($report.SH06.result -ne 'PASS' -or $report.SH06.angles -ne 91 -or
        $report.SH06.motion.Count -ne 4 -or $report.SH06.night.Count -ne 2) {throw 'Incomplete SH06 motion matrix'}
    $report.result='PASS'
} catch {
    $report.result='FAIL'
    $report.failedStep=$step
    $report.error=$_.Exception.Message
    throw
} finally {
    $report|ConvertTo-Json -Depth 9|Set-Content $path -Encoding UTF8
    Write-Host $report.result $path
    # UE can remove the temporary standalone override together with a pre-existing user setting.
    if ($previous -and (Test-Path $ini)) {
        $text=[IO.File]::ReadAllText($ini)
        $nl=if ($text.Contains([char]13)) {[Environment]::NewLine} else {[string][char]10}
        $section='[/Script/UnrealEd.LevelEditorPlaySettings]'+$nl
        if ($text.Contains($section) -and $text -notmatch '(?m)^PlayNetMode=') {
            [IO.File]::WriteAllText($ini,$text.Replace($section,$section+$previous+$nl),[Text.UTF8Encoding]::new($false))
        }
    }
}
