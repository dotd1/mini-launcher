@echo off
rem Builds mini-launcher.exe with the Visual C++ build tools. Quit the launcher first.
setlocal
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if not defined VS (echo Visual C++ build tools not found.& exit /b 1)
set "PATH=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer;%PATH%"
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d "%~dp0"
cl /nologo /std:c++20 /O1 /W4 /EHsc /MT /DUNICODE mini-launcher.cpp /link /SUBSYSTEM:WINDOWS user32.lib gdi32.lib shell32.lib ole32.lib || exit /b 1
del mini-launcher.obj
