@echo off
setlocal
cd /d "%~dp0"
if not defined VSCMD_VER call "E:\VS\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64 -no_logo
if errorlevel 1 exit /b 1
fxc.exe /nologo /T cs_5_0 /E main /O3 /Fh sample.inc /Vn shaderData sample.hlsl
if errorlevel 1 exit /b 1
set flags=/nologo /std:c++17 /EHsc /O2 /MT /utf-8 /W4 /DUNICODE /D_UNICODE
if /i "%1"=="limits" (
  cl %flags% limitcheck.cpp /Fe:limitcheck.exe /link d3d11.lib dxgi.lib user32.lib
) else if /i "%1"=="test" (
  cl %flags% test.cpp /Fe:test.exe /link d3d11.lib dxgi.lib user32.lib gdiplus.lib
) else (
  cl %flags% app.cpp /Fe:GridMeter.exe /link /SUBSYSTEM:WINDOWS d3d11.lib dxgi.lib user32.lib gdi32.lib winmm.lib
)
exit /b %errorlevel%
