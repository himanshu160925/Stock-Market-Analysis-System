"""Regression tests for dashboard statistical helpers."""
from pathlib import Path
import sys

import numpy as np
import pandas as pd

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from dashboard_stats import bh_q, outlook, with_q_values


def test_bh_q_ignores_nan_and_preserves_positions():
    got = bh_q([0.01, np.nan, 0.04, 0.20])
    np.testing.assert_allclose(got[[0, 2, 3]], [0.03, 0.06, 0.20])
    assert np.isnan(got[1])


def test_outlook_requires_both_tests_and_positive_skill():
    args = ("BUY", 1.0, 2.0, 5.0, 2.0, 60.0, 50.0, 0.2, False)
    assert not outlook(*args, error_p=0.001, direction_p=0.001)[3]
    assert outlook(*args, error_q=0.03, direction_q=0.04)[3]
    assert not outlook(*args, error_q=0.03, direction_q=0.20)[3]
    assert not outlook("BUY", 1, 2, -1, 2, 60, 50, .2, False,
                       error_q=.03, direction_q=.04)[3]


def test_missing_results_do_not_count_as_tested():
    args = ("HOLD", 1, 2, 5, 2, 60, 50, .2)
    assert outlook(*args, False, error_q=np.nan, direction_q=.01)[0] == "Neutral"
    assert outlook(*args, True, error_q=np.nan, direction_q=.01)[0] == "Leaning bullish"


def test_q_values_use_full_universe_and_preserve_engine_values():
    frame = pd.DataFrame({"dm_p": [.01, .8, .9], "dir_p": [.02, .7, .9]})
    adjusted = with_q_values(frame)
    assert np.isclose(adjusted.loc[0, "dm_q"], .03)
    assert np.isclose(adjusted.loc[0, "dir_q"], .06)
    adjusted.loc[0, "dm_q"] = .123
    assert with_q_values(adjusted).loc[0, "dm_q"] == .123
