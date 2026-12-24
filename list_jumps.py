"""List every day with a close-to-close move above 40% for the stocks in data_quality.csv.
Run after .\forecast.exe data 5 :   python list_jumps.py
Writes jump_details.csv (stock, date, previous close, close, move %), biggest moves first."""
import csv
from pathlib import Path

root = Path(__file__).resolve().parent
rows = []
for item in csv.DictReader(open(root / "data_quality.csv")):
    prev = None
    for row in csv.DictReader(open(root / "data" / f"{item['stock']}.csv")):
        close = float(row["Close"])
        if prev and abs(close / prev - 1) > 0.40:
            rows.append((item["stock"], row["Date"], prev, close, 100 * (close / prev - 1)))
        prev = close
rows.sort(key=lambda r: -abs(r[4]))
with open(root / "jump_details.csv", "w", newline="") as f:
    w = csv.writer(f)
    w.writerow(["stock", "date", "previous_close", "close", "move_pct"])
    w.writerows([(a, b, f"{c:.2f}", f"{d:.2f}", f"{e:.1f}") for a, b, c, d, e in rows])
print(f"{len(rows)} jump days in {len({r[0] for r in rows})} stocks. Biggest first:\n")
for a, b, c, d, e in rows[:25]:
    print(f"{a:12s} {b}  {c:10.2f} -> {d:10.2f}  {e:+9.1f}%")
print("\nFull list saved to jump_details.csv")
