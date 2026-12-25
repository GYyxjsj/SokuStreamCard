@echo off
setlocal
rem 构建 tests\build\test_logic.exe（x86 / 与模组同编译器）
rem 注意 /I "%ROOT%\tests\include" 必须在前：用重定位后的 swrs.h（把游戏全局地址映射到 0x30000000 测试内存）
set "VS=D:\Program Files\Microsoft Visual Studio\18\Community"
set "ROOT=%~dp0.."
set "MODLIB=D:\galwork\xinze\SokuMods-dev"
if not exist "%ROOT%\tests\build" mkdir "%ROOT%\tests\build"
call "%VS%\VC\Auxiliary\Build\vcvars32.bat" >nul
if errorlevel 1 ( echo vcvars32 failed & exit /b 1 )
cl /nologo /O2 /EHsc /MT /std:c++latest /utf-8 /DMOD_DEBUG /D_CRT_SECURE_NO_WARNINGS ^
   /I "%ROOT%\tests\include" /I "%ROOT%" /I "%MODLIB%\include" /I "%MODLIB%\include\directx" ^
   /Fo:"%ROOT%\tests\build\\" /Fe:"%ROOT%\tests\build\test_logic.exe" ^
   "%ROOT%\tests\test_logic.cpp" "%ROOT%\config.cpp" "%ROOT%\state.cpp" "%ROOT%\rating_client.cpp" ^
   /link winhttp.lib shlwapi.lib
exit /b %errorlevel%