@echo off
rem Shared implementation behind Build.cmd and Installer.cmd in this folder.
rem
rem Not meant to be run directly. Each entry script calls it as
rem
rem     nibbler-windows-common.cmd build^|installer [--clean]
rem
rem build      configures and builds Nibbler in Release into
rem            REPO\build-release -- the tree setup.iss packs from.
rem installer  builds the same, then compiles setup.iss with Inno Setup
rem            into Output\.
rem --clean    deletes the build directory first (full rebuild).
rem
rem It finds Visual Studio itself (vswhere), so it runs from a plain
rem double-click: the ARM64 build tools (vcvarsarm64), and the CMake and
rem Ninja Visual Studio ships with them, as tools\build.cmd sets them up.
rem Nibbler is built for Windows on ARM, natively on an ARM64 machine, so
rem this runs only there. Only the application target is built; the tests
rem are switched off in this tree (-DNIBBLER_BUILD_TESTS=OFF), which is the
rem publish tree's own and not the one development builds in.
setlocal EnableExtensions

set "ACTION=%~1"
if /i not "%ACTION%"=="build" if /i not "%ACTION%"=="installer" (
    echo Error: unknown action "%ACTION%"; Build.cmd and Installer.cmd call this.
    goto :fail
)
set "CLEAN=0"
if /i "%~2"=="--clean" set "CLEAN=1"

rem This folder is publish\Windows: the repository, which is the
rem application, is two levels up.
set "SCRIPT_DIR=%~dp0"
for %%I in ("%SCRIPT_DIR%..\..") do set "REPO=%%~fI"
set "BUILD_DIR=%REPO%\build-release"

if not exist "%REPO%\CMakeLists.txt" (
    echo Error: no application at "%REPO%".
    goto :fail
)
set "VERSION="
for /f "tokens=3" %%V in ('findstr /c:"project(Nibbler VERSION" "%REPO%\CMakeLists.txt"') do set "VERSION=%%V"

rem ---------------------------------------------------------------------
rem An ARM64 machine. Its processor is read from the registry: a shell
rem running under x64 emulation hands PROCESSOR_ARCHITECTURE=AMD64 down to
rem this script on an ARM64 machine, so the variable cannot tell.
set "MACHINE="
for /f "tokens=3" %%A in ('reg query "HKLM\SYSTEM\CurrentControlSet\Control\Session Manager\Environment" /v PROCESSOR_ARCHITECTURE 2^>nul ^| findstr /i "REG_SZ"') do set "MACHINE=%%A"
if not defined MACHINE if defined PROCESSOR_ARCHITEW6432 set "MACHINE=%PROCESSOR_ARCHITEW6432%"
if not defined MACHINE set "MACHINE=%PROCESSOR_ARCHITECTURE%"
if /i not "%MACHINE%"=="ARM64" goto :not_arm64

rem ---------------------------------------------------------------------
rem Visual Studio's ARM64 build tools, unless a developer prompt for ARM64
rem already has them on PATH. A compiler for anything else there, an x64
rem prompt's, gives way to vcvarsarm64's.
set "TOOLS_ARCH=%VSCMD_ARG_TGT_ARCH%"
if not defined TOOLS_ARCH set "TOOLS_ARCH=%Platform%"
if /i not "%TOOLS_ARCH%"=="arm64" goto :find_vs
where cl >nul 2>nul
if not errorlevel 1 goto :have_vs
:find_vs
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto :no_vs
set "VSINSTALL="
for /f "usebackq tokens=*" %%I in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.ARM64 -property installationPath`) do set "VSINSTALL=%%I"
if not defined VSINSTALL goto :no_vs
if not exist "%VSINSTALL%\VC\Auxiliary\Build\vcvarsarm64.bat" goto :no_vs
echo Visual Studio: %VSINSTALL%
rem vcvarsarm64 asks vswhere itself, by name.
set "PATH=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer;%PATH%"
call "%VSINSTALL%\VC\Auxiliary\Build\vcvarsarm64.bat" >nul
if /i not "%VSCMD_ARG_TGT_ARCH%"=="arm64" goto :no_vs
where cl >nul 2>nul
if errorlevel 1 goto :no_vs
rem CMake and Ninja as Visual Studio's C++ CMake tools ship them.
set "VSCMAKE=%VSINSTALL%\Common7\IDE\CommonExtensions\Microsoft\CMake"
if exist "%VSCMAKE%\CMake\bin\cmake.exe" set "PATH=%VSCMAKE%\CMake\bin;%VSCMAKE%\Ninja;%PATH%"
:have_vs
where cmake >nul 2>nul
if errorlevel 1 goto :no_cmake
where ninja >nul 2>nul
if errorlevel 1 goto :no_cmake

rem ---------------------------------------------------------------------
rem Build.
echo.
echo App     : %REPO%
echo Version : %VERSION%
echo Output  : %BUILD_DIR%
echo.

if not "%CLEAN%"=="1" goto :cleaned
if not exist "%BUILD_DIR%" goto :cleaned
echo Removing "%BUILD_DIR%" ...
rmdir /s /q "%BUILD_DIR%"
:cleaned

cmake -S "%REPO%" -B "%BUILD_DIR%" -G Ninja -DCMAKE_BUILD_TYPE=Release -DNIBBLER_BUILD_TESTS=OFF
if errorlevel 1 goto :fail
rem The application alone. A Release build copies the ARM64 C++ runtime it
rem was built with next to Nibbler.exe (CMakeLists.txt), and setup.iss ships
rem it from there.
cmake --build "%BUILD_DIR%" --target Nibbler
if errorlevel 1 goto :fail
if not exist "%BUILD_DIR%\Nibbler.exe" (
    echo Error: the build finished but "%BUILD_DIR%\Nibbler.exe" is missing.
    goto :fail
)
echo.
echo Build done:
echo   %BUILD_DIR%\Nibbler.exe

if /i not "%ACTION%"=="installer" goto :done

rem ---------------------------------------------------------------------
rem Installer.
set "ISCC="
if exist "%ProgramFiles(x86)%\Inno Setup 6\ISCC.exe" set "ISCC=%ProgramFiles(x86)%\Inno Setup 6\ISCC.exe"
if not defined ISCC if exist "%ProgramFiles%\Inno Setup 6\ISCC.exe" set "ISCC=%ProgramFiles%\Inno Setup 6\ISCC.exe"
if not defined ISCC if exist "%LOCALAPPDATA%\Programs\Inno Setup 6\ISCC.exe" set "ISCC=%LOCALAPPDATA%\Programs\Inno Setup 6\ISCC.exe"
if not defined ISCC for /f "delims=" %%P in ('where iscc 2^>nul') do if not defined ISCC set "ISCC=%%P"
if not defined ISCC goto :no_iscc

echo.
echo Compiling the installer ...
rem Up to five times, each a little longer after the last: the virus scanner
rem opens the new setup program while Inno Setup is still putting its icon
rem in, and the compile then fails with "EndUpdateResource failed (110)".
rem Excluding the Output folder from the scanner ends it altogether.
set /a TRY=0
:iscc_again
set /a TRY+=1
"%ISCC%" /Qp "%SCRIPT_DIR%setup.iss"
if not errorlevel 1 goto :iscc_done
if %TRY% geq 5 goto :fail
set /a WAIT=TRY*2
echo Inno Setup failed (attempt %TRY% of 5) -- usually the virus scanner holding the new file. Trying again in %WAIT% s ...
timeout /t %WAIT% /nobreak >nul
goto :iscc_again
:iscc_done
echo.
echo Installer done, in:
echo   %SCRIPT_DIR%Output
dir /b /o-d "%SCRIPT_DIR%Output\*.exe" 2>nul
goto :done

rem ---------------------------------------------------------------------
:not_arm64
echo Error: Nibbler builds on Windows on ARM (ARM64) only, and this machine
echo is %MACHINE%. The build runs a tool it has just built, so it has to run
echo on the processor it builds for.
goto :fail

:no_vs
echo Error: no Visual Studio with the C++ ARM64 build tools was found.
echo Install Visual Studio 2022 or later, or its Build Tools, with the workload
echo "Desktop development with C++" and its ARM64 build tools, the component
echo Microsoft.VisualStudio.Component.VC.Tools.ARM64.
goto :fail

:no_cmake
echo Error: CMake or Ninja was not found. They come with Visual Studio's
echo "C++ CMake tools for Windows" component; install that, or put both on PATH.
goto :fail

:no_iscc
echo Error: Inno Setup 6 was not found. Install it from https://jrsoftware.org/isdl.php
goto :fail

:done
echo.
echo Finished.
endlocal & exit /b 0

:fail
echo.
echo FAILED.
endlocal & exit /b 1
