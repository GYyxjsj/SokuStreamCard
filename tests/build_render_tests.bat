@echo off
setlocal
rem 构建 tests\build\test_render.exe（D3D9 渲染黑盒测试）
set "VS=D:\Program Files\Microsoft Visual Studio\18\Community"
set "ROOT=%~dp0.."
set "MODLIB=D:\galwork\xinze\SokuMods-dev"
if not exist "%ROOT%\tests\build" mkdir "%ROOT%\tests\build"
call "%VS%\VC\Auxiliary\Build\vcvars32.bat" >nul
if errorlevel 1 ( echo vcvars32 failed & exit /b 1 )
cl /nologo /O2 /EHsc /MT /std:c++latest /utf-8 /D_CRT_SECURE_NO_WARNINGS ^
   /I "%ROOT%" /I "%MODLIB%\include" /I "%MODLIB%\include\directx" ^
   /Fo:"%ROOT%\tests\build\\" /Fe:"%ROOT%\tests\build\test_render.exe" ^
   "%ROOT%\tests\test_render.cpp" "%ROOT%\config.cpp" "%ROOT%\state.cpp" "%ROOT%\rating_client.cpp" "%ROOT%\card_renderer.cpp" ^
   /link gdiplus.lib user32.lib gdi32.lib shlwapi.lib winhttp.lib d3d9.lib
exit /b %errorlevel%