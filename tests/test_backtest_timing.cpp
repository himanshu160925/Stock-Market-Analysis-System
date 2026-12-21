#include <cmath>
#include <iostream>
#include <string>
#include <vector>
#include "../backtest.h"

// Compare the production backtest with a reference that computes each signal
// from a price prefix and fills it at the following open.
int main() {
    std::vector<double> closes, opens;
    for (int i = 0; i < 100; ++i) {
        double close = 100.0 + 8.0 * std::sin(0.23 * i) + 0.03 * i;
        closes.push_back(close);
        opens.push_back(90.0 + 0.7 * i);
    }
    const double fee = 0.002, slip = 0.001, initial = 10000.0;
    auto signal = [&](int i) {
        std::vector<double> prefix(closes.begin(), closes.begin() + i + 1);
        std::string reason;
        return ind::label(ind::score(prefix, ind::rsi(prefix), ind::macd(prefix), reason));
    };
    int firstBuy = -1;
    for (int i = 30; i < 99; ++i)
        if (signal(i) == "BUY") { firstBuy = i; break; }
    if (firstBuy < 0) { std::cerr << "Fixture has no BUY\n"; return 1; }
    for (int start : {30, firstBuy + 1}) {
        double cash = initial, shares = 0;
        int sells = 0;
        for (int i = start; i < (int)closes.size(); ++i) {
            const std::string pending = signal(i - 1);
            if (pending == "BUY" && shares == 0) {
                shares = cash * (1 - fee) / (opens[i] * (1 + slip));
                cash = 0;
            } else if (pending == "SELL" && shares > 0) {
                cash = shares * opens[i] * (1 - slip) * (1 - fee);
                shares = 0;
                ++sells;
            }
            // Check every prefix so a later trade cannot hide an earlier fill error.
            std::vector<double> closePrefix(closes.begin(), closes.begin() + i + 1);
            std::vector<double> openPrefix(opens.begin(), opens.begin() + i + 1);
            auto result = bt::run(closePrefix, openPrefix, start, initial, fee, slip, "");
            const double expected = cash + shares * closes[i];
            const double expectedHold = initial * (1 - fee) / (opens[start] * (1 + slip)) * closes[i];
            if (result.trades != sells || std::fabs(result.finalValue - expected) > 1e-7 ||
                std::fabs(result.buyHoldPct - 100 * (expectedHold - initial) / initial) > 1e-7) {
                std::cerr << "Next-open mismatch at day " << i << " from start " << start << "\n";
                return 1;
            }
        }
        if (sells == 0) { std::cerr << "Fixture has no SELL after BUY\n"; return 1; }
    }
    std::cout << "Next-open execution tests passed\n";
    return 0;
}
