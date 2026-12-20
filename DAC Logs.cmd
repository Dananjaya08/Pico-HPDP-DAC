@echo off
python -u "%~dp0dac_logs.py"
if errorlevel 1 pause
