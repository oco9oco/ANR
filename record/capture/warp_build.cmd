@echo off
setlocal
set "opts=/std:c++17 /O2 /EHsc /W3 /MT /nologo /DUNICODE /D_UNICODE /Iobj /I"%VULKAN_SDK%\Include""
cl %opts% warp_test.cpp /Foobj\wt.obj /Feobj\wt.exe || exit /b 1
obj\wt.exe || exit /b 1
for %%S in (vert frag) do (
 "%VULKAN_SDK%\Bin\glslc.exe" warp.%%S -o obj\warp_%%S.spv || exit /b 1
 "%VULKAN_SDK%\Bin\spirv-val.exe" obj\warp_%%S.spv || exit /b 1
 powershell.exe -NoProfile -Command "$b=[IO.File]::ReadAllBytes('obj/warp_%%S.spv'); $words=for($i=0;$i -lt $b.Length;$i+=4){[BitConverter]::ToUInt32($b,$i)}; [IO.File]::WriteAllText('obj/warp_%%S.inc','{'+($words -join ',')+'}')" || exit /b 1
)
cl %opts% /LD warp_layer.cpp user32.lib /Foobj\warp.obj /Feout\scope_warp.dll /link /IMPLIB:obj\warp.lib || exit /b 1
dumpbin /exports out\scope_warp.dll | findstr vkNegotiateLoaderLayerInterfaceVersion || exit /b 1
cl %opts% warp_control.cpp user32.lib gdi32.lib shell32.lib /Foobj\control.obj /Feout\ScopeWarp.exe /link /SUBSYSTEM:WINDOWS || exit /b 1
cl %opts% warp_probe.cpp user32.lib "%VULKAN_SDK%\Lib\vulkan-1.lib" /Foobj\probe.obj /Feout\ScopeProbe.exe || exit /b 1
copy /y scope_warp.json out\ || exit /b 1
copy /y WARP.md out\ || exit /b 1
echo @start "" "%%~dp0ScopeWarp.exe" --demo>out\TestWarp.cmd
echo @start "" "%%~dp0ScopeWarp.exe" --pick>out\PickGame.cmd
if not exist "obj\Steam Library" mkdir "obj\Steam Library"
copy /y out\ScopeWarp.exe "obj\Steam Library\ScopeProbe.exe" || exit /b 1
copy /y out\ScopeWarp.exe "obj\Steam Library\ScopeWarp.exe" || exit /b 1
start "" /wait "obj\Steam Library\ScopeWarp.exe" --launch-checks
if errorlevel 1 exit /b 1
echo PASS Scope launcher paths, quoting, child start and argument forwarding
cl %opts% meter_test.cpp /Foobj\mt.obj /Feobj\mt.exe || exit /b 1
obj\mt.exe || exit /b 1
cl %opts% /LD meter_layer.cpp user32.lib /Foobj\meter.obj /Feout\scope_meter.dll /link /IMPLIB:obj\meter.lib || exit /b 1
cl %opts% meter_control.cpp user32.lib gdi32.lib /Foobj\mc.obj /Feout\ScopeMeter.exe /link /SUBSYSTEM:WINDOWS || exit /b 1
copy /y scope_meter.json out\ || exit /b 1
copy /y METER.md out\ || exit /b 1
echo @start "" "%%~dp0ScopeMeter.exe" --demo>out\TestMeter.cmd
echo @start "" "%%~dp0ScopeMeter.exe" --pick>out\PickMeter.cmd
echo @start "" "%%~dp0ScopeMeter.exe" --check>out\CheckRTX.cmd
if defined GITHUB_ACTIONS powershell.exe -NoProfile -File warp_smoke.ps1 || exit /b 1
exit /b %errorlevel%
