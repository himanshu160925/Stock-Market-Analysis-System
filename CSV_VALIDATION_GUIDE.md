# CSV validation update

Copy these four files into your project folder, preserving the tests directory.
Back up the files you replace first.

- main.cpp
- price_loader.h
- simulate_power.py
- tests/test_price_loader.cpp

The loader accepts the project's unquoted CSV format. Close must be positive
and finite. Open must also be positive and finite when present. Dates, when
present, must be valid YYYY-MM-DD dates in strictly increasing order.
Malformed files are skipped in folder mode with an error message.
Close-only files still use Close as Open for fills and emit a warning.
This fallback cannot establish actual next-open execution prices.
The power simulation now writes ISO dates.

## Verify in PowerShell

~~~powershell
g++ -O2 -std=c++17 -pthread main.cpp -o forecast.exe
g++ -O2 -std=c++17 tests/test_price_loader.cpp -o test_price_loader.exe
.\test_price_loader.exe
.\.venv\Scripts\python.exe -m pytest tests -v
.\.venv\Scripts\python.exe simulate_power.py
~~~

The simulation uses temporary generated data. Running the folder analysis
writes summary.csv in the current directory.
