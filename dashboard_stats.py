"""Statistical helpers shared by the dashboard and its tests."""
import numpy as np


def bh_q(p):
    """Benjamini-Hochberg adjusted values, preserving missing positions."""
    p = np.asarray(p, dtype=float)
    out = np.full(p.shape, np.nan, dtype=float)
    valid = np.isfinite(p) & (p >= 0) & (p <= 1)
    values = p[valid]
    if not len(values):
        return out
    order = np.argsort(values)
    adjusted = values[order] * len(values) / np.arange(1, len(values) + 1)
    adjusted = np.minimum.accumulate(adjusted[::-1])[::-1]
    restored = np.empty(len(values))
    restored[order] = np.minimum(adjusted, 1.0)
    out[valid] = restored
    return out


def with_q_values(frame):
    """Use engine q-values when present, otherwise adjust the full saved universe."""
    frame = frame.copy()
    for p_col, q_col in (("dm_p", "dm_q"), ("dir_p", "dir_q")):
        if q_col not in frame:
            frame[q_col] = bh_q(frame[p_col]) if p_col in frame else np.nan
    return frame


def _significant(q):
    try:
        return bool(np.isfinite(q) and 0 <= q < 0.05)
    except (TypeError, ValueError):
        return False


def outlook(sig, exp_chg, vol, skill, z, acc, upbase, sens, allow_unproven,
            error_p=None, direction_p=None, error_q=None, direction_q=None):
    """Count a forecast as tested only with positive skill and both adjusted tests."""
    move = exp_chg / vol if vol and np.isfinite(vol) and vol > 0 and np.isfinite(exp_chg) else 0.0
    call = "Up" if move >= sens else "Down" if move <= -sens else "Flat"
    tested = bool(np.isfinite(skill) and skill > 0 and _significant(error_q) and _significant(direction_q))
    f = call if call != "Flat" and (tested or allow_unproven) else "Flat"
    if sig == "BUY":
        label = "Conflict" if f == "Down" else "Bullish"
    elif sig == "SELL":
        label = "Conflict" if f == "Up" else "Bearish"
    else:
        label = {"Up": "Leaning bullish", "Down": "Leaning bearish", "Flat": "Neutral"}[f]
    note = ("signal and forecast agree" if (sig, f) in (("BUY", "Up"), ("SELL", "Down")) else
            "signal and forecast disagree" if label == "Conflict" else
            "forecast only" if sig == "HOLD" and f != "Flat" else
            "technical signal only" if f == "Flat" and sig != "HOLD" else "no clear lean")
    kind = {"Bullish": "buy", "Leaning bullish": "buy", "Bearish": "sell",
            "Leaning bearish": "sell", "Conflict": "hold"}.get(label, "neutral")
    return label, kind, call, tested, move, note
