"""How good is the out-of-sample test at finding a real effect?  (a power check)

Creates simulated stocks: most are pure noise, some have a planted pattern (returns that partly
continue the previous day's move). Runs the engine on them and counts how many are detected.
Because the truth is known, this shows (a) the false-positive rate and (b) how large an effect
has to be before the test can see it with the amount of data we have.

  python simulate_power.py             450 noise + 25 strong + 25 weak stocks, 740 days each
  python simulate_power.py 900 50 50   a different mix
"""
from datetime import date, timedelta
import random
import subprocess
import sys
import tempfile
from pathlib import Path

import pandas as pd

APP_DIR = Path(__file__).resolve().parent
EXE = next((p for p in (APP_DIR / "forecast.exe", APP_DIR / "forecast") if p.exists()), None)
if EXE is None:
    sys.exit("Build the engine first:  g++ -O2 -std=c++17 -pthread main.cpp -o forecast")
n_noise, n_strong, n_weak = (int(a) for a in sys.argv[1:4]) if len(sys.argv) >= 4 else (450, 25, 25)

random.seed(11)


def write(folder, name, phi, days=740):
    price, ret = 100.0, 0.0
    with open(folder / f"{name}.csv", "w") as f:
        f.write("Date,Close\n")
        for i in range(days):
            ret = phi * ret + random.gauss(0.0003, 0.015)
            price *= 1 + ret
            f.write(f"{date(2020, 1, 1) + timedelta(days=i)},{price:.4f}\n")


with tempfile.TemporaryDirectory() as tmp:
    data = Path(tmp) / "data"
    data.mkdir()
    for k in range(n_noise): write(data, f"NOISE{k}", 0.0)
    for k in range(n_strong): write(data, f"STRONG{k}", 0.30)   # day-to-day autocorrelation 0.30
    for k in range(n_weak): write(data, f"WEAK{k}", 0.15)       # autocorrelation 0.15
    subprocess.run([str(EXE), str(data), "5"], cwd=tmp, check=True, capture_output=True)
    s = pd.read_csv(Path(tmp) / "summary.csv")

s["group"] = s.stock.str.replace(r"\d+$", "", regex=True)
table = s.groupby("group").agg(
    stocks=("stock", "count"),
    forecast_p05=("dm_p", lambda x: int((x < 0.05).sum())),
    forecast_after_correction=("dm_q", lambda x: int((x < 0.05).sum())),
    direction_p05=("dir_p", lambda x: int((x < 0.05).sum())),
    direction_after_correction=("dir_q", lambda x: int((x < 0.05).sum())))
print("\nDetections (p05 = significant before correction, after_correction = survive the false-discovery correction)\n")
print(table.to_string())
print("\nNOISE rows show false positives; STRONG and WEAK rows show how much of a real effect the test can find.")
