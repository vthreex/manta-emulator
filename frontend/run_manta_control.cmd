@echo off
cd /d "%~dp0\.."
where python >nul 2>nul && (python frontend\manta_control.py %* & goto :eof)
where py >nul 2>nul && (py -3 frontend\manta_control.py %* & goto :eof)
set "PY=%LOCALAPPDATA%\Python\pythoncore-3.15-64\python.exe"
if exist "%PY%" ("%PY%" frontend\manta_control.py %* & goto :eof)
echo Python not found. Install it from python.org or the Microsoft Store.
pause
