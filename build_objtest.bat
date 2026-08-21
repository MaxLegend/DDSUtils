@echo off
rem Builds the OBJ->FBX verification harness, linking the engine's own ufbx.
setlocal enabledelayedexpansion
set "ROOT=%~dp0"
set "OUT=%ROOT%build\selftest"
set "UFBX=A:\Programming\SocialistRepublic\SocialistRepublic\libs\ufbx"
if not exist "%OUT%" mkdir "%OUT%"

where cl.exe >nul 2>nul
if not errorlevel 1 goto :compile
set "VSPATH="
set "PATH=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer;%ProgramFiles%\Microsoft Visual Studio\Installer;%PATH%"
for /f "usebackq tokens=*" %%i in (`vswhere -latest -products * -property installationPath`) do set "VSPATH=%%i"
if not defined VSPATH goto :notoolchain
call "%VSPATH%\VC\Auxiliary\Build\vcvars64.bat" >nul

:compile
if not exist "%UFBX%\ufbx.c" (
  echo ufbx sources not found at %UFBX%
  exit /b 1
)
set "FLAGS=/nologo /std:c++17 /EHsc /O2 /MT /W3 /utf-8 /DUNICODE /D_UNICODE /DNDEBUG"
set "SRC=%ROOT%src"

cl %FLAGS% /c /Fo"%OUT%\\" /Fd"%OUT%\objtest.pdb" ^
   "%SRC%\core\strutil.cpp" "%SRC%\objtofbx\objmodel.cpp" ^
   "%SRC%\objtofbx\fbxwriter.cpp" "%SRC%\objtofbx\fbxexport.cpp"
if errorlevel 1 exit /b 1

cl %FLAGS% /I"%UFBX%" /Fo"%OUT%\obj_" /Fd"%OUT%\objtest.pdb" /Fe"%OUT%\objtest.exe" ^
   "%ROOT%tools\objtest.cpp" ^
   /link /SUBSYSTEM:CONSOLE "%OUT%\strutil.obj" "%OUT%\objmodel.obj" "%OUT%\fbxwriter.obj" "%OUT%\fbxexport.obj"
exit /b %errorlevel%

:notoolchain
echo Visual Studio C++ build tools were not found.
exit /b 1
