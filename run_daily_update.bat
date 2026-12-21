
@echo off
setlocal
cd /d "%~dp0"
set "LOG=%~dp0market_update.log"

echo [%date% %time%] Starting market data update...

if exist ".venv\Scripts\python.exe" (
    ".venv\Scripts\python.exe" update_market_data.py
) else (
    python update_market_data.py
)

if errorlevel 1 goto update_failed

where g++ >nul 2>&1
if errorlevel 1 goto compiler_missing

g++ -O2 -std=c++17 main.cpp -o forecast.exe >> "%LOG%" 2>&1
if errorlevel 1 goto build_failed

.\forecast.exe data 5 >> "%LOG%" 2>&1
if errorlevel 1 goto analysis_failed

echo [%date% %time%] Update and analysis completed successfully.
echo Log: %LOG%
exit /b 0

:update_failed
echo Market data update failed. See %LOG%.
exit /b 1

:compiler_missing
echo g++ was not found. Install a C++17 compiler and add it to PATH.
echo Market data was updated, but analysis was not regenerated.
exit /b 2

:build_failed
echo C++ engine build failed. See %LOG%.
exit /b 3

:analysis_failed
echo C++ analysis failed. See %LOG%.
exit /b 4
