@echo off
rem Double-click this file. It finds your ROMs, sets everything up, builds the game and starts it.
rem   Build Lucky and Wild.bat           build the game (first time), then play it
rem   Build Lucky and Wild.bat rebuild   build the game again from scratch
rem After the first build, "Play Lucky and Wild.exe" (or LuckyWild.exe) starts the game directly.
setlocal
title Lucky and Wild
cd /d "%~dp0"
echo.
set "PY="
py -3 --version >nul 2>nul
if not errorlevel 1 set "PY=py -3"
if defined PY goto have_python
python --version >nul 2>nul
if not errorlevel 1 set "PY=python"
if defined PY goto have_python
echo   Python was not found. Install it from https://www.python.org/downloads/
echo   (tick "Add python.exe to PATH" in the installer), then run this again.
echo.
pause
exit /b 1
:have_python
%PY% tools\build.py %*
if errorlevel 1 goto failed
exit /b 0
:failed
echo.
pause
exit /b 1
