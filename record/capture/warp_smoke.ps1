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
    Write-Host "Smoke driver $($driver.FullName)"
    $p=Start-Process .\ScopeProbe.exe -ArgumentList '--test' -PassThru -NoNewWindow
    $handle=$p.Handle
    if(!$p.WaitForExit(30000)){$p.Kill();throw 'Probe timeout'}
    Write-Host "ScopeProbe exit code $($p.ExitCode)"
    if ($p.ExitCode -ne 0) {throw 'Win32 Vulkan swapchain probe failed'}
} finally {
    Remove-ItemProperty "$base\Drivers" -Name $icd -ErrorAction SilentlyContinue
    Remove-ItemProperty "$base\ExplicitLayers" -Name $layer -ErrorAction SilentlyContinue
    Pop-Location
}
