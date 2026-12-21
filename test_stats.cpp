// Unit tests for the statistics helpers (p-values, false-discovery correction, Newey-West variance).
// Build and run (from the project folder):
//   g++ -std=c++17 tests/test_stats.cpp -o test_stats && ./test_stats
#include <cmath>
#include <iostream>
#include <random>
#include <vector>

#include "../stats.h"

static int failures = 0;
#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) { std::cout << "FAIL line " << __LINE__ << ": " #cond "\n"; failures++; } \
    } while (0)

int main() {
    // Normal tail probabilities
    CHECK(std::fabs(stats::normalSf(0.0) - 0.5) < 1e-12);
    CHECK(std::fabs(stats::normalSf(1.959964) - 0.025) < 1e-6);
    CHECK(std::fabs(stats::normalSf(-1.0) - (1 - stats::normalSf(1.0))) < 1e-12);

    // Benjamini-Hochberg on a small example worked out by hand:
    // sorted p = .005 .01 .03 .04 -> p*m/rank = .02 .02 .04 .04 -> already non-decreasing
    std::vector<double> q = stats::bhQ({0.01, 0.04, 0.03, 0.005});
    CHECK(std::fabs(q[0] - 0.02) < 1e-12 && std::fabs(q[1] - 0.04) < 1e-12);
    CHECK(std::fabs(q[2] - 0.04) < 1e-12 && std::fabs(q[3] - 0.02) < 1e-12);
    // q-values never fall below their p-value and never exceed 1; a single test is unchanged
    std::vector<double> p1 = stats::bhQ({0.3});
    CHECK(std::fabs(p1[0] - 0.3) < 1e-12);
    std::vector<double> big = stats::bhQ({0.9, 0.95, 0.99});
    for (double v : big) CHECK(v <= 1.0 + 1e-12);
    // a monotone fix-up example: p = .01 .02 .021 gives raw .03 .03 .021 -> q = .021 .021 .021
    std::vector<double> mono = stats::bhQ({0.01, 0.02, 0.021});
    for (double v : mono) CHECK(std::fabs(v - 0.021) < 1e-12);

    // Newey-West: for independent noise it is close to the ordinary variance (1 here)
    std::mt19937 gen(12345);
    std::normal_distribution<double> noise(0.0, 1.0);
    std::vector<double> iid(20000);
    for (double& v : iid) v = noise(gen);
    double lrvIid = stats::neweyWestLrv(iid, 10);
    CHECK(lrvIid > 0.9 && lrvIid < 1.1);

    // For an AR(1) series with coefficient 0.5 and unit innovations the true long-run variance is
    // 1 / (1 - 0.5)^2 = 4, while the ordinary variance is only 1 / (1 - 0.25) = 1.33.
    std::vector<double> ar(40000);
    double x = 0;
    for (double& v : ar) { x = 0.5 * x + noise(gen); v = x; }
    double lrvAr = stats::neweyWestLrv(ar, 40);
    CHECK(lrvAr > 3.4 && lrvAr < 4.6);
    CHECK(lrvAr > 2.0 * stats::neweyWestLrv(ar, 0));  // lag 0 is the plain variance: far too small here

    if (failures == 0) std::cout << "All tests passed\n";
    return failures == 0 ? 0 : 1;
}
