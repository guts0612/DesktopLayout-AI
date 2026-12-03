@echo off
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
cd /d "%~dp0"
cl /nologo /W4 /utf-8 /std:c++17 /EHsc /MT /O2 /DUNICODE /D_UNICODE test.cpp /Fe:LayoutTests.exe /link shell32.lib user32.lib ole32.lib oleaut32.lib uuid.lib comctl32.lib
if errorlevel 1 exit /b 1
LayoutTests.exe %1
