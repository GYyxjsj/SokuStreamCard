@echo off
setlocal
set "VS=D:\Program Files\Microsoft Visual Studio\18\Community"
set "ROOT=%~dp0.."
set "MODLIB=D:\galwork\xinze\SokuMods-dev"
call "%VS%\VC\Auxiliary\Build\vcvars32.bat" >nul
if not exist "%ROOT%\tests\build\w4" mkdir "%ROOT%\tests\build\w4"
cl /nologo /c /W4 /O2 /EHsc /MT /std:c++latest /utf-8 /D_CRT_SECURE_NO_WARNINGS ^
   /I "%ROOT%" /I "%MODLIB%\include" /I "%MODLIB%\include\directx" ^
   /Fo:"%ROOT%\tests\build\w4\\" ^
   "%ROOT%\main.cpp" "%ROOT%\config.cpp" "%ROOT%\state.cpp" "%ROOT%\rating_client.cpp" "%ROOT%\card_renderer.cpp" "%ROOT%\window_hook.cpp"
