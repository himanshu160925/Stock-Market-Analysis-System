# Stock Analyzer: NSE trend analysis, forecasting and backtesting

A full-stack analysis tool for Indian stocks. A **C++ engine** compares forecasting models, generates technical signals and backtests a strategy for every listed NSE stock. A **Python pipeline** keeps the price data up to date, and a **Streamlit dashboard** presents the results with interactive charts and news sentiment.

> Educational project. Nothing here is financial advice. Prices come from Yahoo Finance (unofficial data).

<!-- Add screenshots here: dashboard stock page, screener page -->
<!-- ![Stock page](docs/stock-page.png) -->
<!-- ![Screener](docs/screener.png) -->

## What it does

- **Data pipeline** (`update_market_data.py`): downloads about 2,400 NSE stocks in batches, then updates only the new days. Writes are safe (temp file, then replace), runs can be resumed, and failures are logged. Optional BSE-only stocks are supported and de-duplicated by ISIN.
- **C++ engine** (`main.cpp`, `indicators.h`, `backtest.h`):
  - 9 forecasting models: Naive, SMA(5), SMA(20), EMA, linear regression, Holt, damped Holt, drift and an AR(5) model on returns.
  - Honest, out-of-sample evaluation (see "Method" below): walk-forward predictions, a model chosen on earlier days and judged on later ones, **skill versus the naive "tomorrow = today" baseline**, significance tests, and a false-discovery correction across all stocks.
  - Technical signal score from -4 to +4 (RSI, MACD, trend), and a long-only backtest with a 0.1% fee per trade, compared with buy and hold.
- **Dashboard** (`combined_app.py`): per-stock page (candlesticks, volume, RSI, MACD, forecast with a range, backtest, model-reliability charts, news sentiment) and a market screener with filters for signal, outlook and liquidity.

## Architecture

```
Yahoo Finance --> update_market_data.py --> data/*.csv --> forecast (C++) --> summary.csv
                       (daily, batched)                         |                  |
                                                                v                  v
                                                    combined_app.py (Streamlit dashboard)
                                                        + news_sentiment.py (Google News RSS + VADER)
```

## Quick start (Windows)

```powershell
python -m venv .venv
.venv\Scripts\python.exe -m pip install -r requirements.txt
g++ -O2 -std=c++17 -pthread main.cpp -o forecast

# 1) list of all NSE-listed stocks
Invoke-WebRequest -Uri "https://nsearchives.nseindia.com/content/equities/EQUITY_L.csv" -Headers @{"User-Agent"="Mozilla/5.0"} -OutFile EQUITY_L.csv

# 2) download prices (first run takes a while, safe to stop and restart)
.venv\Scripts\python.exe update_market_data.py

# 3) analyse every stock, then open the dashboard
.\forecast data 5
.venv\Scripts\python.exe -m streamlit run combined_app.py
```

`run_daily_update.bat` updates the data and re-runs the analysis. Schedule it with Windows Task Scheduler after the market closes.

Options: `update_market_data.py --limit 100` (test on 100 stocks), `--full` (re-download everything, do this monthly because prices are dividend/split adjusted), `--bse list.csv` (add BSE-only stocks).

## Tests

```powershell
g++ -std=c++17 tests/test_indicators.cpp -o test_indicators; .\test_indicators
g++ -std=c++17 tests/test_stats.cpp -o test_stats; .\test_stats
.venv\Scripts\python.exe -m pip install -r requirements-dev.txt
.venv\Scripts\python.exe -m pytest tests -q
```

`compare_rules.py` compares the classic RSI+MACD rule with the trend-filtered rule across all stocks. `cost_sensitivity.py` reruns the backtest at several fee and slippage levels. `simulate_test_size.py` and `simulate_power.py` check the statistical tests themselves (false-alarm rate and detection power).

## Method (why the results can be trusted)

1. **Walk-forward predictions.** For every day, each model only sees earlier prices (no look-ahead bias).
2. **Rolling model selection.** The most recent 320 days are split into 4 blocks of 80 days. Before each block, the best non-naive model is chosen on the 100 days *before* it, then judged only on the block. The model is never scored on the data it was picked on. (An earlier version of this project did exactly that, which inflated the results; it was fixed.)
3. **One test per stock.** The selected model's squared error is compared with the naive baseline (a Diebold-Mariano style test with a Newey-West standard error, because squared errors cluster in time; `simulate_test_size.py` measures how much that matters), and its up/down calls are tested against the best constant guess (always up or always down).
4. **False-discovery correction.** With thousands of stocks, some pass by chance. The Benjamini-Hochberg procedure turns the p-values into q-values; a stock only counts if q < 0.05. The C++ implementation is checked against `statsmodels`.
5. **Power check.** `simulate_power.py` plants known patterns in simulated stocks and counts how many the test finds. See the next section.
6. **Realistic order timing.** The strategy's signal is computed after a day's close, and the order fills at the *next* day's open, with a fee (default 0.1%) and optional slippage (`--fee=`, `--slip=`). Buy and hold enters at the same open and pays the same entry cost. `cost_sensitivity.py` reruns everything at several cost levels.
7. **Indicator edge cases.** A completely flat price series gives RSI = 50 (neutral), not 100.

## What a null result can and cannot tell you

On simulated data with 450 pure-noise stocks, the test raised no false alarms for forecast accuracy and 3 for direction. Of 25 stocks with a strong planted pattern (day-to-day return autocorrelation of 0.30), it found 8 (forecast) and 14 (direction) before correction and none after correction; it found essentially none of the 25 with a weak pattern (0.15). With only about 320 out-of-sample days per stock, the test can miss real but small effects. So "no stock survives" means "no large effect", not "no effect".

## Performance

Profiling the first version showed that it recomputed every indicator and model from scratch for each test day, so the work grew with the square of the history length. The fixes: compute RSI, MACD, EMA and Holt in a single pass, stop allocating inside the AR model's inner loop, and read each CSV in one pass, and analyse stocks in parallel (`--threads=N`, default all cores). The batch run prints how much CPU time went into loading files versus analysis.

| Version | Time for 2,400 stocks x 740 days (one core) |
|---|---|
| First version | 9.5 s |
| One-pass indicators and models | 3.9 s |
| Plus allocation-free AR model | 2.4 s |
| Plus single-read CSV parser and no string building in the backtest | 2.0 s (4.8x faster) |

Every step was checked to give a byte-identical `summary.csv`, and a thread-sanitizer run found no data races. The table was measured on synthetic data on a single-core machine; `.\forecast data 5` prints the time for your own run, so add your multi-core number here.

## Findings

<!-- Fill these in from your own run (screener page, "Market screener"). -->
- Stocks analysed: _N_ (after the liquidity filter)
- Models that beat the naive baseline: _N_ stocks
- Direction calls better than chance: _N_ stocks, versus about _N_ expected by luck alone (2.5% of stocks)
- Strategy beat buy and hold on: _N_ stocks (_N_%)

In short: short-term stock prices are mostly noise, so simple models rarely beat "tomorrow = today". The dashboard says so openly instead of presenting a forecast as a prediction.

## Limitations

- Yahoo Finance data is unofficial and can be delayed or wrong. Real-time or exchange-grade data needs a paid provider.
- Prices are adjusted for dividends and splits at download time. Appending new days to old history can leave small inconsistencies, hence the monthly `--full` refresh.
- The stock list is today's list, so stocks that were delisted earlier are missing (survivorship bias).
- Backtest orders fill at the next day's open with a fee and optional slippage, but taxes and market impact are ignored, and it is only run on the most recent 20% of each stock's history. Even the corrected significance test is not perfect when errors are very persistent (see `simulate_test_size.py`). Results on thinly traded stocks are not realistic, which is why the screener hides them by default.
- News sentiment uses a general-purpose lexicon (VADER) on headlines. It is context, not a validated predictor, and news history cannot be backtested.
- With thousands of stocks and several models, some will look good by chance alone. The dashboard shows how many hits to expect from luck.
