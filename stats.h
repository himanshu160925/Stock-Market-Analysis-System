#pragma once
// Small statistics helpers shared by the engine and the unit tests.
#include <algorithm>
#include <cmath>
#include <numeric>
#include <vector>

namespace stats {

// P(Z > z) for a standard normal variable
inline double normalSf(double z) { return 0.5 * std::erfc(z / std::sqrt(2.0)); }

// Benjamini-Hochberg: adjusted p-values (q-values) that control the false discovery rate.
// A stock with q < 0.05 survives the correction for testing thousands of stocks.
inline std::vector<double> bhQ(const std::vector<double>& p) {
    size_t m = p.size();
    std::vector<size_t> idx(m);
    std::iota(idx.begin(), idx.end(), 0);
    std::sort(idx.begin(), idx.end(), [&](size_t x, size_t y) { return p[x] < p[y]; });
    std::vector<double> q(m);
    double run = 1.0;
    for (size_t k = m; k-- > 0;) {
        run = std::min(run, p[idx[k]] * (double)m / (double)(k + 1));
        q[idx[k]] = run;
    }
    return q;
}

// Long-run variance of a series (the variance that matters for its average when the values are
// autocorrelated), by the Newey-West estimator with Bartlett weights. If the values were independent
// this is just the ordinary variance; positive autocorrelation makes it larger.
inline double neweyWestLrv(const std::vector<double>& x, int lag) {
    size_t n = x.size();
    if (n < 2) return 0;
    double mean = 0;
    for (double v : x) mean += v;
    mean /= (double)n;
    auto gamma = [&](size_t k) {  // autocovariance at lag k
        double s = 0;
        for (size_t t = k; t < n; t++) s += (x[t] - mean) * (x[t - k] - mean);
        return s / (double)n;
    };
    double lrv = gamma(0);
    for (int k = 1; k <= lag && (size_t)k < n; k++)
        lrv += 2.0 * (1.0 - (double)k / (lag + 1)) * gamma((size_t)k);
    return lrv > 0 ? lrv : gamma(0);
}

}  // namespace stats
