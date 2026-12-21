"""Compare batch loading modes on a small, isolated dataset."""
from datetime import date, timedelta
from pathlib import Path
import math
import os
import shutil
import subprocess

import pytest


@pytest.fixture(scope="module")
def engine(tmp_path_factory):
    compiler = shutil.which("g++")
    if compiler is None:
        pytest.skip("g++ is required for the loading integration test")
    folder = tmp_path_factory.mktemp("engine")
    exe = folder / ("forecast.exe" if os.name == "nt" else "forecast")
    source = Path(__file__).resolve().parents[1] / "main.cpp"
    subprocess.run([compiler, "-O2", "-std=c++17", "-pthread", str(source), "-o", str(exe)], check=True)
    return exe


def test_loading_modes_produce_same_summary(engine, tmp_path):
    data = tmp_path / "data"
    data.mkdir()
    for name, with_open in (("AAA", True), ("BBB", True), ("CLOSEONLY", False)):
        with (data / (name + ".csv")).open("w", encoding="utf-8") as out:
            out.write("Date,Open,Close\n" if with_open else "Date,Close\n")
            for i in range(360):
                day = date(2020, 1, 1) + timedelta(days=i)
                close = 100 + math.sin(i / 8) * 5 + i / 50
                out.write(f"{day},{close - .2:.4f},{close:.4f}\n" if with_open else f"{day},{close:.4f}\n")
    (data / "BAD.csv").write_text("Date,Open,Close\n2024-01-01,0,1\n", encoding="utf-8")
    summaries = []
    for args in ([], ["--load=sequential", "--threads=4"], ["--load=concurrent", "--threads=4"]):
        result = subprocess.run([str(engine), str(data), "5", *args], cwd=tmp_path,
                                capture_output=True, text=True, check=True)
        assert "invalid Open" in result.stderr
        assert "no Open column" in result.stderr
        summaries.append((tmp_path / "summary.csv").read_bytes())
    assert summaries[0] == summaries[1] == summaries[2]
    assert b"BAD," not in summaries[0]
