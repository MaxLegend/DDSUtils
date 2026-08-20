@echo off
rem Builds the two console test harnesses into build\selftest\.
setlocal enabledelayedexpansion
set "ROOT=%~dp0"
set "OUT=%ROOT%build\selftest"
if not exist "%OUT%" mkdir "%OUT%"

where cl.exe >nul 2>nul
if not errorlevel 1 goto :compile
set "VSPATH="
set "PATH=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer;%ProgramFiles%\Microsoft Visual Studio\Installer;%PATH%"
for /f "usebackq tokens=*" %%i in (`vswhere -latest -products * -property installationPath`) do set "VSPATH=%%i"
if not defined VSPATH goto :notoolchain
call "%VSPATH%\VC\Auxiliary\Build\vcvars64.bat" >nul

:compile
set "FLAGS=/nologo /std:c++17 /EHsc /O2 /MT /W4 /permissive- /utf-8 /DUNICODE /D_UNICODE /DNDEBUG"

cl %FLAGS% /c /Fo"%OUT%\\" /Fd"%OUT%\test.pdb" ^
   "%ROOT%src\core\image.cpp" "%ROOT%src\core\bc3.cpp" "%ROOT%src\core\dds.cpp" ^
   "%ROOT%src\core\strutil.cpp" "%ROOT%src\core\maps.cpp" "%ROOT%src\core\sizing.cpp" ^
   "%ROOT%src\ddsbuilder\pipeline.cpp" "%ROOT%src\pngtodds\convert.cpp"
if errorlevel 1 exit /b 1

cl %FLAGS% /Fo"%OUT%\\" /Fd"%OUT%\test.pdb" /Fe"%OUT%\selftest.exe" "%ROOT%tools\selftest.cpp" ^
   /link /SUBSYSTEM:CONSOLE "%OUT%\image.obj" "%OUT%\bc3.obj" "%OUT%\dds.obj"
if errorlevel 1 exit /b 1

cl %FLAGS% /Fo"%OUT%\\" /Fd"%OUT%\test.pdb" /Fe"%OUT%\pipetest.exe" "%ROOT%tools\pipetest.cpp" ^
   /link /SUBSYSTEM:CONSOLE "%OUT%\image.obj" "%OUT%\bc3.obj" "%OUT%\dds.obj" ^
   "%OUT%\strutil.obj" "%OUT%\maps.obj" "%OUT%\sizing.obj" "%OUT%\pipeline.obj" "%OUT%\convert.obj"
exit /b %errorlevel%

:notoolchain
echo Visual Studio C++ build tools were not found.
exit /b 1
