@echo off
chcp 65001 >nul
title Come2Store + Windows
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0server\autostart.ps1"
pause
