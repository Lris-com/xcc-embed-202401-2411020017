@echo off
chcp 65001 >nul
cd /d "%~dp0"

set "PY=C:\Users\Lenovo\.dsh\dsh-runtimes\dsh-primary-runtime\dependencies\python\python.exe"
if not exist "%PY%" set "PY=python"

if "%~1"=="" goto usage

echo Gateway on %1 ...
"%PY%" gateway.py --port %1 --http-port 8765
echo.
echo Stopped. Press any key to close.
pause >nul
exit /b 0

:usage
echo Usage: run_gateway.bat COM7
echo Run "%PY%" gateway.py --list   to see the ports.
pause >nul
exit /b 1
