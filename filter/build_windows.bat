@echo off
rem Builds MooncloudEquirect.8bf with Visual Studio's C++ tools and Adobe's Photoshop SDK.
rem   build_windows.bat "C:\path\to\photoshop sdk"
rem The path is the folder that contains "pluginsdk", or pluginsdk itself.
setlocal
cd /d "%~dp0"
set "SDK=%~1"
if "%SDK%"=="" set "SDK=%PHOTOSHOP_SDK%"
if "%SDK%"=="" echo Usage: build_windows.bat "path to the Photoshop SDK" & exit /b 1
if exist "%SDK%\pluginsdk\photoshopapi" set "SDK=%SDK%\pluginsdk"
if not exist "%SDK%\photoshopapi\photoshop\PIFilter.h" echo PIFilter.h not found under "%SDK%\photoshopapi\photoshop" & exit /b 1

set "CNVT="
for /r "%SDK%" %%f in (Cnvtpipl.ex?) do if exist "%%f" set "CNVT=%%f"
if not defined CNVT echo Cnvtpipl.exe not found under "%SDK%" & exit /b 1

where cl >nul 2>nul && goto :compile
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" echo Visual Studio C++ tools not found & exit /b 1
set "VS="
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if not defined VS echo Visual Studio C++ tools not found & exit /b 1
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1

:compile
if not exist build mkdir build
set INC=/Icore /Isrc /I"%SDK%\photoshopapi\photoshop" /I"%SDK%\photoshopapi\pica_sp" /I"%SDK%\samplecode\common\includes" /I"%SDK%\samplecode\common\resources"

rem PiPL: preprocess, convert to .rc, compile to .res
cl /nologo /EP /DMSWindows=1 /D__PIWin__=1 %INC% /Tc src\plugin.r > build\plugin.rr || exit /b 1
"%CNVT%" build\plugin.rr build\plugin.rc || exit /b 1
rc /nologo /fo build\plugin.res build\plugin.rc || exit /b 1

cl /nologo /std:c++17 /O2 /MT /EHsc /W3 /utf-8 /LD /DWIN32 /D_WINDOWS /DMSWindows=1 /D_CRT_SECURE_NO_WARNINGS %INC% ^
  src\plugin.cpp src\ui_win.cpp /Fobuild\ /Febuild\MooncloudEquirect.8bf ^
  /link build\plugin.res user32.lib gdi32.lib comctl32.lib || exit /b 1
echo.
echo Built %CD%\build\MooncloudEquirect.8bf
