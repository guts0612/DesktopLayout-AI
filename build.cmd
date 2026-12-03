@echo off
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
cd /d "%~dp0"
rc /nologo /fo layout.res layout.rc
if errorlevel 1 exit /b 1
cl /nologo /W4 /utf-8 /std:c++17 /EHsc /MT /O2 /DUNICODE /D_UNICODE layout.cpp layout.res /Fe:Layout9.exe /link /subsystem:windows /manifestdependency:"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'" shell32.lib user32.lib ole32.lib oleaut32.lib uuid.lib comctl32.lib
