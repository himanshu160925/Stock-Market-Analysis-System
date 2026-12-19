// Unit tests for the C++ indicator and backtest code.
// Build and run (from the project folder):
//   g++ -std=c++17 tests/test_indicators.cpp -o test_indicators && ./test_indicators
#include <cmath>
#include <iostream>
#include <string>
#include <vector>

#include "../backtest.h"
#include "../indicators.h"

static int failures = 0;
#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) { std::cout << "FAIL line " << __LINE__ << ": " #cond "\n"; failures++; } \
    } while (0)

int main() {
    std::vector<double> rising, falling, flat(300, 100.0);
    for (int i = 1; i <= 100; i++) { rising.push_back(i); falling.push_back(101 - i); }

    // RSI: only gains -> 100, only losses -> 0
    CHECK(std::fabs(ind::rsi(rising) - 100.0) < 1e-9);
    CHECK(std::fabs(ind::rsi(falling) - 0.0) < 1e-9);
    CHECK(ind::rsi(std::vector<double>(5, 1.0)) == -1);  // not enough data

    // EMA of a constant is that constant; MACD of a constant is zero
    for (double v : ind::emaSeries(std::vector<double>(50, 50.0), 12)) CHECK(std::fabs(v - 50.0) < 1e-9);
    ind::Macd m = ind::macd(std::vector<double>(60, 42.0));
    CHECK(std::fabs(m.macd) < 1e-9 && std::fabs(m.signal) < 1e-9 && std::fabs(m.hist) < 1e-9);

    // Simple moving average
    CHECK(std::fabs(ind::smaLast({1, 2, 3, 4}, 2) - 3.5) < 1e-9);
    CHECK(ind::smaLast({1, 2}, 5) == -1);

    // Score: the trend term appears in an uptrend, and is switched off by useTrend = false
    std::vector<double> up;
    for (int i = 0; i < 260; i++) up.push_back(100 + 0.5 * i + 3 * std::sin(i / 4.0));
    std::string why;
    ind::score(up, ind::rsi(up), ind::macd(up), why);
    CHECK(why.find("uptrend") != std::string::npos);
    ind::useTrend = false;
    ind::score(up, ind::rsi(up), ind::macd(up), why);
    CHECK(why.find("uptrend") == std::string::npos && why.find("trend mixed") == std::string::npos);
    ind::useTrend = true;

    // Labels
    CHECK(ind::label(2) == "BUY" && ind::label(-2) == "SELL" && ind::label(1) == "HOLD" && ind::label(-1) == "HOLD");

    // Backtest on a flat market: no trades, no change
    bt::Result r = bt::run(flat, 100, 10000.0, 0.001, "");
    CHECK(r.trades == 0);
    CHECK(std::fabs(r.finalValue - 10000.0) < 1e-6);
    CHECK(std::fabs(r.returnPct) < 1e-9);

    if (failures == 0) std::cout << "All tests passed\n";
    return failures == 0 ? 0 : 1;
}
