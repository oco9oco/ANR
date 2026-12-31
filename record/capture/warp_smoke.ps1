$ErrorActionPreference='Stop'
$env:PATH="$env:VULKAN_SDK\Bin;$env:PATH"
$driver=Get-ChildItem -Path "$env:ProgramFiles\Google\Chrome\Application\*\vk_swiftshader.dll" -ErrorAction SilentlyContinue | Select-Object -First 1
if(!$driver){Write-Warning "SwiftShader unavailable on runner";exit 0}
$manifest=@{file_format_version='1.0.0'; ICD=@{library_path=$driver.FullName;api_version='1.1.0'}}
$manifest|ConvertTo-Json|Set-Content -Encoding ascii obj\probe_icd.json
$env:VK_DRIVER_FILES=(Resolve-Path obj\probe_icd.json).Path
$env:VK_ICD_FILENAMES=$env:VK_DRIVER_FILES
Push-Location out
$env:VK_LOADER_DEBUG='error,warn'
$p=Start-Process .\ScopeProbe.exe -ArgumentList '--test' -PassThru -NoNewWindow
if(!$p.WaitForExit(30000)){$p.Kill();throw 'Probe timeout'}
Write-Host "ScopeProbe exit code $($p.ExitCode)"
if ($p.ExitCode -ne 0) {Write-Warning 'Vulkan smoke check did not pass. Review runner log before use.'}
Pop-Location
