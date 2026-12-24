# Stock Analyzer: NSE trend analysis, forecasting and backtesting

A full-stack analysis tool for Indian stocks. A **C++ engine** compares forecasting models, generates technical signals and backtests a strategy across NSE stocks. A **Python pipeline** keeps the price data up to date, and a **Streamlit dashboard** presents the results with interactive charts and news sentiment.

> Educational project. Nothing here is financial advice. Prices come from Yahoo Finance (unofficial data).

## Highlights

- Analyses **2,387 stocks in about 1.3 s** on 12 threads.
- Cut CSV parsing and validation time from **5.42 s to 0.57 s** by replacing `strtod` with `std::from_chars`, with identical output.
- Tests forecasts out of sample with a false-discovery correction. **No stock survived it**, and the project says so.

<!-- Add screenshots here: dashboard stock page, screener page -->
<!-- ![Stock page](docs/stock-page.png) -->
<!-- ![Screener](docs/screener.png) -->

## What it does

- **Data pipeline** (`update_market_data.py`): downloads about 2,400 NSE stocks in batches, then updates only the new days. Writes are safe (temp file, then replace), runs can be resumed, and failures are logged. Optional BSE-only stocks are supported and de-duplicated by ISIN.
- **C++ engine** (`main.cpp`, `indicators.h`, `backtest.h`, `stats.h`, `price_loader.h`):
  - 9 forecasting models: Naive, SMA(5), SMA(20), EMA, linear regression, Holt, damped Holt, drift and an AR(5) model on returns.
  - Out-of-sample evaluation (see "Method"): walk-forward predictions, a model chosen on earlier days and judged on later ones, skill versus the naive "tomorrow = today" baseline, significance tests, and a false-discovery correction across all stocks.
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

Needs Python and a g++ with C++17 and floating-point `std::from_chars` (GCC 11 or newer).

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
g++ -std=c++17 tests/test_price_loader.cpp -o test_price_loader; .\test_price_loader
g++ -std=c++17 tests/test_sharpe_and_jumps.cpp -o test_sharpe; .\test_sharpe
g++ -std=c++17 tests/test_backtest_timing.cpp -o test_timing; .\test_timing
.venv\Scripts\python.exe -m pip install -r requirements-dev.txt
.venv\Scripts\python.exe -m pytest tests -q
```

`compare_rules.py` compares the classic RSI+MACD rule with the trend-filtered rule across all stocks. `cost_sensitivity.py` reruns the backtest at several fee and slippage levels. `simulate_test_size.py` and `simulate_power.py` check the statistical tests themselves (false-alarm rate and detection power).

## Method

1. **Walk-forward predictions.** For every day, each model only sees earlier prices (no look-ahead bias).
2. **Rolling model selection.** The most recent days (up to 320) are split into blocks of 80 days. Before each block, the best non-naive model is chosen on the 100 days *before* it, then judged only on the block. The model is never scored on the data it was picked on. (An earlier version did exactly that, which inflated the results; it was fixed.)
3. **One test per stock.** The selected model's squared error is compared with the naive baseline (a Diebold-Mariano style test with a Newey-West standard error, because squared errors cluster in time), and its up/down calls are tested against the best constant guess (always up or always down).
4. **False-discovery correction.** With thousands of stocks, some pass by chance. The Benjamini-Hochberg procedure turns p-values into q-values; a stock only counts if q < 0.05. The C++ implementation is checked against `statsmodels`.
5. **Power check.** `simulate_power.py` plants known patterns in simulated stocks and counts how many the test finds.
6. **Realistic order timing.** The signal is computed after a day's close, and the order fills at the *next* day's open, with a fee (default 0.1%) and optional slippage (`--fee=`, `--slip=`). Buy and hold enters at the same open and pays the same entry cost.
7. **Indicator edge cases.** A completely flat price series gives RSI = 50 (neutral), not 100.

## Findings

From a run on 24 December 2026, after re-downloading all price history (no liquidity filter):

| Measure | All stocks | Without flagged stocks |
|---|---|---|
| Stocks analysed | 2,387 (60 files skipped) | 2,334 (60 files skipped) |
| Stocks with enough history for the out-of-sample test | 2,024 | 1,983 |
| Selected model had lower error than naive | 143 | 136 |
| Forecast significantly better than naive (p < 0.05) | 5, and 0 after correction | 5, and 0 after correction |
| Direction significantly better than a constant guess (p < 0.05) | 19, and 0 after correction | 18, and 0 after correction |
| Strategy beat buy and hold on return | 1,187 (50%) | 1,157 (50%) |
| Average Sharpe ratio, strategy vs buy and hold | -0.61 vs -0.34 | -0.61 vs -0.33 |

At a 5% threshold, about 100 stocks could pass by luck alone. The tests found no reliable forecasting edge, and on average the strategy had a worse risk-adjusted result than buy and hold.

**Data quality check.** Some stocks have daily moves above 40%, which can be unadjusted splits, bad data or real moves. The second column leaves out the 53 stocks listed by `list_jumps.py`. The conclusion does not change.

## What a null result can and cannot tell you

On simulated data with 450 pure-noise stocks, the test raised no false alarms for forecast accuracy and 3 for direction. Of 25 stocks with a strong planted pattern (day-to-day return autocorrelation of 0.30), it found 8 (forecast) and 14 (direction) before correction and none after correction; it found essentially none of the 25 with a weak pattern (0.15). With only about 320 out-of-sample days per stock, the test can miss real effects. So "no stock survives" does not mean "no effect".

## Performance

### CSV parsing: `strtod` to `std::from_chars`

Phase timing showed that checking and parsing the CSV files was most of the run time.

| 2,447 files, Windows, MinGW g++ 16.2, 12 threads | Before | After |
|---|---|---|
| Parsing and validation | 5.42 s | 0.57 s |
| Full run | 6.18 s | 1.32 s |

"After" is the middle value of 3 runs; "before" is a single run. `summary.csv` was identical.

Loading files concurrently was tried too and was slower on this machine (23.7 s against 6.18 s, before the parser change), so sequential loading is the default.

### AR(5): running sums

The AR model used to re-add its 250-day window for every prediction. It now keeps running sums, adding the newest day and removing the oldest. On synthetic data (600 stocks x 1,250 days, one core) analysis fell from 1.72 s to 0.14 s. On the real data with 12 threads the difference was small (0.20 s to 0.18 s).

### Earlier optimisations

| Version (synthetic data, 2,400 stocks x 740 days, one core) | Time |
|---|---|
| First version | 9.5 s |
| One-pass indicators and models | 3.9 s |
| Plus allocation-free AR model | 2.4 s |
| Plus single-read CSV parser and no string building in the backtest | 2.0 s |

## Limitations

- Yahoo Finance data is unofficial and can be delayed or wrong. Real-time or exchange-grade data needs a paid provider.
- Prices are adjusted for dividends and splits at download time. Appending new days to old history can leave small inconsistencies, hence the monthly `--full` refresh.
- The stock list is today's list, so stocks delisted earlier are missing (survivorship bias).
- The backtest ignores taxes and market impact, and only covers the most recent 20% of each stock's history. Results on thinly traded stocks are not realistic, which is why the screener hides them by default.
- The significance test is not perfect when errors are very persistent (see `simulate_test_size.py`).
- News sentiment uses a general-purpose lexicon (VADER) on headlines. It is context, not a validated predictor, and news history cannot be backtested.
