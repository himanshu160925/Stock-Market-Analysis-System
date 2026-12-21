"""Market data updater for ALL NSE stocks (plus optional BSE). Batched, resumable, safe writes.

  python update_market_data.py                        universe = EQUITY_L.csv (or symbols.txt)
  python update_market_data.py --bse ListOfScripts.csv   also add BSE-only stocks
  python update_market_data.py --limit 100            test run on the first 100 stocks
  python update_market_data.py --full                 re-download everything (do monthly)
"""
import argparse
import csv
import time
from pathlib import Path

import pandas as pd

try:
    import yfinance as yf
except ImportError:  # allows offline tests of parsing/merge logic without download extras
    yf = None

BASE_DIR = Path(__file__).resolve().parent
DATA_DIR = BASE_DIR / "data"
NSE_FILE = BASE_DIR / "EQUITY_L.csv"
SYMBOL_FILE = BASE_DIR / "symbols.txt"
META_FILE = BASE_DIR / "universe_info.csv"
FAILED_FILE = BASE_DIR / "failed_symbols.txt"
LOG_FILE = BASE_DIR / "market_update.log"
COLUMNS = ["Open", "High", "Low", "Close", "Volume"]
CHUNK = 25  # tickers per Yahoo request

DATA_DIR.mkdir(exist_ok=True)


def log(message):
    line = f"[{pd.Timestamp.now().strftime('%Y-%m-%d %H:%M:%S')}] {message}"
    print(line, flush=True)
    with open(LOG_FILE, "a", encoding="utf-8") as f:
        f.write(line + "\n")


# ---------------- which stocks? ----------------
def read_table(path):
    with open(path, newline="", encoding="utf-8-sig") as f:
        rows = [r for r in csv.reader(f) if r]
    return [h.strip().lower() for h in rows[0]], rows[1:]


def col(header, *names):
    for n in names:
        if n in header:
            return header.index(n)
    for i, h in enumerate(header):
        if any(n in h for n in names):
            return i
    return None


def cell(row, i):
    return row[i].strip() if i is not None and i < len(row) else ""


def load_nse(path):
    header, rows = read_table(path)
    i_sym, i_name = col(header, "symbol"), col(header, "name of company", "company name")
    i_ser, i_isin = col(header, "series"), col(header, "isin number", "isin")
    if i_sym is None:
        raise SystemExit(f"No Symbol column in {path}")
    out = []
    for r in rows:
        sym = cell(r, i_sym).upper()
        if not sym or (i_ser is not None and cell(r, i_ser) != "EQ"):
            continue  # normal equity shares only
        out.append({"file": sym, "ticker": sym + ".NS", "exchange": "NSE",
                    "name": cell(r, i_name) or sym, "isin": cell(r, i_isin)})
    return out


def load_bse(path, known_isins):
    header, rows = read_table(path)
    i_code = col(header, "security code", "scrip code")
    i_name = col(header, "security name", "issuer name")
    i_isin, i_status, i_inst = col(header, "isin no", "isin"), col(header, "status"), col(header, "instrument")
    if i_code is None:
        raise SystemExit(f"No Security Code column in {path}")
    out = []
    for r in rows:
        code = cell(r, i_code)
        if not code.isdigit():
            continue
        if i_status is not None and cell(r, i_status).lower() not in ("active", ""):
            continue
        if i_inst is not None and cell(r, i_inst).lower() not in ("equity", ""):
            continue
        isin = cell(r, i_isin)
        if isin and isin in known_isins:
            continue  # already covered by its NSE listing
        out.append({"file": f"BSE_{code}", "ticker": f"{code}.BO", "exchange": "BSE",
                    "name": cell(r, i_name) or code, "isin": isin})
    return out


def build_universe(bse_path, limit):
    if NSE_FILE.exists():
        items = load_nse(NSE_FILE)
    elif SYMBOL_FILE.exists():
        syms = [l.strip().upper() for l in open(SYMBOL_FILE, encoding="utf-8")
                if l.strip() and not l.startswith("#")]
        items = [{"file": s, "ticker": s + ".NS", "exchange": "NSE", "name": s, "isin": ""} for s in syms]
    else:
        raise SystemExit("Need EQUITY_L.csv or symbols.txt in this folder.")
    if bse_path:
        items += load_bse(bse_path, {i["isin"] for i in items if i["isin"]})
    seen, unique = set(), []
    for it in items:
        if it["file"] not in seen:
            seen.add(it["file"])
            unique.append(it)
    return unique[:limit] if limit else unique


# ---------------- download + save ----------------
def clean(df):
    if df is None or df.empty or "Close" not in df.columns:
        return pd.DataFrame()
    df = df[[c for c in COLUMNS if c in df.columns]].copy()
    df.index = pd.to_datetime(df.index).tz_localize(None)
    df.index.name = "Date"
    for c in df.columns:
        df[c] = pd.to_numeric(df[c], errors="coerce")
    return df.dropna(subset=["Close"])


def fetch(tickers, start=None):
    """Returns {ticker: DataFrame}, or None if Yahoo failed."""
    if yf is None:
        raise RuntimeError("yfinance is required for market-data downloads. Install it with: pip install yfinance")
    kw = dict(interval="1d", auto_adjust=True, progress=False, threads=True, group_by="ticker")
    if start:
        kw["start"] = start
    else:
        kw["period"] = "3y"
    raw = None
    for attempt in (1, 2):
        try:
            raw = yf.download(tickers, **kw)
            break
        except Exception as e:
            log(f"download error: {e}" + (" - retrying" if attempt == 1 else ""))
            time.sleep(5)
    else:
        return None
    result = {}
    if raw is None or raw.empty:
        return result
    if isinstance(raw.columns, pd.MultiIndex):
        top = set(raw.columns.get_level_values(0))
        for t in tickers:
            if t in top:
                result[t] = clean(raw[t])
    elif len(tickers) == 1:
        result[tickers[0]] = clean(raw)
    return result


def read_existing(path):
    if not path.exists():
        return pd.DataFrame()
    try:
        return pd.read_csv(path, index_col="Date", parse_dates=True)
    except Exception:
        return pd.DataFrame()


def save(item, existing, new):
    combined = pd.concat([existing, new]) if not existing.empty else new
    combined = combined[~combined.index.duplicated(keep="last")].sort_index()
    for c in COLUMNS:
        if c not in combined.columns:
            combined[c] = pd.NA
    combined = combined[COLUMNS]
    combined.index.name = "Date"
    if combined["Close"].dropna().empty:
        return False
    path = DATA_DIR / f"{item['file']}.csv"
    tmp = path.with_suffix(".tmp")
    combined.to_csv(tmp, date_format="%Y-%m-%d")
    tmp.replace(path)  # replace only after a successful write
    return True


def write_meta(items):
    rows = []
    for it in items:
        p = DATA_DIR / f"{it['file']}.csv"
        if not p.exists():
            continue
        try:
            df = pd.read_csv(p, usecols=["Date", "Close", "Volume"], parse_dates=["Date"]).tail(60)
        except Exception:
            continue
        turnover = (df["Close"] * df["Volume"]).mean() / 1e7  # rupees -> crore
        rows.append({"stock": it["file"], "name": it["name"], "exchange": it["exchange"],
                     "last_date": df["Date"].max().date(),
                     "avg_turnover_cr": round(turnover, 2) if pd.notna(turnover) else 0.0})
    pd.DataFrame(rows).to_csv(META_FILE, index=False)


# ---------------- main ----------------
def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--bse", help="BSE equity list CSV (downloaded from bseindia.com)")
    ap.add_argument("--limit", type=int, help="only the first N stocks (for testing)")
    ap.add_argument("--full", action="store_true", help="re-download full history for everything")
    args = ap.parse_args()

    items = build_universe(args.bse, args.limit)

    # Use the latest expected completed weekday session.
    # NSE normally closes at 3:30 PM; allow time for daily data to appear.
    # This is a time-based approximation and does not account for exchange holidays.
    now = pd.Timestamp.now()
    today = now.normalize()
    if now.weekday() < 5 and now.hour >= 18:
        target = today
    else:
        target = today - pd.offsets.BDay(1)

    fresh, partial, existing_of, current = [], [], {}, 0
    for it in items:
        ex = read_existing(DATA_DIR / f"{it['file']}.csv")
        full = (not ex.empty) and all(c in ex.columns for c in COLUMNS)
        if args.full or not full:
            fresh.append(it)
        elif ex.index.max() >= target:
            current += 1
        else:
            existing_of[it["file"]] = ex
            partial.append(it)

    log("=" * 50)
    log(f"Target completed session: {target.date()}")
    log(f"{len(items)} stocks | {current} up to date | {len(partial)} to update | {len(fresh)} to download in full")
    partial.sort(key=lambda it: existing_of[it["file"]].index.max())
    jobs = [(fresh[i:i + CHUNK], None) for i in range(0, len(fresh), CHUNK)]
    jobs += [(partial[i:i + CHUNK], True) for i in range(0, len(partial), CHUNK)]

    updated, unchanged, failed = 0, 0, []
    for n, (chunk, inc) in enumerate(jobs, 1):
        start = None
        if inc:
            start = (min(existing_of[it["file"]].index.max() for it in chunk) + pd.Timedelta(days=1)).strftime("%Y-%m-%d")
        data = fetch([it["ticker"] for it in chunk], start)
        for it in chunk:
            if data is None:
                failed.append(it["file"])
                continue
            new = data.get(it["ticker"], pd.DataFrame())
            if new.empty:
                if inc:
                    unchanged += 1          # no new trading day yet - not an error
                else:
                    failed.append(it["file"])  # no data at all: delisted, new listing or wrong ticker
                continue
            old = existing_of.get(it["file"], pd.DataFrame()) if inc else pd.DataFrame()
            if save(it, old, new):
                updated += 1
            else:
                failed.append(it["file"])
        log(f"batch {n}/{len(jobs)} done | updated {updated} | unchanged {unchanged} | failed {len(failed)}")
        time.sleep(1)

    write_meta(items)
    FAILED_FILE.write_text("\n".join(failed), encoding="utf-8")
    log(f"Finished: {updated} updated, {unchanged} unchanged, {current} already current, {len(failed)} failed")
    if failed:
        log(f"Failed list saved to {FAILED_FILE.name} (first 15: {', '.join(failed[:15])})")
    log("=" * 50)


if __name__ == "__main__":
    main()
