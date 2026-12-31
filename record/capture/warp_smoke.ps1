# Only on the hosted, disposable Windows job. No driver registration on player PCs.
$ErrorActionPreference='Stop'
if($env:GITHUB_ACTIONS -ne 'true' -or $env:RUNNER_ENVIRONMENT -ne 'github-hosted'){exit 0}
$env:PATH="$env:VULKAN_SDK\Bin;$env:PATH"
$driver=Get-ChildItem -Path "$env:ProgramFiles\Google\Chrome\Application\*\vk_swiftshader.dll" -ErrorAction SilentlyContinue | Select-Object -First 1
if(!$driver){throw "Chrome SwiftShader unavailable on hosted runner"}
$manifest=@{file_format_version='1.0.0'; ICD=@{library_path=$driver.FullName;api_version='1.1.0'}}
$manifest|ConvertTo-Json|Set-Content -Encoding ascii obj\probe_icd.json
$icd=(Resolve-Path obj\probe_icd.json).Path
$layer=(Resolve-Path out\scope_warp.json).Path
$meterLayer=(Resolve-Path out\scope_meter.json).Path
$base="HKLM:\SOFTWARE\Khronos\Vulkan"
$env:VK_LOADER_DEBUG='error,warn,driver,layer'
$env:VK_DRIVER_FILES=$icd
$env:VK_ADD_LAYER_PATH=(Resolve-Path out).Path
Push-Location out
try {
    # Elevated SDK loaders can ignore path variables. Use unique, job-local
    # manifest entries and delete just those two values even on test failure.
    foreach ($path in @("$base\Drivers","$base\ExplicitLayers")){
        if(!(Test-Path $path)){New-Item -Path $path -Force | Out-Null}
    }
    New-ItemProperty "$base\Drivers" -Name $icd -Value 0 -PropertyType DWord | Out-Null
    New-ItemProperty "$base\ExplicitLayers" -Name $layer -Value 0 -PropertyType DWord | Out-Null
    New-ItemProperty "$base\ExplicitLayers" -Name $meterLayer -Value 0 -PropertyType DWord | Out-Null
    Write-Host "Smoke driver $($driver.FullName)"
    $p=Start-Process .\ScopeProbe.exe -ArgumentList '--test' -PassThru -NoNewWindow
    $handle=$p.Handle
    if(!$p.WaitForExit(30000)){$p.Kill();throw 'Probe timeout'}
    Write-Host "ScopeProbe exit code $($p.ExitCode)"
    if ($p.ExitCode -ne 0) {throw 'Win32 Vulkan swapchain probe failed'}
    $m=Start-Process .\ScopeMeter.exe -ArgumentList '--test' -PassThru
    $handle=$m.Handle
    if(!$m.WaitForExit(20000)){$m.Kill();throw 'Meter timeout'}
    if($m.ExitCode -ne 0){ throw "Meter test failed with code $($m.ExitCode)" }
    $log=Get-ChildItem Meter-*.csv | Sort-Object LastWriteTime -Descending | Select-Object -First 1
    $rows=@(Import-Csv -LiteralPath $log.FullName)
    $valid=@($rows | Where-Object {$_.valid -eq 1 -and $_.interval_ms -gt 0 -and $_.acquire_cpu_ms -ne '' -and $_.trace_calls -eq '0' -and $_.ring_lost -eq '0'})
    if($valid.Count -lt 15){throw 'Meter missing frame, acquire or trace columns'}
    Write-Host "PASS Meter Vulkan and CSV rows $($rows.Count) valid $($valid.Count)"
    Remove-Item -LiteralPath $log.FullName
    # Exercise a second launcher while the real controller is still open.
    $controller = Start-Process .\ScopeWarp.exe -PassThru
    $probe = $null
    function Invoke-SecondScope([string]$mode) {
        $start = @{ FilePath = '.\ScopeWarp.exe'; PassThru = $true }
        if($mode){ $start.ArgumentList = $mode }
        $second = Start-Process @start
        $handle = $second.Handle
        if(!$second.WaitForExit(10000)){ $second.Kill(); throw "Second launch blocked $mode" }
        if($second.ExitCode -ne 0){ throw "Second launch failed $mode code $($second.ExitCode)" }
    }
    try {
        if(!$controller.WaitForInputIdle(10000)){ throw 'Controller did not initialize' }
        Invoke-SecondScope ''
        Invoke-SecondScope '--demo'
        $exe=(Resolve-Path .\ScopeProbe.exe).Path
        for($attempt=0;$attempt -lt 40;$attempt++){
            $probe=Get-Process ScopeProbe -ErrorAction SilentlyContinue | Where-Object {$_.Path -eq $exe} | Select-Object -First 1
            if($probe -and $probe.MainWindowHandle -ne 0){break}
            Start-Sleep -Milliseconds 150
        }
        if(!$probe -or $probe.MainWindowHandle -eq 0 -or $controller.HasExited){ throw 'Reused controller did not launch the grid' }
        Start-Sleep -Milliseconds 900
        Invoke-SecondScope '--demo'
        Start-Sleep -Milliseconds 400
        $live=@(Get-Process ScopeProbe -ErrorAction SilentlyContinue | Where-Object {$_.Path -eq $exe})
        if($live.Count -ne 1 -or $probe.HasExited){throw 'Expected one original grid process'}
        Write-Host 'PASS controller reuse, bare relaunch, launch via second process, duplicate grid suppression'
    } finally {
        if($probe -and !$probe.HasExited){$null=$probe.CloseMainWindow();if(!$probe.WaitForExit(3000)){$probe.Kill()}}
        if(!$controller.HasExited){$null=$controller.CloseMainWindow();if(!$controller.WaitForExit(3000)){$controller.Kill()}}
    }
} finally {
    Remove-ItemProperty "$base\ExplicitLayers" -Name $meterLayer -ErrorAction SilentlyContinue
    Remove-ItemProperty "$base\Drivers" -Name $icd -ErrorAction SilentlyContinue
    Remove-ItemProperty "$base\ExplicitLayers" -Name $layer -ErrorAction SilentlyContinue
    Pop-Location
}
