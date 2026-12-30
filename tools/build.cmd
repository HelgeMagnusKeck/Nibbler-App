@echo off
rem Builds Nibbler from any shell, Visual Studio's build tools found by vswhere.
rem
rem     tools\build.cmd [debug|release] [--target T] [--test] [--clean]
rem
rem debug     (default) the tree build-debug, tests included
rem release   the tree build-release, as publish\Windows builds it
rem --target  one target instead of all (Nibbler, tst_theme, ...)
rem --test    runs ctest after the build
rem --clean   deletes the tree first
rem
rem Nibbler is built for the machine it is built on, ARM64 or x64
rem (CMakeLists.txt says why), with Visual Studio's tools for it:
rem vcvarsarm64 or vcvars64, unless the prompt it is started from already
rem has a compiler for this machine on PATH.
setlocal EnableExtensions

rem Before the arguments: shift moves %0 along with them.
for %%I in ("%~dp0..") do set "REPO=%%~fI"

set "CONFIG=Debug"
set "TREE=build-debug"
set "TARGET="
set "TEST=0"
set "CLEAN=0"
:args
if "%~1"=="" goto :args_done
if /i "%~1"=="debug" (set "CONFIG=Debug" & set "TREE=build-debug" & goto :next_arg)
if /i "%~1"=="release" (set "CONFIG=Release" & set "TREE=build-release" & goto :next_arg)
if /i "%~1"=="--target" (set "TARGET=%~2" & shift & goto :next_arg)
if /i "%~1"=="--test" (set "TEST=1" & goto :next_arg)
if /i "%~1"=="--clean" (set "CLEAN=1" & goto :next_arg)
echo Error: unknown argument "%~1".
goto :fail
:next_arg
shift
goto :args
:args_done

set "BUILD_DIR=%REPO%\%TREE%"

rem The machine's own processor, from the registry. A shell running under
rem x64 emulation, Git Bash for one, hands PROCESSOR_ARCHITECTURE=AMD64 down
rem to this script on an ARM64 machine, so the variable cannot tell.
set "MACHINE="
for /f "tokens=3" %%A in ('reg query "HKLM\SYSTEM\CurrentControlSet\Control\Session Manager\Environment" /v PROCESSOR_ARCHITECTURE 2^>nul ^| findstr /i "REG_SZ"') do set "MACHINE=%%A"
if not defined MACHINE if defined PROCESSOR_ARCHITEW6432 set "MACHINE=%PROCESSOR_ARCHITEW6432%"
if not defined MACHINE set "MACHINE=%PROCESSOR_ARCHITECTURE%"
rem What it builds: ARCH, by the names of Visual Studio's prompts and
rem components.
set "ARCH="
if /i "%MACHINE%"=="ARM64" (set "ARCH=arm64" & set "VCVARS=vcvarsarm64.bat" & set "VCTOOLS=Microsoft.VisualStudio.Component.VC.Tools.ARM64")
if /i "%MACHINE%"=="AMD64" (set "ARCH=x64" & set "VCVARS=vcvars64.bat" & set "VCTOOLS=Microsoft.VisualStudio.Component.VC.Tools.x86.x64")
if not defined ARCH goto :not_supported

rem A developer prompt for this machine already has its compiler on PATH. A
rem compiler for anything else there gives way to the one vcvars sets up.
set "TOOLS_ARCH=%VSCMD_ARG_TGT_ARCH%"
if not defined TOOLS_ARCH set "TOOLS_ARCH=%Platform%"
if /i not "%TOOLS_ARCH%"=="%ARCH%" goto :find_vs
where cl >nul 2>nul
if not errorlevel 1 goto :have_vs
:find_vs
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto :no_vs
set "VSINSTALL="
for /f "usebackq tokens=*" %%I in (`"%VSWHERE%" -latest -products * -requires %VCTOOLS% -property installationPath`) do set "VSINSTALL=%%I"
if not defined VSINSTALL goto :no_vs
if not exist "%VSINSTALL%\VC\Auxiliary\Build\%VCVARS%" goto :no_vs
rem vcvars asks vswhere itself, by name.
set "PATH=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer;%PATH%"
call "%VSINSTALL%\VC\Auxiliary\Build\%VCVARS%" >nul
if /i not "%VSCMD_ARG_TGT_ARCH%"=="%ARCH%" goto :no_vs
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

if "%CLEAN%"=="1" if exist "%BUILD_DIR%" rmdir /s /q "%BUILD_DIR%"

cmake -S "%REPO%" -B "%BUILD_DIR%" -G Ninja -DCMAKE_BUILD_TYPE=%CONFIG%
if errorlevel 1 goto :fail
rem Not "if errorlevel 1": a linker that breaks off ends with -1, which that
rem takes for success.
if defined TARGET (
    cmake --build "%BUILD_DIR%" --target %TARGET% || goto :fail
) else (
    cmake --build "%BUILD_DIR%" || goto :fail
)
if "%TEST%"=="1" (
    ctest --test-dir "%BUILD_DIR%" --output-on-failure
    if errorlevel 1 goto :fail
)
echo BUILD OK: %BUILD_DIR%
endlocal & exit /b 0

:not_supported
echo Error: Nibbler builds on Windows on ARM (ARM64) and on x64 only, and this
echo machine is %MACHINE%. The build runs a tool it has just built, and the
echo tests, so it has to run on the processor it builds for.
goto :fail

:no_vs
echo Error: no Visual Studio with the C++ build tools for %ARCH% was found.
echo Install Visual Studio 2022 or later, or its Build Tools, with the workload
echo "Desktop development with C++" and its %ARCH% build tools, the component
echo %VCTOOLS%.
goto :fail

:no_cmake
echo Error: CMake or Ninja was not found. They come with Visual Studio's
echo "C++ CMake tools for Windows" component; install that, or put both on PATH.
:fail
echo BUILD FAILED
endlocal & exit /b 1
