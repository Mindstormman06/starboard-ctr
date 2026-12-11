@echo off
setlocal
set "KIT_ARG1=%~1"
set "KIT_ARG2=%~2"
powershell -NoProfile -STA -ExecutionPolicy Bypass -File "%~dp0build.ps1"
exit /b %ERRORLEVEL%
