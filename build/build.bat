@echo off
setlocal enabledelayedexpansion
rem Usage: build.bat [dev|release]   (default: release)
set "MODE=%~1"
if "%MODE%"=="" set "MODE=release"

set "VS=D:\Program Files\Microsoft Visual Studio\18\Community"
set "MODLIB=D:\galwork\xinze\SokuMods-dev"
set "ROOT=%~dp0.."
if /I "%MODE%"=="dev" (
    set "OUT=%~dp0dev"
    set "DEF=/DMOD_DEBUG"
) else (
    set "OUT=%~dp0release"
    set "DEF="
)

if not exist "%OUT%" mkdir "%OUT%"
call "%VS%\VC\Auxiliary\Build\vcvars32.bat" >nul
if errorlevel 1 ( echo vcvars32 failed & exit /b 1 )

cl /nologo /LD /O2 /MT /EHsc /std:c++latest /utf-8 /D_CRT_SECURE_NO_WARNINGS %DEF% ^
   /I "%ROOT%" /I "%MODLIB%\include" /I "%MODLIB%\include\directx" ^
   /Fo:"%OUT%\\" /Fe:"%OUT%\SokuStreamCard.dll" ^
   "%ROOT%\main.cpp" "%ROOT%\config.cpp" "%ROOT%\state.cpp" ^
   "%ROOT%\rating_client.cpp" "%ROOT%\card_renderer.cpp" "%ROOT%\window_hook.cpp" ^
   /link shlwapi.lib user32.lib gdi32.lib winhttp.lib
if errorlevel 1 exit /b 1

echo === exports ===
dumpbin /exports "%OUT%\SokuStreamCard.dll" | findstr /C:"CheckVersion" /C:"Initialize"
if errorlevel 1 ( echo MISSING EXPORTS & exit /b 1 )
echo === machine ===
dumpbin /headers "%OUT%\SokuStreamCard.dll" | findstr /C:"machine"
if errorlevel 1 exit /b 1
echo === built %MODE%: %OUT%\SokuStreamCard.dll ===