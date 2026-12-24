# Patch notes

## Code and behaviour changes

1. **Backtest execution timing**
   - Signals use information through the close of day i.
   - Orders are filled at the close of day i+1.
   - Buy-and-hold uses the same first executable date and pays the same entry fee.
   - Added a deterministic regression test proving that a BUY formed at index 1 fills at index 2, not index 1.

2. **Statistical testing**
   - Added `stats.h` with Newey-West HAC inference for paired mean differences.
   - Forecast error is assessed with naive absolute error minus selected-model absolute error.
   - Directional calls are compared with a constant UP/DOWN baseline selected only on the validation window.
   - One-sided normal-approximation p-values are omitted when fewer than 30 paired observations are available.

3. **Forecast selection and reporting**
   - The model is selected on the 60%-80% validation window.
   - Performance is measured separately on the final 20% holdout.
   - Dashboard labels distinguish the validation-selected model from final holdout results.
   - The dashboard applies Benjamini-Hochberg q-value adjustment across the full saved stock universe; forecast "tested" status requires q<0.05 for both paired tests and positive holdout skill. BH q-values are a multiple-testing screen; correlations between stocks mean they are not a strict guarantee of FDR control.

4. **Forecast uncertainty**
   - Multi-day range width grows as one-day holdout RMSE multiplied by sqrt(horizon).
   - The interface and documentation explicitly state that these ranges are illustrative and are not calibrated prediction intervals.

5. **Daily automation**
   - `run_daily_update.bat` uses its own project directory instead of a hardcoded path.
   - It updates market data, rebuilds the C++ engine, runs the engine over the `data/` directory and writes a log.
   - It reports failures when Python, g++ or the engine step fails.

6. **Test structure and dependencies**
   - Moved the existing tests into `tests/`.
   - Added timing, HAC statistics and dashboard-helper regression tests.
   - Added NumPy explicitly to `requirements.txt`.
   - Made importing the updater possible without yfinance so offline parsing/merge tests can run; downloads still require yfinance.

## Verification performed

- C++ forecasting engine compiled successfully with g++ / C++17.
- C++ indicator, next-close backtest and HAC test programs compiled and passed.
- Python source files passed `py_compile`.
- Python pytest suite: 6 passed.
- Folder-mode engine integration test on three real stock CSV files produced a parseable `summary.csv` with all dashboard-required fields.
- A single-stock engine run generated `results.csv` and `backtest.csv`.

The Streamlit dashboard itself was not launched in this environment because Streamlit and the news dependencies are not installed here. Install the packages listed in `requirements.txt` in the project's virtual environment before launching it.

## Important data recovery notice

The uploaded ZIP did not have a valid central directory and its recoverable local entries ended during the alphabetically ordered stock-data section. This rebuilt package includes **1,738 intact stock CSV files**, ending around `RAMASTEEL.csv`; it does not include the subsequent symbols from the original intended universe. The incomplete trailing CSV was excluded rather than included as corrupted data. `EQUITY_L.csv` and `universe_info.csv` were not present in the recoverable project snapshot.

To rebuild the latest universe and metadata, download the current NSE equity list as described in `README.md`, then run `update_market_data.py`. The updater will create/update `data/` and `universe_info.csv` using Yahoo Finance, subject to data availability.

## Packaging

The rebuilt ZIP excludes `.git`, `.venv`, editor metadata, compiled binaries and temporary test outputs. Install dependencies from `requirements.txt` and compile the C++ engine locally.
