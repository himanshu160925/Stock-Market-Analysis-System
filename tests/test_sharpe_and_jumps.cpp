// Tests for the Sharpe ratio and the huge-jump detection.
// Build and run (from the project folder):
//   g++ -std=c++17 tests/test_sharpe_and_jumps.cpp -o test_sharpe_and_jumps && ./test_sharpe_and_jumps
#include <cmath>
#include <iostream>
#include <string>
#include <vector>

#include "../backtest.h"
#include "../price_loader.h"

static int failures = 0;
#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) { std::cout << "FAIL line " << __LINE__ << ": " #cond "\n"; failures++; } \
    } while (0)

int main() {
    // Daily returns +2%, 0%, +2%, 0%: mean 0.01, sample std 0.0115470, so Sharpe = 0.8660254 * sqrt(252) = 13.7477
    std::vector<double> equity = {102.0, 102.0, 104.04, 104.04};
    CHECK(std::fabs(bt::sharpeFromEquity(equity, 100.0) - 13.7477) < 1e-3);
    // A flat curve has no variation, so the ratio is defined as 0 (not infinity or NaN)
    CHECK(bt::sharpeFromEquity({100, 100, 100, 100}, 100.0) == 0.0);
    // Equal up and down moves give a mean of about zero, so Sharpe is about zero
    CHECK(std::fabs(bt::sharpeFromEquity({101.0, 101.0 * 0.99, 101.0 * 0.99 * 1.01, 101.0 * 0.99 * 1.01 * 0.99}, 100.0)) < 1e-9);
    // Too few points: 0
    CHECK(bt::sharpeFromEquity({101.0, 102.0}, 100.0) == 0.0);
    // Scaling invariance: ten times the money, same Sharpe
    std::vector<double> big;
    for (double v : equity) big.push_back(10 * v);
    CHECK(std::fabs(bt::sharpeFromEquity(big, 1000.0) - bt::sharpeFromEquity(equity, 100.0)) < 1e-9);
    // A flat market gives a strategy Sharpe of 0 and no trades
    std::vector<double> flat(300, 100.0);
    bt::Result r = bt::run(flat, flat, 100, 10000.0, 0.001, 0.0, "");
    CHECK(r.sharpe == 0.0 && r.trades == 0);

    // Jump detection: +50% then -45% are two huge moves; the small move is not
    std::string csv = "Date,Open,Close\n2026-01-02,100,100\n2026-01-05,100,150\n2026-01-06,150,82.5\n2026-01-07,82.5,83\n";
    PriceData d = parsePrices(csv, "test.csv");
    CHECK(d.close.size() == 4);
    CHECK(d.jumpDays == 2);
    CHECK(std::fabs(d.maxMovePct - 50.0) < 1e-9);
    // Ordinary data has none
    std::string calm = "Date,Open,Close\n2026-01-02,100,100\n2026-01-05,100,101\n2026-01-06,101,99\n";
    PriceData c = parsePrices(calm, "calm.csv");
    CHECK(c.jumpDays == 0 && c.maxMovePct < 3.0);
    // Exactly 40% is not "more than" 40%
    PriceData e = parsePrices("Date,Close\n2026-01-02,100\n2026-01-05,140\n", "edge.csv");
    CHECK(e.jumpDays == 0);

    if (failures == 0) std::cout << "All tests passed\n";
    return failures == 0 ? 0 : 1;
}
