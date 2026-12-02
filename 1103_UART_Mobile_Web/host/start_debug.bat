@echo off
REM Same as start.bat but writes everything to run.log, to diagnose a crash.
chcp 65001 >nul
cd /d "%~dp0"
set "PY=C:\Users\Lenovo\.dsh\dsh-runtimes\dsh-primary-runtime\dependencies\python\python.exe"
if not exist "%PY%" set "PY=python"

echo Running diagnostics, output goes to run.log ...
"%PY%" --version > run.log 2>&1
echo ---- gateway ---- >> run.log
"%PY%" gateway.py --auto-port --http-port 8765 >> run.log 2>&1
echo.
echo Done. Please send the file run.log
echo Path: %CD%\run.log
notepad run.log
pause >nul
