# Sequential loading update

Copy main.cpp and tests/test_loading_modes.py into the project, keeping the
tests directory. Back up your existing main.cpp first. The previous CSV
validation update, including price_loader.h, must already be installed.

Sequential loading is now the default. Each stock is loaded once, then
analysed by a worker. The price arrays are moved to their worker and released
after analysis. Use --load=concurrent for the previous loading approach.

## Build and test in PowerShell

~~~powershell
g++ -O2 -std=c++17 -pthread main.cpp -o forecast.exe
.\.venv\Scripts\python.exe -m pytest tests -v
~~~

## Compare modes

These commands overwrite summary.csv in the current folder.

~~~powershell
.\forecast.exe data 5 --load=sequential --threads=4
.\forecast.exe data 5 --load=concurrent --threads=4
~~~

The loading and analysis phase timings exclude final statistical correction
and CSV output. The price capacity estimate covers the loaded double arrays.
Use the concurrent mode if retaining all prices exceeds available memory.

## Archived dataset benchmark

The sequential 4-thread run took 9.58 s in the engine, including 6.82 s
loading and 2.76 s analysis. The concurrent 12-thread run took 22.26 s.
Thread counts differ in this comparison. All tested modes produced the same
summary.csv. Results vary by computer and disk conditions.
