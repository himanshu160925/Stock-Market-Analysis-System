# Engine diagnostics update

Back up main.cpp and price_loader.h, then copy both replacement files into
the project folder. No other source files need replacing.

Sequential loading remains the default. The phase line measures file reading,
CSV parsing and validation together, and parallel analysis wall time.
The loading-files and analysis line reports summed per-file elapsed times.
Those sums can exceed wall time when workers run concurrently.

The engine now checks summary.csv on close, flushes the final message, and
continues with available workers if starting another thread fails.

Build and verify in PowerShell

~~~powershell
g++ -O2 -std=c++17 -pthread main.cpp -o forecast.exe
.\forecast.exe data 5 | Out-Host
$LASTEXITCODE
~~~

To capture streams separately

~~~powershell
.\forecast.exe data 5 1> stdout.txt 2> stderr.txt
$code = $LASTEXITCODE
"Exit code: $code"
Get-Content stdout.txt
Get-Content stderr.txt
~~~

The engine overwrites summary.csv in the current directory.
The missing-summary symptom was not reproduced in the archived-data runs.
The changes do not establish the cause of the reported 51-second run.
No huge-jump detection or Sharpe calculations were added.
