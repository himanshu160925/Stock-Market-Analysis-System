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

    // RSI of a completely flat series is undefined; the convention is 50 (neutral), not 100
    CHECK(std::fabs(ind::rsi(flat) - 50.0) < 1e-12);
    for (double v : ind::rsiSeries(flat, 14)) CHECK(v == -1 || std::fabs(v - 50.0) < 1e-12);

    // Backtest on a flat market: no trades, no change
    bt::Result r = bt::run(flat, flat, 100, 10000.0, 0.001, 0.0, "");
    CHECK(r.trades == 0);
    CHECK(std::fabs(r.finalValue - 10000.0) < 1e-6);
    CHECK(std::fabs(r.returnPct) < 1e-9);

    // The one-pass series must equal the per-prefix functions at every day (the backtest relies on this)
    std::vector<double> w;
    for (int i = 0; i < 400; i++) w.push_back(100 + 10 * std::sin(i / 9.0) + 0.05 * i);
    std::vector<double> rs = ind::rsiSeries(w);
    std::vector<ind::Macd> ms = ind::macdSeries(w);
    for (size_t i = 0; i < w.size(); i++) {
        std::vector<double> pre(w.begin(), w.begin() + i + 1);
        ind::Macd a = ind::macd(pre);
        std::string r1, r2;
        CHECK(std::fabs(rs[i] - ind::rsi(pre)) < 1e-12);
        CHECK(std::fabs(ms[i].macd - a.macd) < 1e-12 && std::fabs(ms[i].hist - a.hist) < 1e-12 &&
              std::fabs(ms[i].prevHist - a.prevHist) < 1e-12);
        CHECK(ind::scoreAt(w, (int)i, rs[i], ms[i], r1) == ind::score(pre, ind::rsi(pre), a, r2));
    }

    // Order timing: a signal after day i's close must fill at day i+1's OPEN, never at day i's close.
    // Find the first BUY signal after the start of the test window, cut the series right after the fill day,
    // and check the final value against the hand-computed result.
    std::vector<double> wave;
    for (int i = 0; i < 700; i++) wave.push_back(100 + 25 * std::sin(i / 21.0) + 0.05 * i);
    std::vector<double> wrs = ind::rsiSeries(wave);
    std::vector<ind::Macd> wms = ind::macdSeries(wave);
    int start = 250, buyDay = -1;
    for (int i = start - 1; i + 1 < (int)wave.size(); i++)
        if (ind::label(ind::scoreAt(wave, i, wrs[i], wms[i], nullptr)) == "BUY") { buyDay = i; break; }
    CHECK(buyDay >= start - 1);
    if (buyDay >= start - 1) {
        int fillDay = buyDay + 1;
        std::vector<double> closes(wave.begin(), wave.begin() + fillDay + 1), opens = closes;
        opens[fillDay] = closes[fillDay] * 1.10;  // the fill day opens 10% above its close
        double fee = 0.001, slip = 0.002;
        bt::Result b = bt::run(closes, opens, start, 10000.0, fee, slip, "");
        double expected = 10000.0 * (1 - fee) / (opens[fillDay] * (1 + slip)) * closes[fillDay];
        CHECK(std::fabs(b.finalValue - expected) < 1e-6);  // bought at the next open, plus slippage and fee
        CHECK(b.trades == 0);                              // still holding at the end of the window
        // trading the same signal at the same day's close would give a different number
        double sameClose = 10000.0 * (1 - fee) / (closes[buyDay] * (1 + slip)) * closes[fillDay];
        CHECK(std::fabs(b.finalValue - sameClose) > 1.0);
    }
    // Costs only ever hurt: more fee and slippage can not raise the final value
    {
        bt::Result cheap = bt::run(wave, wave, start, 10000.0, 0.0, 0.0, "");
        bt::Result costly = bt::run(wave, wave, start, 10000.0, 0.005, 0.002, "");
        CHECK(costly.finalValue <= cheap.finalValue + 1e-9);
    }

    if (failures == 0) std::cout << "All tests passed\n";
    return failures == 0 ? 0 : 1;
}
