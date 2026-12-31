@echo off
setlocal
pushd "%~dp0"
if not exist out mkdir out
if not exist obj mkdir obj
where cl >nul 2>&1
if errorlevel 1 (
  for /f "usebackq tokens=*" %%V in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do call "%%V\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64
)
where cl >nul 2>&1 || (echo Install Visual Studio Desktop development with C++ & goto bad)
if /I not "%VSCMD_ARG_TGT_ARCH%"=="x64" (echo Use the x64 Native Tools prompt & goto bad)
set "opts=/std:c++17 /EHsc /O2 /MT /W3 /nologo /DUNICODE /D_UNICODE"
cl %opts% scope_test.cpp /Foobj\test.obj /Feobj\test.exe || goto bad
obj\test.exe || goto bad
cl %opts% scope_view.cpp /Foobj\view.obj /Feout\Scope.exe user32.lib gdi32.lib /link /SUBSYSTEM:WINDOWS || goto bad
if /I "%1"=="demo" (start "" out\Scope.exe --demo & popd & exit /b 0)
if not exist "%VULKAN_SDK%\Bin\glslc.exe" (echo Install Vulkan SDK and open a new prompt & goto bad)
if not exist ..\sr_roles.h (echo Missing ANR record\sr_roles.h & goto bad)
for %%H in (nvsdk_ngx_defs.h nvsdk_ngx_defs_vk.h nvsdk_ngx_params.h) do (
  curl.exe -fsSL --retry 2 "https://raw.githubusercontent.com/NVIDIA/DLSS/9981c6350dc58c0ce21f024fd65e31e851c31689/include/%%H" -o "obj\%%H" || goto bad
)
"%VULKAN_SDK%\Bin\glslc.exe" scope.comp -o obj\scope.spv || goto bad
"%VULKAN_SDK%\Bin\spirv-val.exe" obj\scope.spv || goto bad
powershell.exe -NoProfile -Command "$b=[IO.File]::ReadAllBytes('obj/scope.spv'); $words=for($i=0;$i -lt $b.Length;$i+=4){[BitConverter]::ToUInt32($b,$i)}; [IO.File]::WriteAllText('obj/scope_spv.inc','{'+($words -join ',')+'}')" || goto bad
cl %opts% /LD /Iobj /I.. /I"%VULKAN_SDK%\Include" scope_vk.cpp /Foobj\vk.obj /Feout\scope_vk.dll "%VULKAN_SDK%\Lib\vulkan-1.lib" /link /IMPLIB:obj\scope_vk.lib || goto bad
dumpbin /exports out\scope_vk.dll | findstr NVSDK_NGX_VULKAN || goto bad
call warp_build.cmd || goto bad
echo Ready in %CD%\out
popd
exit /b 0
:bad
popd
exit /b 1
