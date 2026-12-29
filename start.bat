@echo off
chcp 65001 >nul
title Come2Store
cd /d "%~dp0"
py -3 -c "" >nul 2>nul && (py -3 server\server.py %* & goto end)
python -c "" >nul 2>nul && (python server\server.py %* & goto end)
echo.
echo   Python 3 is missing. Get it from https://www.python.org/downloads/ and run start.bat again.
echo.
:end
pause
