"""Tests for the stock-universe loading and data-saving code.  Run:  python -m pytest tests -q"""
import sys
from pathlib import Path

import pandas as pd

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import update_market_data as u  # noqa: E402


def write(path, text):
    path.write_text(text, encoding="utf-8")
    return str(path)


def test_nse_keeps_only_eq_series_and_dedupes(tmp_path):
    p = write(tmp_path / "eq.csv",
              "SYMBOL,NAME OF COMPANY, SERIES, ISIN NUMBER\n"
              "tcs,Tata Consultancy Services Limited,EQ,INE467B01029\n"
              "SLOWCO,Slow Co,BE,INE000000001\n"
              "INFY,Infosys Limited,EQ,INE009A01021\n")
    out = u.load_nse(p)
    assert [i["file"] for i in out] == ["TCS", "INFY"]            # upper-cased, BE series dropped
    assert out[0]["ticker"] == "TCS.NS" and out[0]["name"].startswith("Tata")


def test_bse_skips_inactive_invalid_and_known_isin(tmp_path):
    p = write(tmp_path / "bse.csv",
              "Security Code,Issuer Name,Security Id,Security Name,Status,Group,Face Value,ISIN No,Industry,Instrument\n"
              "500001,A,A,A Ltd,Active,A,1,INE000A01011,x,Equity\n"
              "500002,B,B,B Ltd,Active,X,1,INE000B01011,x,Equity\n"
              "500003,C,C,C Ltd,Suspended,X,1,INE000C01011,x,Equity\n"
              "abc,D,D,D Ltd,Active,X,1,INE000D01011,x,Equity\n")
    out = u.load_bse(p, known_isins={"INE000A01011"})
    assert [i["file"] for i in out] == ["BSE_500002"] and out[0]["ticker"] == "500002.BO"


def test_clean_handles_timezones_and_missing_close():
    idx = pd.date_range("2026-01-01", periods=3, tz="Asia/Kolkata")
    df = pd.DataFrame({"Open": [1, 2, 3], "Close": [1.0, None, 3.0], "Volume": [10, 20, 30]}, index=idx)
    out = u.clean(df)
    assert len(out) == 2 and out.index.tz is None and out.index.name == "Date"
    assert u.clean(pd.DataFrame({"Open": [1]})).empty             # no Close column


def test_save_merges_without_duplicate_dates(tmp_path, monkeypatch):
    monkeypatch.setattr(u, "DATA_DIR", tmp_path)
    idx = pd.to_datetime(["2026-01-01", "2026-01-02"])
    old = pd.DataFrame({c: [1.0, 2.0] for c in u.COLUMNS}, index=idx)
    new = pd.DataFrame({c: [9.0, 3.0] for c in u.COLUMNS}, index=pd.to_datetime(["2026-01-02", "2026-01-05"]))
    assert u.save({"file": "TEST"}, old, new)
    df = pd.read_csv(tmp_path / "TEST.csv", index_col="Date")
    assert list(df.index) == ["2026-01-01", "2026-01-02", "2026-01-05"]
    assert df.loc["2026-01-02", "Close"] == 9.0                    # the newer value wins
