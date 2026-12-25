@echo off
setlocal
set "VS=D:\Program Files\Microsoft Visual Studio\18\Community"
set "ROOT=%~dp0.."
call "%VS%\VC\Auxiliary\Build\vcvars32.bat" >nul
cl /nologo /O2 /EHsc /utf-8 /Fo:"%ROOT%\tests\build\\" /Fe:"%ROOT%\tests\build\test_winhttp_timeout.exe" "%ROOT%\tests\test_winhttp_timeout.cpp" /link winhttp.lib
