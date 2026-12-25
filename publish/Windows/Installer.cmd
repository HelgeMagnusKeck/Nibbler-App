@echo off
rem Builds Nibbler and packs it into Output\Nibbler-VERSION-arm64.exe, or
rem -x64.exe on an x64 machine.
rem
rem Double-click it, or run it from a prompt; --clean rebuilds from
rem scratch. See nibbler-windows-common.cmd for what it does.
call "%~dp0nibbler-windows-common.cmd" installer %*
set "RC=%ERRORLEVEL%"
rem Kept open for a double-click, so the result can be read.
if not defined NIBBLER_NO_PAUSE pause
exit /b %RC%
