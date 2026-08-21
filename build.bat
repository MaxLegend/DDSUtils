@echo off
rem Builds DDSBuilder.exe and PNGtoDDSConverter.exe with MSVC. No external libraries.
setlocal enabledelayedexpansion

set "ROOT=%~dp0"
set "OUT=%ROOT%build"
if not exist "%OUT%" mkdir "%OUT%"

where cl.exe >nul 2>nul
if not errorlevel 1 goto :compile

set "VSPATH="
set "PATH=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer;%ProgramFiles%\Microsoft Visual Studio\Installer;%PATH%"
for /f "usebackq tokens=*" %%i in (`vswhere -latest -products * -property installationPath`) do set "VSPATH=%%i"
if not defined VSPATH goto :notoolchain

call "%VSPATH%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 goto :notoolchain

:compile
set "FLAGS=/nologo /std:c++17 /EHsc /O2 /MT /W4 /permissive- /utf-8 /DUNICODE /D_UNICODE /DNDEBUG"
set "CORE=%ROOT%src\core\image.cpp %ROOT%src\core\bc3.cpp %ROOT%src\core\dds.cpp %ROOT%src\core\strutil.cpp %ROOT%src\core\maps.cpp %ROOT%src\core\sizing.cpp %ROOT%src\ui\uikit.cpp"

echo Building DDS Builder...
cl %FLAGS% /Fo"%OUT%\builder\\" /Fd"%OUT%\builder.pdb" /Fe"%ROOT%DDSBuilder.exe" ^
   "%ROOT%src\ddsbuilder\main.cpp" "%ROOT%src\ddsbuilder\pipeline.cpp" %CORE% ^
   /link /SUBSYSTEM:WINDOWS
if errorlevel 1 goto :failed

echo Building PNGtoDDS Converter...
cl %FLAGS% /Fo"%OUT%\pngtodds\\" /Fd"%OUT%\pngtodds.pdb" /Fe"%ROOT%PNGtoDDSConverter.exe" ^
   "%ROOT%src\pngtodds\main.cpp" "%ROOT%src\pngtodds\convert.cpp" %CORE% ^
   /link /SUBSYSTEM:WINDOWS
if errorlevel 1 goto :failed

echo Building OBJtoFBX Converter...
cl %FLAGS% /Fo"%OUT%\objtofbx\\" /Fd"%OUT%\objtofbx.pdb" /Fe"%ROOT%OBJtoFBXConverter.exe" ^
   "%ROOT%src\objtofbx\main.cpp" "%ROOT%src\objtofbx\objjob.cpp" ^
   "%ROOT%src\objtofbx\objmodel.cpp" "%ROOT%src\objtofbx\fbxwriter.cpp" ^
   "%ROOT%src\objtofbx\fbxexport.cpp" ^
   "%ROOT%src\core\strutil.cpp" "%ROOT%src\ui\uikit.cpp" ^
   /link /SUBSYSTEM:WINDOWS
if errorlevel 1 goto :failed

echo.
echo Done:
echo   %ROOT%DDSBuilder.exe
echo   %ROOT%PNGtoDDSConverter.exe
echo   %ROOT%OBJtoFBXConverter.exe
exit /b 0

:notoolchain
echo Visual Studio C++ build tools were not found.
echo Install "Desktop development with C++" or run this from a Developer Command Prompt.
exit /b 1

:failed
echo.
echo Build failed.
exit /b 1
