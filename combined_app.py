# Stock Analyzer dashboard. The C++ engine (forecast / forecast.exe) does the forecasting,
# signals and backtest; this app runs it and presents the results.
# Run:  python -m streamlit run combined_app.py
import html
import re
import subprocess
import tempfile
from pathlib import Path

import numpy as np
import pandas as pd
import plotly.express as px
import plotly.graph_objects as go
import streamlit as st
from plotly.subplots import make_subplots

from news_sentiment import calculate_sentiment_summary, fetch_news
from dashboard_stats import bh_q, outlook, with_q_values

APP_DIR = Path(__file__).resolve().parent


def nse_holidays():
    """Dates from nse_holidays.txt (one YYYY-MM-DD per line, # starts a comment)."""
    path = APP_DIR / "nse_holidays.txt"
    if not path.exists():
        return []
    lines = (line.split("#")[0].strip() for line in path.read_text(encoding="utf-8").splitlines())
    return [d for d in lines if d]
DATA_DIR = APP_DIR / "data"
EXE = next((p for p in (APP_DIR / "forecast.exe", APP_DIR / "forecast") if p.exists()), None)
UP, DOWN, ACCENT, AMBER, VIOLET = "#22c55e", "#ef4444", "#38bdf8", "#f59e0b", "#a78bfa"

st.set_page_config(page_title="Stock Analyzer", page_icon="📈", layout="wide")
st.markdown("""<style>
.block-container{padding-top:1.4rem;max-width:1500px}
.pill{display:inline-block;padding:.2rem .85rem;border-radius:999px;font-weight:700;font-size:.95rem;letter-spacing:.02em}
.pill.buy{background:rgba(34,197,94,.14);color:#22c55e;border:1px solid rgba(34,197,94,.45)}
.pill.sell{background:rgba(239,68,68,.14);color:#ef4444;border:1px solid rgba(239,68,68,.45)}
.pill.hold{background:rgba(245,158,11,.14);color:#f59e0b;border:1px solid rgba(245,158,11,.45)}
.pill.neutral{background:rgba(148,163,184,.14);color:#94a3b8;border:1px solid rgba(148,163,184,.4)}
.muted{opacity:.65;font-size:.82rem}
.reason{display:inline-block;margin:.15rem .3rem .15rem 0;padding:.12rem .6rem;border-radius:8px;background:rgba(148,163,184,.14);font-size:.8rem}
.news-item{padding:.6rem 0;border-bottom:1px solid rgba(148,163,184,.18)}
.news-item:last-child{border-bottom:none}
.news-item a{text-decoration:none;font-weight:600;color:inherit}
.news-item a:hover{color:#38bdf8}
</style>""", unsafe_allow_html=True)


# ---------------- helpers ----------------
def pill(text, kind):
    return f'<span class="pill {kind}">{html.escape(str(text))}</span>'


def sig_kind(sig):
    return {"BUY": "buy", "SELL": "sell"}.get(sig, "hold")


def style(fig, height):
    fig.update_layout(template="plotly_dark", height=height, paper_bgcolor="rgba(0,0,0,0)",
                      plot_bgcolor="rgba(0,0,0,0)", margin=dict(l=8, r=8, t=30, b=8),
                      hovermode="x unified", legend=dict(orientation="h", y=1.05, x=0))
    fig.update_xaxes(showgrid=False)
    fig.update_yaxes(gridcolor="rgba(148,163,184,.12)")
    return fig


def rsi_series(close, period=14):  # same formula as indicators.h
    c = close.to_numpy(float)
    out = np.full(len(c), np.nan)
    if len(c) <= period:
        return pd.Series(out, index=close.index)
    d = np.diff(c)
    gain, loss = np.where(d > 0, d, 0.0), np.where(d < 0, -d, 0.0)
    ag, al = gain[:period].mean(), loss[:period].mean()
    val = lambda g, l: 100.0 if l == 0 else 100 - 100 / (1 + g / l)
    out[period] = val(ag, al)
    for i in range(period + 1, len(c)):
        ag = (ag * (period - 1) + gain[i - 1]) / period
        al = (al * (period - 1) + loss[i - 1]) / period
        out[i] = val(ag, al)
    return pd.Series(out, index=close.index)


def macd_frame(close):
    line = close.ewm(span=12, adjust=False).mean() - close.ewm(span=26, adjust=False).mean()
    sig = line.ewm(span=9, adjust=False).mean()
    return line, sig, line - sig


def grab(pattern, text, default=None):
    m = re.search(pattern, text)
    return m.groups() if m else default


def ago(ts):
    ts = pd.to_datetime(ts, utc=True, errors="coerce")
    if pd.isna(ts):
        return ""
    mins = int((pd.Timestamp.now(tz="UTC") - ts).total_seconds() // 60)
    return f"{mins}m ago" if mins < 60 else f"{mins // 60}h ago" if mins < 1440 else f"{mins // 1440}d ago"


@st.cache_data(show_spinner=False)
def load_prices(path, mtime):
    raw = pd.read_csv(path)
    for c in ("Open", "High", "Low", "Close", "Volume"):
        if c in raw.columns:
            raw[c] = pd.to_numeric(raw[c], errors="coerce")
    raw = raw.dropna(subset=["Close"]).reset_index(drop=True)  # same rows the C++ loader keeps
    dates = pd.to_datetime(raw.iloc[:, 0], errors="coerce").ffill().bfill()
    if dates.isna().any():
        dates = pd.Series(range(len(raw)))
    out = pd.DataFrame({"Date": dates})
    for c in ("Open", "High", "Low", "Close", "Volume"):
        if c in raw.columns:
            out[c] = raw[c]
    return out


@st.cache_data(show_spinner=False)
def load_summary(path, mtime):
    # Corrections must be computed before any dashboard filters are applied.
    return with_q_values(pd.read_csv(path))


def stock_test_results(stock, csv_path):
    summary = APP_DIR / "summary.csv"
    if not summary.exists() or summary.stat().st_mtime < max(csv_path.stat().st_mtime, EXE.stat().st_mtime):
        return {}
    table = load_summary(str(summary), summary.stat().st_mtime)
    rows = table[table["stock"] == stock]
    return rows.iloc[0].to_dict() if not rows.empty else {}


@st.cache_data(show_spinner="Running the C++ engine...")
def run_engine(csv_path, mtime, exe_mtime, horizon):
    with tempfile.TemporaryDirectory() as tmp:
        p = subprocess.run([str(EXE), csv_path, str(horizon)], cwd=tmp,
                           capture_output=True, text=True, timeout=300)
        if p.returncode != 0:
            return {"error": (p.stderr or p.stdout).strip()}
        return {"stdout": p.stdout, "results": pd.read_csv(Path(tmp) / "results.csv"),
                "backtest": pd.read_csv(Path(tmp) / "backtest.csv")}


@st.cache_data(ttl=900, show_spinner=False)
def get_news(stock):
    news, err = fetch_news(stock, limit=25)
    if err:
        raise RuntimeError(err)  # errors are not cached, so the next visit retries
    return news


# ---------------- setup: data, names, sidebar ----------------
if EXE is None:
    st.error("C++ engine not found. In this folder run:  g++ -O2 -std=c++17 -pthread main.cpp -o forecast")
    st.stop()
stocks = sorted(p.stem for p in DATA_DIR.glob("*.csv"))
if not stocks:
    st.error("No data yet. Run:  python update_market_data.py")
    st.stop()
META = pd.read_csv(APP_DIR / "universe_info.csv") if (APP_DIR / "universe_info.csv").exists() else None
names = dict(zip(META["stock"], META["name"])) if META is not None else {}
if "page" not in st.session_state:
    st.session_state.page = "Stock analysis"
if st.session_state.get("stock") not in stocks:
    st.session_state.stock = stocks[0]


def open_stock(sym):  # button callback: jump to a stock's analysis page
    st.session_state.stock = sym
    st.session_state.page = "Stock analysis"


with st.sidebar:
    st.markdown("## 📈 Stock Analyzer")
    st.radio("Go to", ["Stock analysis", "Market screener"], key="page")
    st.selectbox("Stock (type to search)", stocks, key="stock",
                 format_func=lambda x: f"{x} - {names[x]}" if x in names else x)
    with st.expander("Settings"):
        horizon = st.slider("Forecast days", 1, 30, 5)
        sens = st.slider("Forecast sensitivity", 0.05, 1.0, 0.25, 0.05,
                         help="A forecast counts as an Up/Down call only if the expected move is at least this many "
                              "typical daily moves (daily volatility). Lower = more calls, but noisier.")
        allow_unproven = st.checkbox("Count forecasts even if the model is unproven", value=False,
                                     help="By default a forecast only influences the Outlook if the model beat "
                                          "'tomorrow = today' and called direction better than chance on this stock.")
    st.caption("Educational project, not financial advice. Data: Yahoo Finance (unofficial).")


# ---------------- news column ----------------
def news_panel(stock):
    with st.container(border=True):
        h1, h2 = st.columns([4, 1])
        h1.markdown("#### News & sentiment")
        if h2.button("↻", key="refresh_news", help="Refresh headlines"):
            get_news.clear()
        try:
            with st.spinner("Loading headlines..."):
                news = get_news(stock)
        except Exception as e:
            st.warning(f"Couldn't load news right now: {str(e)[:90]}")
            return
        news = news[pd.to_datetime(news["published"], utc=True, errors="coerce")
                    >= pd.Timestamp.now(tz="UTC") - pd.Timedelta(days=30)]  # last 30 days only
        if news.empty:
            st.info("No headlines found in the last 30 days.")
            return
        sm = calculate_sentiment_summary(news)
        kind = {"Positive": "buy", "Negative": "sell"}.get(sm["overall"], "neutral")
        st.markdown(pill(sm["overall"], kind) + f' <span class="muted">avg score {sm["average_score"]:+.2f}'
                    f' · {sm["total"]} headlines</span>', unsafe_allow_html=True)
        st.markdown(f'<span class="muted">🟢 {sm["positive"]} positive · ⚪ {sm["neutral"]} neutral · '
                    f'🔴 {sm["negative"]} negative</span>', unsafe_allow_html=True)

        def card(r):
            dot = {"Positive": "🟢", "Negative": "🔴"}.get(r["sentiment"], "⚪")
            link = html.escape(str(r["link"]), quote=True)
            return (f'<div class="news-item">{dot} <a href="{link}" target="_blank">{html.escape(str(r["title"]))}</a>'
                    f'<div class="muted">{html.escape(str(r["source"]))} · {ago(r["published"])} · '
                    f'score {float(r["sentiment_score"]):+.2f}</div></div>')

        items = news.sort_values("published", ascending=False)
        st.markdown("".join(card(r) for _, r in items.head(8).iterrows()), unsafe_allow_html=True)
        if len(items) > 8:
            with st.expander(f"Show {len(items) - 8} more"):
                st.markdown("".join(card(r) for _, r in items.iloc[8:].iterrows()), unsafe_allow_html=True)
        st.caption("Sentiment is a general-purpose text score on headlines (VADER). It adds context; "
                   "it is not a price prediction.")


# ---------------- page 1: one stock ----------------
def stock_page(stock, horizon):
    csv = DATA_DIR / f"{stock}.csv"
    mtime = csv.stat().st_mtime
    df = load_prices(str(csv), mtime)
    eng = run_engine(str(csv.resolve()), mtime, EXE.stat().st_mtime, horizon)
    if "error" in eng:
        st.error(eng["error"])
        return
    out, res, bt = eng["stdout"], eng["results"], eng["backtest"]
    sig = grab(r"Signal: (BUY|SELL|HOLD)\s+\((.*)\)", out, ("HOLD", ""))
    score = int(grab(r"Signal score: ([+\-]?\d+)", out, ("0",))[0])
    fmodel = grab(r"Forecast model: (\S+) \(skill vs naive: ([\-\d.]+)%\)", out, ("?", "0"))
    skill = float(fmodel[1])
    upbase = float(grab(r"Always-up baseline: ([\d.]+)%", out, ("0",))[0])
    dirs = re.findall(r"^\s+(\S+): ([\d.]+)% \(z=([+\-\d.]+), n=(\d+)\)", out, re.M)
    strat = float(grab(r"Strategy final value\s*:\s*[\d.\-]+\s+\(([\-\d.]+)%\)", out, ("0",))[0])
    bh = float(grab(r"Buy & hold return\s*:\s*([\-\d.]+)%", out, ("0",))[0])
    mdd = grab(r"Max drawdown\s*:\s*([\d.]+)%", out, ("0",))[0]
    close, x = df["Close"], df["Date"]
    rsi = rsi_series(close)
    fc, test = res[res["actual"].isna()], res[res["actual"].notna()]
    has_dates = pd.api.types.is_datetime64_any_dtype(x)

    # ----- header + key numbers -----
    info = META[META.stock == stock].iloc[0] if META is not None and (META.stock == stock).any() else None
    st.markdown(f"# {stock}")
    bits = [names.get(stock, "")] + ([info["exchange"]] if info is not None else []) + \
           ([f"data through {x.iloc[-1]:%d %b %Y}"] if has_dates else [])
    st.caption(" · ".join(b for b in bits if b))
    day = close.iloc[-1] / close.iloc[-2] - 1 if len(close) > 1 else 0
    chg = fc["predicted"].iloc[0] / close.iloc[-1] - 1
    rsi_now = float(rsi.iloc[-1])
    act = next((d for d in dirs if d[0] == "Selected"), None)
    vol = float(close.pct_change().tail(60).std() * 100)
    tests = stock_test_results(stock, csv)
    ol = outlook(sig[0], chg * 100, vol, skill, float(act[2]) if act else 0.0,
                 float(act[1]) if act else 0.0, upbase, sens, allow_unproven,
                 error_q=tests.get("dm_q"), direction_q=tests.get("dir_q"))
    with st.container(border=True):
        c = st.columns(5)
        c[0].metric("Last price", f"{close.iloc[-1]:,.2f}", f"{day * 100:+.2f}% today")
        c[1].metric("Signal", sig[0], f"score {score:+d}", delta_color="off")
        c[2].metric("RSI (14)", f"{rsi_now:.0f}",
                    "overbought" if rsi_now > 70 else "oversold" if rsi_now < 30 else "neutral", delta_color="off")
        c[3].metric("Next-day forecast", f"{fc['predicted'].iloc[0]:,.2f}", f"{chg * 100:+.2f}% vs today")
        c[4].metric("Backtest vs buy & hold", f"{strat:+.1f}%", f"{strat - bh:+.1f} pts", help="Last 20% of the data, orders fill at the next day's open, 0.1% fee per trade")

    left, right = st.columns([2.4, 1], gap="large")

    # ----- right column: signal, stats, news -----
    with right:
        with st.container(border=True):
            st.markdown("#### Outlook")
            st.markdown(pill(ol[0], ol[1]) + f' <span class="muted">{ol[5]}</span>', unsafe_allow_html=True)
            arrow = {"Up": "↑ Up", "Down": "↓ Down", "Flat": "→ Flat"}[ol[2]]
            st.markdown(f'<span class="muted">Technical signal: <b>{sig[0]}</b> (score {score:+d}) · '
                        f'Forecast: <b>{arrow}</b> {chg * 100:+.2f}% = {abs(ol[4]):.2f}× a typical daily move · '
                        f'model {"tested" if ol[3] else "unproven"}</span>', unsafe_allow_html=True)
            g = go.Figure(go.Indicator(mode="gauge", value=score, gauge={
                "axis": {"range": [-4, 4], "tickvals": [-4, -2, 0, 2, 4]}, "bar": {"color": "#e6edf7", "thickness": 0.25},
                "steps": [{"range": [-4, -2], "color": "rgba(239,68,68,.35)"},
                          {"range": [-2, 2], "color": "rgba(245,158,11,.22)"},
                          {"range": [2, 4], "color": "rgba(34,197,94,.35)"}]}))
            g.update_layout(height=140, margin=dict(l=20, r=20, t=10, b=0), paper_bgcolor="rgba(0,0,0,0)", font_color="#e6edf7")
            st.plotly_chart(g, width="stretch", config={"displayModeBar": False})
            st.markdown("".join(f'<span class="reason">{html.escape(r.strip())}</span>'
                                for r in sig[1].split(";") if r.strip()), unsafe_allow_html=True)
            st.caption("Score gauge = technical signal (RSI + MACD + trend). The forecast only changes the outlook when "
                       "it is a meaningful move from a model that has some track record. Not advice.")
        with st.container(border=True):
            st.markdown("#### Key stats")
            yr = df.tail(252)
            stats = {"52-week high": f"{(yr['High'] if 'High' in yr else yr['Close']).max():,.2f}",
                     "52-week low": f"{(yr['Low'] if 'Low' in yr else yr['Close']).min():,.2f}"}
            if info is not None:
                stats["Avg daily turnover"] = f"₹{info['avg_turnover_cr']:,.1f} crore"
            stats["Forecast model"] = fmodel[0]
            stats["Skill vs naive (out of sample)"] = f"{skill:+.2f}%"
            dm = grab(r"Forecast error lower than naive: z=([+\-\d.]+), p=([\d.]+)", out)
            dp = grab(r"Direction better than the best constant guess: p=([\d.]+)", out)
            if dm:
                stats["Forecast vs naive, p-value"] = dm[1]
            if dp:
                stats["Direction vs best guess, p-value"] = dp[0]
            act = next((d for d in dirs if d[0] == "Selected"), None)
            if act:
                stats["Up/down accuracy"] = f"{float(act[1]):.1f}% (z {act[2]})"
            st.table(pd.DataFrame({"": stats}))
        news_panel(stock)

    # ----- left column: charts -----
    with left:
        with st.container(border=True):
            st.markdown("#### Price & indicators")
            o1, o2 = st.columns(2)
            window = o1.radio("Range", ["3M", "6M", "1Y", "All"], index=2, horizontal=True)
            ctype = o2.radio("Chart", ["Candles", "Line"], horizontal=True)
            lo = max(0, len(df) - {"3M": 63, "6M": 126, "1Y": 252, "All": len(df)}[window])
            have_vol = "Volume" in df and df["Volume"].notna().any()
            ohlc = all(c in df for c in ("Open", "High", "Low"))
            rows = ["price"] + (["vol"] if have_vol else []) + ["rsi", "macd"]
            hts = {"price": 0.5, "vol": 0.12, "rsi": 0.16, "macd": 0.22}
            R = {r: i + 1 for i, r in enumerate(rows)}
            fig = make_subplots(rows=len(rows), cols=1, shared_xaxes=True, vertical_spacing=0.02,
                                row_heights=[hts[r] for r in rows])
            xs = x[lo:]
            if ctype == "Candles" and ohlc:
                fig.add_trace(go.Candlestick(x=xs, open=df["Open"][lo:], high=df["High"][lo:], low=df["Low"][lo:],
                                             close=close[lo:], name="Price", showlegend=False,
                                             increasing_line_color=UP, decreasing_line_color=DOWN), R["price"], 1)
            else:
                fig.add_trace(go.Scatter(x=xs, y=close[lo:], name="Close", line=dict(color=ACCENT, width=2)), R["price"], 1)
            for w, colr in ((20, AMBER), (50, VIOLET), (200, "#e5e7eb")):
                if len(df) > w:
                    fig.add_trace(go.Scatter(x=xs, y=close.rolling(w).mean()[lo:], name=f"SMA{w}",
                                             line=dict(width=1.2, color=colr)), R["price"], 1)
            if have_vol:
                vcol = np.where(close.diff().fillna(0) >= 0, UP, DOWN)[lo:]
                fig.add_trace(go.Bar(x=xs, y=df["Volume"][lo:], marker_color=vcol, name="Volume", showlegend=False,
                                     opacity=0.6), R["vol"], 1)
            fig.add_trace(go.Scatter(x=xs, y=rsi[lo:], name="RSI", line=dict(color=ACCENT), showlegend=False), R["rsi"], 1)
            for lvl in (30, 70):
                fig.add_hline(y=lvl, line_dash="dot", line_color="gray", row=R["rsi"], col=1)
            line, msig, hist = macd_frame(close)
            fig.add_trace(go.Bar(x=xs, y=hist[lo:], marker_color=np.where(hist >= 0, UP, DOWN)[lo:], name="MACD hist",
                                 showlegend=False, opacity=0.6), R["macd"], 1)
            fig.add_trace(go.Scatter(x=xs, y=line[lo:], name="MACD", line=dict(color=ACCENT, width=1.4)), R["macd"], 1)
            fig.add_trace(go.Scatter(x=xs, y=msig[lo:], name="MACD signal", line=dict(color=AMBER, width=1.4)), R["macd"], 1)
            for r_, t_ in (("price", "Price"), ("rsi", "RSI"), ("macd", "MACD")):
                fig.update_yaxes(title_text=t_, row=R[r_], col=1)
            if has_dates:
                fig.update_xaxes(rangebreaks=[dict(bounds=["sat", "mon"])])
            fig.update_layout(xaxis_rangeslider_visible=False)
            st.plotly_chart(style(fig, 760 if have_vol else 680), width="stretch")

        with st.container(border=True):
            st.markdown("#### Forecast")
            test_x = [x.iloc[i] for i in test["index"]]
            fc_x = list(pd.bdate_range(x.iloc[-1] + pd.Timedelta(days=1), periods=len(fc),
                                       freq="C", holidays=nse_holidays())) if has_dates else list(fc["index"])
            sd = float(np.sqrt(((test["actual"] - test["predicted"]) ** 2).mean())) if len(test) else float(close.iloc[-1] * vol / 100)
            f = go.Figure()
            f.add_trace(go.Scatter(x=x[max(0, len(df) - 250):], y=close[max(0, len(df) - 250):], name="Actual price",
                                   line=dict(color="gray", width=1)))
            if len(test):
                f.add_trace(go.Scatter(x=test_x, y=test["predicted"], name="Rolling selection (out of sample)", line=dict(color=ACCENT)))
            f.add_trace(go.Scatter(x=([test_x[-1]] + fc_x) if len(test) else fc_x,
                                   y=([float(test["predicted"].iloc[-1])] if len(test) else []) + list(fc["predicted"]),
                                   name="Forecast", line=dict(dash="dash", color=AMBER, width=2.5)))
            f.add_trace(go.Scatter(x=fc_x + fc_x[::-1], y=list(fc["predicted"] + sd) + list(fc["predicted"] - sd)[::-1],
                                   fill="toself", fillcolor="rgba(245,158,11,0.15)", line=dict(width=0),
                                   name="±1 std-dev range", hoverinfo="skip"))
            st.plotly_chart(style(f, 420), width="stretch")
            if skill <= 0:
                st.warning(f"Honest read: out of sample, the model chosen by rolling validation did not beat the simple guess "
                           f"“tomorrow = today” on this stock (skill {skill:+.2f}%). Treat the forecast line as an illustration, not a prediction.")
            else:
                st.info(f"**{fmodel[0]}** had {skill:.2f}% lower error than “tomorrow = today” on the test period. "
                        "Small edges like this are often luck; see the reliability section below.")
            with st.expander("Forecast numbers"):
                st.dataframe(pd.DataFrame({"Date": fc_x, "Forecast": fc["predicted"].round(2).values,
                                           "Low": (fc["predicted"] - sd).round(2).values,
                                           "High": (fc["predicted"] + sd).round(2).values}),
                             width="stretch", hide_index=True)

        with st.container(border=True):
            st.markdown("#### Backtest: signal strategy vs buy & hold")
            bx = [x.iloc[i] for i in bt["index"]]
            b = go.Figure()
            b.add_trace(go.Scatter(x=bx, y=bt["strategy_equity"], name="Signal strategy", line=dict(color=ACCENT, width=2.5)))
            b.add_trace(go.Scatter(x=bx, y=bt["buyhold_equity"], name="Buy & hold", line=dict(color="gray", width=1.5)))
            b.update_yaxes(title_text="Portfolio value (start 10,000)")
            st.plotly_chart(style(b, 340), width="stretch")
            st.caption(f"Strategy {strat:+.2f}% vs buy & hold {bh:+.2f}%, max drawdown {mdd}%. Rule: buy when the score "
                       "reaches +2 or more, sell at −2 or less. Orders fill at the next day's open with a 0.1% fee per trade, over the last 20% of the data.")

        with st.expander("How reliable are the predictions? (model comparison)"):
            rows_ = re.findall(r"^(\S+)\s+(-?[\d.]+)\s+(-?[\d.]+)\s+(-?[\d.]+)\s*$", out, re.M)
            mt = pd.DataFrame(rows_, columns=["Model", "MAE", "RMSE", "MAPE %"]).astype(
                {"MAE": float, "RMSE": float, "MAPE %": float})
            fr = px.bar(mt, x="Model", y="RMSE", title="Test error by model (lower is better)")
            if (mt.Model == "Naive").any():
                fr.add_hline(y=float(mt.loc[mt.Model == "Naive", "RMSE"].iloc[0]), line_dash="dot", annotation_text="naive baseline")
            st.plotly_chart(style(fr, 320), width="stretch")
            if dirs:
                dd = pd.DataFrame(dirs, columns=["Model", "Accuracy %", "z", "n"]).astype(
                    {"Accuracy %": float, "z": float, "n": int})
                fd = px.bar(dd, x="Model", y="Accuracy %", title="Up/down accuracy on test days (50% = coin flip)")
                fd.add_hline(y=50, line_dash="dot", annotation_text="coin flip")
                fd.add_hline(y=upbase, line_dash="dash", line_color=AMBER, annotation_text="always-up baseline")
                if upbase > 0:  # 0 means the engine printed no baseline
                    fd.add_hline(y=100 - upbase, line_dash="dash", line_color="tomato",
                                 annotation_text="always-down baseline", annotation_position="top left")
                fd.update_yaxes(range=[30, 70])
                st.plotly_chart(style(fd, 320), width="stretch")
                st.dataframe(dd, width="stretch", hide_index=True)
                st.caption("z above about 1.96 = better than chance at 95%. Testing many models and stocks always "
                           "produces some lucky hits.")
        with st.expander("Raw engine output"):
            st.code(out)


# ---------------- page 2: all stocks ----------------
def screener_page(horizon):
    st.markdown("# Market screener")
    st.caption("Every stock in your data folder, analysed by the C++ engine. Filter, sort, then open any stock.")
    summary_path = APP_DIR / "summary.csv"
    a, b = st.columns([3, 1])
    if summary_path.exists():
        a.caption(f"Last analysed: {pd.Timestamp(summary_path.stat().st_mtime, unit='s'):%d %b %Y, %H:%M}")
    if b.button("Re-run analysis on all stocks", type="primary", width="stretch"):
        with st.spinner("Analysing every stock..."):
            subprocess.run([str(EXE), str(DATA_DIR), str(horizon)], cwd=APP_DIR,
                           capture_output=True, text=True, timeout=7200)
    if not summary_path.exists():
        st.info("Click “Re-run analysis on all stocks” to create the table.")
        return
    s = load_summary(str(summary_path), summary_path.stat().st_mtime)
    s["edge_vs_buyhold"] = s["strategy_return_pct"] - s["buyhold_return_pct"]
    if META is not None:
        s = s.merge(META, on="stock", how="left")
    with st.container(border=True):
        has_ol = {"daily_vol_pct", "skill_vs_naive_pct", "direction_z"} <= set(s.columns)
        if has_ol:
            res_ = [outlook(r.signal, r.expected_change_pct, r.daily_vol_pct, r.skill_vs_naive_pct, r.direction_z,
                            r.direction_acc_pct, r.always_up_pct, sens, allow_unproven,
                            error_q=getattr(r, "dm_q", None), direction_q=getattr(r, "dir_q", None)) for r in s.itertuples()]
            s["outlook"] = [x[0] for x in res_]
            s["forecast_call"] = [x[2] for x in res_]
            s["forecast_tested"] = ["yes" if x[3] else "no" for x in res_]
        f0, f1, f2, f3, f4 = st.columns([2, 2, 2, 2, 2])
        outs = f0.multiselect("Outlook", ["Bullish", "Leaning bullish", "Neutral", "Leaning bearish", "Bearish", "Conflict"],
                              default=["Bullish", "Leaning bullish", "Neutral", "Leaning bearish", "Bearish", "Conflict"]) \
            if has_ol else None
        sigs = f1.multiselect("Technical signal", ["BUY", "HOLD", "SELL"], default=["BUY", "HOLD", "SELL"])
        q = f2.text_input("Search name or symbol")
        min_turn = f3.slider("Min daily turnover (₹ crore)", 0.0, 50.0, 1.0, 0.5,
                             help="Hides thinly traded stocks, whose prices are unreliable to analyse") if META is not None else 0.0
        hide_stale = f4.checkbox("Hide stocks with no data in 10 days", value=True) if META is not None else False
    keep = s["signal"].isin(sigs)
    if outs is not None:
        keep &= s["outlook"].isin(outs)
    if META is not None:
        keep &= s["avg_turnover_cr"].fillna(0) >= min_turn
        if hide_stale:
            recent = pd.Timestamp.today().normalize() - pd.Timedelta(days=10)
            keep &= pd.to_datetime(s["last_date"], errors="coerce").fillna(pd.Timestamp("1970-01-01")) >= recent
    if q:
        keep &= s["stock"].str.contains(q, case=False) | (s["name"].fillna("").str.contains(q, case=False) if "name" in s else False)
    v = s[keep]
    with st.container(border=True):
        m = st.columns(5)
        m[0].metric("Stocks shown", len(v))
        m[1].metric("BUY / SELL", f"{(v.signal == 'BUY').sum()} / {(v.signal == 'SELL').sum()}")
        m[2].metric("Strategy beat buy & hold", f"{(v.edge_vs_buyhold > 0).sum()}")
        if "skill_vs_naive_pct" in v:
            ok_ = v.dropna(subset=["dm_p", "dir_p"]) if {"dm_p", "dir_p"} <= set(v.columns) else pd.DataFrame({"dm_p": [], "dir_p": [], "dm_q": [], "dir_q": []})
            qd, qr = ok_["dm_q"], ok_["dir_q"]
            m[3].metric("Forecast beats naive (p<0.05)", f"{int((ok_['dm_p'] < 0.05).sum()) if len(ok_) else 0}",
                        f"{int((qd < 0.05).sum()) if len(ok_) else 0} survive correction", delta_color="off")
            m[4].metric("Direction beats best guess (p<0.05)", f"{int((ok_['dir_p'] < 0.05).sum()) if len(ok_) else 0}",
                        f"{int((qr < 0.05).sum()) if len(ok_) else 0} survive correction", delta_color="off")
        st.caption("Out-of-sample tests: the model is chosen on earlier days and judged on later ones. Testing thousands of "
                   "stocks needs a false-discovery correction (Benjamini-Hochberg), shown as 'survive correction'. "
                   "With only about 320 test days per stock, these tests can miss real but small effects.")
    if v.empty:
        st.info("No stocks match these filters.")
        return
    cols = [c for c in ["stock", "name", "outlook", "signal", "signal_score", "forecast_call", "rsi", "last_price", "next_day_forecast",
                        "expected_change_pct", "strategy_return_pct", "buyhold_return_pct", "edge_vs_buyhold",
                        "skill_vs_naive_pct", "direction_acc_pct", "avg_turnover_cr"] if c in v.columns]
    v = v.sort_values(["signal_score", "edge_vs_buyhold"] if "signal_score" in v else "edge_vs_buyhold", ascending=False)
    cfg = {"signal_score": st.column_config.NumberColumn("Score", format="%+d", help="−4 bearish … +4 bullish"),
           "rsi": st.column_config.NumberColumn("RSI", format="%.0f"),
           "avg_turnover_cr": st.column_config.NumberColumn("Turnover ₹cr", format="%.1f")}
    st.dataframe(v[cols], width="stretch", hide_index=True, height=420,
                 column_config={k: c for k, c in cfg.items() if k in cols})
    st.caption("Outlook combines the technical signal with the forecast, but only counts the forecast when the expected "
               "move is meaningful and the model has a track record (change this in the sidebar settings).")
    o1, o2, o3 = st.columns([3, 1, 1])
    pick = o1.selectbox("Open a stock", list(v["stock"]), label_visibility="collapsed",
                        format_func=lambda x: f"{x} - {names[x]}" if x in names else x)
    o2.button("Open analysis →", on_click=open_stock, args=(pick,), type="primary", width="stretch")
    o3.download_button("Download table (CSV)", v.to_csv(index=False), "screener.csv", width="stretch")
    sc = px.scatter(v, x="buyhold_return_pct", y="strategy_return_pct", color="signal", hover_name="stock",
                    color_discrete_map={"BUY": UP, "SELL": DOWN, "HOLD": AMBER},
                    title="Strategy vs buy & hold (points above the line = strategy won)")
    lo_, hi_ = float(v[["buyhold_return_pct", "strategy_return_pct"]].min().min()), float(v[["buyhold_return_pct", "strategy_return_pct"]].max().max())
    sc.add_shape(type="line", x0=lo_, y0=lo_, x1=hi_, y1=hi_, line=dict(dash="dot", color="gray"))
    with st.container(border=True):
        st.plotly_chart(style(sc, 420), width="stretch")


if st.session_state.page == "Stock analysis":
    stock_page(st.session_state.stock, horizon)
else:
    screener_page(horizon)
