@echo off
rem Builds MooncloudEquirect.8bf with Visual Studio's C++ tools and Adobe's Photoshop SDK (2027 or later).
rem   build_windows.bat "C:\path\to\photoshop sdk"
setlocal
cd /d "%~dp0"
set "SDK=%~1"
if "%SDK%"=="" set "SDK=%PHOTOSHOP_SDK%"
if "%SDK%"=="" echo Usage: build_windows.bat "path to the Photoshop SDK" & exit /b 1
set "API=%SDK%\pluginsdk\photoshopapi"
if not exist "%API%\photoshop\PIFilter.h" echo PIFilter.h not found under "%API%\photoshop" & exit /b 1

where cl >nul 2>nul && goto :compile
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" echo Visual Studio C++ tools not found & exit /b 1
set "VS="
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if not defined VS echo Visual Studio C++ tools not found & exit /b 1
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1

:compile
if not exist build mkdir build
rc /nologo /fo build\plugin.res src\plugin.rc || exit /b 1
cl /nologo /std:c++17 /O2 /MT /EHsc /W3 /utf-8 /LD /DWIN32=1 /D_WINDOWS /DNOMINMAX /D_CRT_SECURE_NO_WARNINGS ^
  /Icore /Isrc /I"%API%" /I"%API%\photoshop" /I"%API%\pica_sp" ^
  src\plugin.cpp src\ui_win.cpp /Fobuild\ /Febuild\MooncloudEquirect.8bf ^
  /link build\plugin.res user32.lib gdi32.lib comctl32.lib || exit /b 1
echo.
echo Built %CD%\build\MooncloudEquirect.8bf
