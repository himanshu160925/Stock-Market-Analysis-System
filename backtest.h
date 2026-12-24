#pragma once
// Long-only backtest of the signal strategy, with realistic order timing.
// Rules: BUY -> go all-in (if in cash), SELL -> exit to cash, HOLD -> do nothing.
// The signal is computed after day i's close from prices up to day i only. The order is then
// filled at the NEXT trading day's open (i + 1), because a signal that needs the close cannot
// be traded at that same close. Costs: a fee on every trade plus slippage against you.
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

#include "indicators.h"

namespace bt {

struct Result {
    double startCash = 0, finalValue = 0;
    double returnPct = 0, buyHoldPct = 0;
    double maxDrawdownPct = 0;
    double sharpe = 0, buyHoldSharpe = 0;  // annualised, risk-free rate taken as 0
    double feeRate = 0, slipRate = 0;
    int trades = 0, wins = 0;
};

// Annualised Sharpe ratio of a daily equity curve: average daily return divided by the sample standard
// deviation of daily returns, times sqrt(252). The first return is measured from startValue. Returns 0 for a
// flat curve (no variation, so the ratio is undefined). The risk-free rate is taken as 0.
inline double sharpeFromEquity(const std::vector<double>& equity, double startValue) {
    size_t n = equity.size();
    if (n < 3) return 0;
    std::vector<double> r(n);
    double prev = startValue, mean = 0;
    for (size_t i = 0; i < n; i++) { r[i] = equity[i] / prev - 1.0; prev = equity[i]; mean += r[i]; }
    mean /= (double)n;
    double ss = 0;
    for (double v : r) ss += (v - mean) * (v - mean);
    double sd = std::sqrt(ss / (double)(n - 1));
    return sd > 1e-12 ? mean / sd * std::sqrt(252.0) : 0.0;
}

// prices = daily closes, opens = daily opens (same length). The window starts at index `start`.
inline Result run(const std::vector<double>& prices, const std::vector<double>& opens, int start,
                  double startCash = 10000.0, double feeRate = 0.001, double slipRate = 0.0,
                  const std::string& csvPath = "backtest.csv") {
    Result r;
    r.startCash = startCash;
    r.feeRate = feeRate;
    r.slipRate = slipRate;
    int n = prices.size();

    const std::vector<double> rs = ind::rsiSeries(prices);       // indicators computed once, in one pass
    const std::vector<ind::Macd> ms = ind::macdSeries(prices);
    auto signalAfterClose = [&](int i) { return ind::label(ind::scoreAt(prices, i, rs[i], ms[i], nullptr)); };

    double cash = startCash, shares = 0, entryValue = 0;
    double peak = startCash, maxDD = 0;
    std::vector<double> eqCurve, bhCurve;  // daily portfolio values, for the Sharpe ratios
    std::ofstream out;
    if (!csvPath.empty()) {
        out.open(csvPath);
        out << "index,price,strategy_equity,buyhold_equity\n";
    }
    // buy and hold enters at the same moment the strategy could first trade: the open of day `start`
    double bhShares = startCash * (1 - feeRate) / (opens[start] * (1 + slipRate));

    // the order waiting to be filled at the next open (decided after the previous close)
    std::string pending = start >= 1 ? signalAfterClose(start - 1) : "HOLD";
    for (int i = start; i < n; i++) {
        // 1) fill yesterday's order at today's open, paying the fee and the slippage
        if (pending == "BUY" && shares == 0) {
            entryValue = cash;
            shares = cash * (1 - feeRate) / (opens[i] * (1 + slipRate));
            cash = 0;
        } else if (pending == "SELL" && shares > 0) {
            cash = shares * opens[i] * (1 - slipRate) * (1 - feeRate);
            shares = 0;
            r.trades++;
            if (cash > entryValue) r.wins++;
        }
        // 2) value the portfolio at today's close
        double equity = cash + shares * prices[i];
        peak = std::max(peak, equity);
        maxDD = std::max(maxDD, (peak - equity) / peak);
        eqCurve.push_back(equity);
        bhCurve.push_back(bhShares * prices[i]);
        if (out.is_open())
            out << i << "," << prices[i] << "," << equity << "," << bhShares * prices[i] << "\n";
        // 3) after today's close, decide tomorrow's order (nothing to do on the last day)
        pending = i + 1 < n ? signalAfterClose(i) : "HOLD";
    }

    r.finalValue = cash + shares * prices[n - 1];
    r.returnPct = 100.0 * (r.finalValue - startCash) / startCash;
    r.buyHoldPct = 100.0 * (bhShares * prices[n - 1] - startCash) / startCash;
    r.maxDrawdownPct = 100.0 * maxDD;
    r.sharpe = sharpeFromEquity(eqCurve, startCash);
    r.buyHoldSharpe = sharpeFromEquity(bhCurve, startCash);
    return r;
}

inline void print(const Result& r) {
    std::cout << std::fixed << std::setprecision(2);
    std::cout << "\nBacktest (start cash " << r.startCash << ", fee " << 100 * r.feeRate << "% + slippage "
              << 100 * r.slipRate << "% per trade, orders fill at the next day's open):\n";
    std::cout << "  Strategy final value : " << r.finalValue << "  (" << r.returnPct << "%)\n";
    std::cout << "  Buy & hold return    : " << r.buyHoldPct << "%\n";
    std::cout << "  Completed trades     : " << r.trades;
    if (r.trades > 0) std::cout << "  (win rate " << 100.0 * r.wins / r.trades << "%)";
    std::cout << "\n  Max drawdown         : " << r.maxDrawdownPct << "%\n";
    std::cout << "  Sharpe (annualised)  : strategy " << r.sharpe << ", buy & hold " << r.buyHoldSharpe << "\n";
    std::cout << (r.returnPct > r.buyHoldPct ? "  Strategy beat buy & hold in this period.\n"
                                             : "  Strategy did NOT beat buy & hold in this period.\n");
    std::cout << "  Saved backtest.csv (equity curves)\n";
}

}  // namespace bt
