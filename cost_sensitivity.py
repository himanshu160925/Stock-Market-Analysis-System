"""How much do trading costs change the backtest?  (cost sensitivity)

Runs the whole engine several times with different fee and slippage levels and prints, for each level,
the average strategy return, how many stocks beat buy and hold, and the average number of trades.
Orders always fill at the next day's open.

  python cost_sensitivity.py            only stocks with average daily turnover >= 5 crore
  python cost_sensitivity.py 20         different turnover cut-off (crore)

Needs the engine built in this folder, plus data/ (and universe_info.csv for the liquidity filter).
"""
import subprocess
import sys
import tempfile
from pathlib import Path

import pandas as pd

APP_DIR = Path(__file__).resolve().parent
EXE = next((p for p in (APP_DIR / "forecast.exe", APP_DIR / "forecast") if p.exists()), None)
if EXE is None:
    sys.exit("Build the engine first:  g++ -O2 -std=c++17 -pthread main.cpp -o forecast")
min_turnover = float(sys.argv[1]) if len(sys.argv) > 1 else 5.0

# (fee % per trade, slippage % per trade). Indian equity delivery trades also pay STT and other charges,
# so the higher rows are not unrealistic for a small account.
scenarios = [(0.0, 0.0), (0.1, 0.0), (0.1, 0.05), (0.2, 0.1), (0.5, 0.25)]

keep = None
meta = APP_DIR / "universe_info.csv"
if meta.exists():
    info = pd.read_csv(meta).set_index("stock")
    keep = set(info.index[info["avg_turnover_cr"] >= min_turnover])

rows = []
for fee, slip in scenarios:
    with tempfile.TemporaryDirectory() as tmp:
        subprocess.run([str(EXE), str(APP_DIR / "data"), "5", f"--fee={fee}", f"--slip={slip}"],
                       cwd=tmp, check=True, capture_output=True)
        s = pd.read_csv(Path(tmp) / "summary.csv")
    if keep is not None:
        s = s[s.stock.isin(keep)]
    edge = s.strategy_return_pct - s.buyhold_return_pct
    rows.append({"fee %": fee, "slippage %": slip, "stocks": len(s),
                 "avg strategy %": s.strategy_return_pct.mean(), "median strategy %": s.strategy_return_pct.median(),
                 "avg buy&hold %": s.buyhold_return_pct.mean(), "% beating buy&hold": 100 * (edge > 0).mean(),
                 "avg trades": s.trades.mean(),
                 "avg Sharpe strategy": s.sharpe.mean() if "sharpe" in s else float("nan"),
                 "avg Sharpe buy&hold": s.buyhold_sharpe.mean() if "buyhold_sharpe" in s else float("nan")})
table = pd.DataFrame(rows).round(2)
print(f"\nCost sensitivity, orders fill at the next day's open"
      + (f", stocks with turnover >= {min_turnover} crore" if keep is not None else "") + "\n")
print(table.to_string(index=False))
table.to_csv(APP_DIR / "cost_sensitivity.csv", index=False)
print("\nSaved cost_sensitivity.csv. Buy and hold also pays the fee and slippage once, on entry.")
print("Sharpe = average daily return / its standard deviation, times sqrt(252), risk-free rate 0.")
