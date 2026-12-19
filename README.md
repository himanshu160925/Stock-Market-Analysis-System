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
  - Honest evaluation: walk-forward testing on the last 20% of the data (no look-ahead), RMSE/MAE/MAPE, **skill versus the naive "tomorrow = today" baseline**, and up/down accuracy with a z-score against a coin flip.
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
g++ -O2 -std=c++17 main.cpp -o forecast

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
.venv\Scripts\python.exe -m pip install -r requirements-dev.txt
.venv\Scripts\python.exe -m pytest tests -q
```

`compare_rules.py` compares the classic RSI+MACD rule with the trend-filtered rule across all stocks.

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
- The backtest ignores slippage, taxes and market impact, and it is only run on the most recent 20% of each stock's history. Results on thinly traded stocks are not realistic, which is why the screener hides them by default.
- News sentiment uses a general-purpose lexicon (VADER) on headlines. It is context, not a validated predictor, and news history cannot be backtested.
- With thousands of stocks and several models, some will look good by chance alone. The dashboard shows how many hits to expect from luck.
