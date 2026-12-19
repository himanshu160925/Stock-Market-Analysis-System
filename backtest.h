#pragma once
// Simple long-only backtest of the RSI + MACD signal strategy.
// Rules: BUY -> go all-in (if in cash), SELL -> exit to cash, HOLD -> do nothing.
// The signal on day i uses only prices up to day i, and trades happen at day i's close.
#include <algorithm>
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
    int trades = 0, wins = 0;
};

inline Result run(const std::vector<double>& prices, int start,
                  double startCash = 10000.0, double feeRate = 0.001,
                  const std::string& csvPath = "backtest.csv") {
    Result r;
    r.startCash = startCash;
    double cash = startCash, shares = 0, entryValue = 0;
    double peak = startCash, maxDD = 0;
    int n = prices.size();

    std::ofstream out;
    if (!csvPath.empty()) {
        out.open(csvPath);
        out << "index,price,strategy_equity,buyhold_equity\n";
    }
    double bhShares = startCash * (1 - feeRate) / prices[start];

    for (int i = start; i < n; i++) {
        std::vector<double> hist(prices.begin(), prices.begin() + i + 1);
        double rsiVal = ind::rsi(hist);
        ind::Macd m = ind::macd(hist);
        std::string reason;
        std::string sig = ind::label(ind::score(hist, rsiVal, m, reason));

        if (sig == "BUY" && shares == 0) {
            entryValue = cash;
            shares = cash * (1 - feeRate) / prices[i];
            cash = 0;
        } else if (sig == "SELL" && shares > 0) {
            cash = shares * prices[i] * (1 - feeRate);
            shares = 0;
            r.trades++;
            if (cash > entryValue) r.wins++;
        }

        double equity = cash + shares * prices[i];
        peak = std::max(peak, equity);
        maxDD = std::max(maxDD, (peak - equity) / peak);
        if (out.is_open())
            out << i << "," << prices[i] << "," << equity << "," << bhShares * prices[i] << "\n";
    }

    r.finalValue = cash + shares * prices[n - 1];
    r.returnPct = 100.0 * (r.finalValue - startCash) / startCash;
    r.buyHoldPct = 100.0 * (bhShares * prices[n - 1] - startCash) / startCash;
    r.maxDrawdownPct = 100.0 * maxDD;
    return r;
}

inline void print(const Result& r) {
    std::cout << std::fixed << std::setprecision(2);
    std::cout << "\nBacktest (start cash " << r.startCash << ", 0.1% fee per trade):\n";
    std::cout << "  Strategy final value : " << r.finalValue << "  (" << r.returnPct << "%)\n";
    std::cout << "  Buy & hold return    : " << r.buyHoldPct << "%\n";
    std::cout << "  Completed trades     : " << r.trades;
    if (r.trades > 0) std::cout << "  (win rate " << 100.0 * r.wins / r.trades << "%)";
    std::cout << "\n  Max drawdown         : " << r.maxDrawdownPct << "%\n";
    std::cout << (r.returnPct > r.buyHoldPct ? "  Strategy beat buy & hold in this period.\n"
                                             : "  Strategy did NOT beat buy & hold in this period.\n");
    std::cout << "  Saved backtest.csv (equity curves)\n";
}

}  // namespace bt
