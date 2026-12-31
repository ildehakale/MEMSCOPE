@echo off
rem Double-click, or run in a terminal: install.cmd [-Deps] [-Uninstall]
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0install.ps1" %*
set "result=%errorlevel%"
echo %cmdcmdline% | find /i "%~nx0" >nul && pause
exit /b %result%
