@echo off
chcp 65001 >nul
cd /d "%~dp0"
set "PY=C:\Users\Lenovo\.dsh\dsh-runtimes\dsh-primary-runtime\dependencies\python\python.exe"
if not exist "%PY%" set "PY=python"
echo Simulator mode (no board needed) ...
"%PY%" gateway.py --simulate --http-port 8765 --open
echo.
echo Stopped. Press any key to close.
pause >nul
