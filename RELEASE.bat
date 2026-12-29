@echo off
chcp 65001 >nul
title Release Come2Store
cd /d "%~dp0"
py -3 -c "" >nul 2>nul && (py -3 tools\release.py %* & goto end)
python tools\release.py %*
:end
pause
