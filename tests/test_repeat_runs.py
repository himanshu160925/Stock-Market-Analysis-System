"""Run the engine several times with default threads; every run must exit 0 and give the same summary."""
import subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
EXE = next((p for p in (ROOT / "forecast.exe", ROOT / "forecast") if p.exists()), None)

def test_repeat_runs_are_stable():
    assert EXE, "build the engine first"
    first = None
    for _ in range(20):
        with tempfile.TemporaryDirectory() as tmp:
            r = subprocess.run([str(EXE), str(ROOT / "data"), "5"], cwd=tmp, capture_output=True)
            assert r.returncode == 0, f"crashed with exit code {r.returncode}"
            summary = (Path(tmp) / "summary.csv").read_text()
        first = first or summary
        assert summary == first