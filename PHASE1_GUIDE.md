# Phase 1 replacement files

Copy these files into the existing project folder, keeping the tests directory.
Keep a backup of the files being replaced. No market data is included.

- combined_app.py
- dashboard_stats.py (new)
- tests/test_dashboard_helpers.py
- tests/test_backtest_timing.cpp

The dashboard uses full-universe adjusted values and positive out-of-sample
skill before marking a forecast as tested. The existing option to count
unproven forecasts remains available. Individual stock views require a
current summary.csv for adjusted values.

## Verify in PowerShell

```powershell
g++ -O2 -std=c++17 -pthread main.cpp -o forecast.exe
g++ -O2 -std=c++17 tests/test_indicators.cpp -o test_indicators.exe
.\test_indicators.exe
g++ -O2 -std=c++17 tests/test_stats.cpp -o test_stats.exe
.\test_stats.exe
g++ -O2 -std=c++17 tests/test_backtest_timing.cpp -o test_backtest_timing.exe
.\test_backtest_timing.exe
.\.venv\Scripts\python.exe -m pytest tests -v
```

Run the folder analysis to refresh summary.csv before reviewing tested forecasts.
This replaces the existing summary.csv in the current directory.

CSV input validation and the loading optimization remain pending.
