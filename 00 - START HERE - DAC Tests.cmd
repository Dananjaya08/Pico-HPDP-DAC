@echo off
setlocal
title Pico HPDP DAC - Tests and Tools
python -u "%~dp0tools\Tests\dac_tools.py" %*
if errorlevel 1 (
    echo Check that Python 3 is installed and the tools folder is next to this launcher.
    pause
    exit /b 1
)
