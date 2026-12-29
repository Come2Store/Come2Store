@echo off
chcp 65001 >nul
title Build the PS4 apps
where wsl >nul 2>nul || (echo WSL is required. How to turn it on: docs\3-building.md & pause & exit /b 1)
wsl --cd "%~dp0." bash tools/build.sh %*
pause
