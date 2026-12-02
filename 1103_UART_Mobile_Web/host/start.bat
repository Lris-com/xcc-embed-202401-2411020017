@echo off
chcp 65001 >nul
cd /d "%~dp0"

set "PY=C:\Users\Lenovo\.dsh\dsh-runtimes\dsh-primary-runtime\dependencies\python\python.exe"
if not exist "%PY%" set "PY=python"

echo ============================================================
echo  Spark DHT11 Web gateway
echo  python: %PY%
echo ============================================================
echo.

"%PY%" gateway.py --auto-port --http-port 8765 --open
set "RC=%ERRORLEVEL%"

echo.
echo ------------------------------------------------------------
echo Gateway exited with code %RC%
echo If the browser did not open, type 127.0.0.1:8765  manually.
echo Press any key to close this window.
pause >nul
