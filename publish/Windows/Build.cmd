@echo off
rem Builds Nibbler in Release into REPO\build-release.
rem
rem Double-click it, or run it from a prompt; --clean rebuilds from
rem scratch. See nibbler-windows-common.cmd for what it does.
call "%~dp0nibbler-windows-common.cmd" build %*
set "RC=%ERRORLEVEL%"
rem Kept open for a double-click, so the result can be read.
if not defined NIBBLER_NO_PAUSE pause
exit /b %RC%
