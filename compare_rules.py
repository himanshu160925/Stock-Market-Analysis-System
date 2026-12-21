"""Compare the classic RSI+MACD rule with the trend-filtered rule across all your stocks.

  python compare_rules.py            only stocks with average daily turnover >= 5 crore
  python compare_rules.py 20         use a different turnover cut-off (crore)

Needs forecast.exe (or forecast) built in this folder, plus data/ (and universe_info.csv for the filter).
"""
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np
import pandas as pd

APP_DIR = Path(__file__).resolve().parent
EXE = next((p for p in (APP_DIR / "forecast.exe", APP_DIR / "forecast") if p.exists()), None)
if EXE is None:
    sys.exit("Build the engine first:  g++ -O2 -std=c++17 -pthread main.cpp -o forecast")
min_turnover = float(sys.argv[1]) if len(sys.argv) > 1 else 5.0


def run(extra):
    with tempfile.TemporaryDirectory() as tmp:
        subprocess.run([str(EXE), str(APP_DIR / "data"), "5", *extra], cwd=tmp, check=True, capture_output=True)
        return pd.read_csv(Path(tmp) / "summary.csv").set_index("stock")


print("Running both rules (this takes a minute for thousands of stocks)...")
trend, classic = run([]), run(["--classic"])
meta = APP_DIR / "universe_info.csv"
keep = trend.index
if meta.exists():
    m = pd.read_csv(meta).set_index("stock")
    keep = [s for s in trend.index if m["avg_turnover_cr"].get(s, 0) >= min_turnover]
    print(f"Using {len(keep)} of {len(trend)} stocks with turnover >= {min_turnover} crore")
trend, classic = trend.loc[keep], classic.loc[keep]

rows = {}
for name, d in (("Classic (RSI+MACD)", classic), ("Trend-filtered", trend)):
    edge = d.strategy_return_pct - d.buyhold_return_pct
    rows[name] = {"stocks": len(d), "avg strategy %": d.strategy_return_pct.mean(),
                  "median strategy %": d.strategy_return_pct.median(), "avg buy&hold %": d.buyhold_return_pct.mean(),
                  "% beating buy&hold": 100 * (edge > 0).mean(), "avg edge (pts)": edge.mean(),
                  "median trades": d.trades.median()}
out = pd.DataFrame(rows).T.round(2)
print("\n" + out.to_string())

diff = (trend.strategy_return_pct - classic.strategy_return_pct).dropna()
t = diff.mean() / (diff.std() / np.sqrt(len(diff))) if len(diff) > 1 and diff.std() > 0 else float("nan")
print(f"\nTrend-filtered minus classic, per stock: mean {diff.mean():+.2f} pts, t-statistic {t:+.2f}")
print("(|t| above about 2 would be a real difference. Caution: stocks move together, so even that is optimistic.)")
out.to_csv(APP_DIR / "rule_comparison.csv")
