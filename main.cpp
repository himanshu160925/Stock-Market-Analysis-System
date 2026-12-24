// Stock trend forecaster - C++17, no external libraries.
// Build:  g++ -O2 -std=c++17 main.cpp -o forecast
// One stock:   ./forecast data/TCS.csv 5
// All stocks:  ./forecast data 5        (a folder of CSVs -> summary.csv)
// Each CSV needs a header with a "Close" column.

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <limits>
#include <mutex>
#include <numeric>
#include <sstream>
#include <string>
#include <thread>
#include <system_error>
#include <utility>
#include <vector>

#include "backtest.h"
#include "indicators.h"
#include "stats.h"
#include "price_loader.h"

using namespace std;
namespace fs = std::filesystem;
using Series = vector<double>;
using Model = function<double(const Series&)>;

// CSV loading and validation live in price_loader.h.

// ---------- Models: history -> next value ----------
double naiveModel(const Series& h) { return h.back(); }

Model smaModel(int w) {
    return [w](const Series& h) {
        int n = h.size(), k = min(w, n);
        double sum = 0;
        for (int i = n - k; i < n; i++) sum += h[i];
        return sum / k;
    };
}
Model emaModel(double a) {
    return [a](const Series& h) {
        double e = h[0];
        for (size_t i = 1; i < h.size(); i++) e = a * h[i] + (1 - a) * e;
        return e;
    };
}
Model linRegModel(int w) {
    return [w](const Series& h) {
        int n = h.size(), k = min(w, n);
        if (k < 2) return h.back();
        double sx = 0, sy = 0, sxy = 0, sxx = 0;
        for (int i = 0; i < k; i++) {
            double y = h[n - k + i];
            sx += i; sy += y; sxy += i * y; sxx += (double)i * i;
        }
        double d = k * sxx - sx * sx;
        double slope = d == 0 ? 0 : (k * sxy - sx * sy) / d;
        return (sy - slope * sx) / k + slope * k;
    };
}
Model holtModel(double a, double b) {
    return [a, b](const Series& h) {
        if (h.size() < 2) return h.back();
        double level = h[0], trend = h[1] - h[0];
        for (size_t i = 1; i < h.size(); i++) {
            double prev = level;
            level = a * h[i] + (1 - a) * (level + trend);
            trend = b * (level - prev) + (1 - b) * trend;
        }
        return level + trend;
    };
}

// Random walk with drift: last price + average recent daily change
Model driftModel(int w) {
    return [w](const Series& h) {
        int n = h.size(), k = min(w, n - 1);
        if (k < 1) return h.back();
        return h.back() + (h[n - 1] - h[n - 1 - k]) / k;
    };
}

// Holt with a damped trend (phi < 1 stops the trend running away)
Model holtDampedModel(double a, double b, double phi) {
    return [a, b, phi](const Series& h) {
        if (h.size() < 2) return h.back();
        double level = h[0], trend = h[1] - h[0];
        for (size_t i = 1; i < h.size(); i++) {
            double prev = level;
            level = a * h[i] + (1 - a) * (level + phi * trend);
            trend = b * (level - prev) + (1 - b) * phi * trend;
        }
        return level + phi * trend;
    };
}

// Autoregression on daily returns: next return = c + a1*r[t-1] + ... + ap*r[t-p]
// Fitted by (lightly regularised) least squares on the last `window` returns.
Model arModel(int p, int window) {
    return [p, window](const Series& h) {
        int n = h.size();
        if (n < p + 40 || p > 30) return h.back();
        // only the last (window + p) returns are ever used, so only those are computed
        int m = n - 1, start = max(p, m - window), d = p + 1, first = max(0, start - p);
        // r[j] holds the return with index first + j. A plain stack array (no heap, no per-thread storage) is
        // enough because only the last window + p returns are used. Per-thread objects with destructors
        // are fragile with MinGW's threading runtime, so they are avoided here.
        int count = m - first;
        double stackBuf[512];
        vector<double> heapBuf;
        double* r = stackBuf;
        if (count > 512) { heapBuf.assign(count, 0.0); r = heapBuf.data(); }
        for (int i = first + 1; i < n; i++) r[(i - 1) - first] = h[i - 1] != 0 ? h[i] / h[i - 1] - 1 : 0;
        double A[32][33] = {};  // normal equations, fixed size (p <= 30)
        double x[32];
        for (int t = start; t < m; t++) {
            x[0] = 1.0;
            for (int k = 1; k <= p; k++) x[k] = r[t - k - first];
            for (int a = 0; a < d; a++) {
                for (int b = 0; b < d; b++) A[a][b] += x[a] * x[b];
                A[a][d] += x[a] * r[t - first];
            }
        }
        for (int a = 1; a < d; a++) A[a][a] += 0.002;  // ridge: shrink lag weights
        for (int c = 0; c < d; c++) {                  // Gaussian elimination
            int piv = c;
            for (int i = c + 1; i < d; i++) if (fabs(A[i][c]) > fabs(A[piv][c])) piv = i;
            if (fabs(A[piv][c]) < 1e-12) return h.back();
            swap(A[c], A[piv]);
            for (int i = c + 1; i < d; i++) {
                double f = A[i][c] / A[c][c];
                for (int j = c; j <= d; j++) A[i][j] -= f * A[c][j];
            }
        }
        double coef[32];
        for (int i = d - 1; i >= 0; i--) {
            double v = A[i][d];
            for (int j = i + 1; j < d; j++) v -= A[i][j] * coef[j];
            coef[i] = v / A[i][i];
        }
        double rhat = coef[0];
        for (int k = 1; k <= p; k++) rhat += coef[k] * r[m - k - first];
        rhat = max(-0.1, min(0.1, rhat));
        return h.back() * (1 + rhat);
    };
}

// ---------- Evaluation helpers ----------
struct Err { double mae, rmse, mape; };

Err errors(const Series& act, const Series& pred) {
    double ae = 0, se = 0, pe = 0;
    int n = act.size();
    for (int i = 0; i < n; i++) {
        double e = act[i] - pred[i];
        ae += fabs(e); se += e * e;
        if (act[i] != 0) pe += fabs(e / act[i]);
    }
    return {ae / n, sqrt(se / n), 100.0 * pe / n};
}

Series walkForward(const Model& m, const Series& p, int start) {
    Series out, hist(p.begin(), p.begin() + start);  // history grows by one price per day, no copying
    hist.reserve(p.size());
    out.reserve(p.size() - start);
    for (size_t i = start; i < p.size(); i++) {
        out.push_back(m(hist));
        hist.push_back(p[i]);
    }
    return out;
}

Series forecast(const Model& m, Series h, int days) {
    Series out;
    for (int d = 0; d < days; d++) { out.push_back(m(h)); h.push_back(out.back()); }
    return out;
}

// ---------- One-pass versions of the stateful models ----------
// Same arithmetic as emaModel / holtModel / holtDampedModel, but the whole test period is
// computed in a single pass (O(n)) instead of re-running the model from scratch every day (O(n^2)).
using FastWalk = function<Series(const Series&, int)>;

FastWalk emaWalk(double a) {
    return [a](const Series& p, int start) {
        Series out;
        out.reserve(p.size() - start);
        double e = p[0];
        for (int k = 1; k < start; k++) e = a * p[k] + (1 - a) * e;
        for (size_t i = start; i < p.size(); i++) {
            out.push_back(e);
            e = a * p[i] + (1 - a) * e;
        }
        return out;
    };
}

FastWalk holtWalk(double a, double b, double phi) {  // phi = 1 is plain Holt
    return [a, b, phi](const Series& p, int start) {
        Series out;
        out.reserve(p.size() - start);
        double level = p[0], trend = p[1] - p[0];
        auto step = [&](double y) {
            double prev = level;
            level = a * y + (1 - a) * (level + phi * trend);
            trend = b * (level - prev) + (1 - b) * phi * trend;
        };
        for (int k = 1; k < start; k++) step(p[k]);
        for (size_t i = start; i < p.size(); i++) {
            out.push_back(level + phi * trend);
            step(p[i]);
        }
        return out;
    };
}

// AR(p) in one pass. arModel() re-adds the last `window` rows for every prediction. Here the sums
// (X'X and X'y) are kept between days: add the newest row, remove the one that left the window.
// Cost per day falls from O(window * p^2) to O(p^2), plus the O(p^3) solve.
FastWalk arWalk(int p, int window) {
    return [p, window](const Series& h, int begin) {
        Series out;
        out.reserve(h.size() - begin);
        int N = h.size(), d = p + 1;
        if (p > 30) {
            for (int n = begin; n < N; n++) out.push_back(h[n - 1]);
            return out;
        }
        Series r(N - 1);  // every daily return, computed once
        for (int i = 1; i < N; i++) r[i - 1] = h[i - 1] != 0 ? h[i] / h[i - 1] - 1 : 0;

        double S[32][33] = {};  // running normal equations
        auto addRow = [&](int t, double sign) {
            double x[32];
            x[0] = 1.0;
            for (int k = 1; k <= p; k++) x[k] = r[t - k];
            for (int a = 0; a < d; a++) {
                for (int b = 0; b < d; b++) S[a][b] += sign * x[a] * x[b];
                S[a][d] += sign * x[a] * r[t];
            }
        };
        int lo = max(p, begin - 1 - window), hi = lo;  // S holds rows [lo, hi)

        for (int n = begin; n < N; n++) {  // predict day n from days before n
            int m = n - 1;
            if (n < p + 40) { out.push_back(h[n - 1]); continue; }
            while (hi < m) addRow(hi++, 1.0);
            while (lo < max(p, m - window)) addRow(lo++, -1.0);

            double A[32][33];
            memcpy(A, S, sizeof(S));
            for (int a = 1; a < d; a++) A[a][a] += 0.002;
            bool singular = false;
            for (int c = 0; c < d; c++) {
                int piv = c;
                for (int i = c + 1; i < d; i++) if (fabs(A[i][c]) > fabs(A[piv][c])) piv = i;
                if (fabs(A[piv][c]) < 1e-12) { singular = true; break; }
                swap(A[c], A[piv]);
                for (int i = c + 1; i < d; i++) {
                    double f = A[i][c] / A[c][c];
                    for (int j = c; j <= d; j++) A[i][j] -= f * A[c][j];
                }
            }
            if (singular) { out.push_back(h[n - 1]); continue; }
            double coef[32];
            for (int i = d - 1; i >= 0; i--) {
                double v = A[i][d];
                for (int j = i + 1; j < d; j++) v -= A[i][j] * coef[j];
                coef[i] = v / A[i][i];
            }
            double rhat = coef[0];
            for (int k = 1; k <= p; k++) rhat += coef[k] * r[m - k];
            rhat = max(-0.1, min(0.1, rhat));
            out.push_back(h[n - 1] * (1 + rhat));
        }
        return out;
    };
}

struct NamedModel {
    string first;
    Model second;
    FastWalk fast = nullptr;
};

using stats::bhQ;
using stats::normalSf;

// Settings that can be changed with --fee= and --slip= (read-only while the stocks are analysed)
struct Config { double fee = 0.001, slip = 0.0; bool skipJumps = false; };
Config cfg;

// ---------- Direction accuracy ----------
// Did the model call the up/down move correctly? Days with no call or no move are skipped.
// pred[j] is the prediction for day base + j; days [from, to) are scored.
// z compares with a coin flip; p tests against the best constant guess (always up or always down).
struct Dir { int n = 0, hits = 0; double acc = NAN, z = NAN, p = NAN; };

Dir directionOn(const Series& prices, const Series& pred, int base, int from, int to, double p0) {
    Dir d;
    for (int t = from; t < to; t++) {
        double prev = prices[t - 1], act = prices[t] - prev, call = pred[t - base] - prev;
        if (act == 0 || call == 0) continue;
        d.n++;
        if ((act > 0) == (call > 0)) d.hits++;
    }
    if (d.n > 0) {
        d.acc = 100.0 * d.hits / d.n;
        d.z = (d.hits - 0.5 * d.n) / sqrt(0.25 * d.n);
        d.p = normalSf((d.hits - p0 * d.n) / sqrt(p0 * (1 - p0) * d.n));
    }
    return d;
}

// ---------- Analyse one stock ----------
struct Report {
    string name, bestModel = "n/a", activeModel, signal = "HOLD";
    int days = 0, trades = 0, dirN = 0, score = 0, oosDays = 0, oosBlocks = 0;
    double lastPrice = 0, bestRmse = NAN, naiveRmse = NAN, nextDay = 0, rsi = -1;
    double stratRet = 0, bhRet = 0, activeSkill = NAN, dirAcc = NAN, dirZ = NAN, dirP = NAN;
    double sharpe = 0, bhSharpe = 0, maxMovePct = 0;
    int jumpDays = 0;
    double upPct = NAN, dailyVol = 0, dmZ = NAN, dmZPlain = NAN, dmP = NAN, dirQ = NAN, dmQ = NAN;
    bool ok = false, oosOk = false;
};

// Out-of-sample design (this is what keeps the results honest):
//  * walk-forward predictions for every model (each day only sees earlier prices)
//  * the evaluation span is split into K blocks of L days (the most recent K*L days)
//  * before each block the best non-naive model is chosen on the V days BEFORE it (validation)
//  * that chosen model's predictions on the block are the only ones that are scored
// So the model is never judged on the data it was picked on.
const int WARMUP = 120, VAL_DAYS = 100, BLOCK_DAYS = 80, MAX_BLOCKS = 4;

Report analyze(const string& name, const Series& prices, const Series& opens, int horizon, bool verbose) {
    Report r;
    r.name = name;
    r.days = prices.size();
    if (prices.size() < 60) return r;  // too little data
    int n = prices.size();
    r.lastPrice = prices.back();

    vector<NamedModel> models = {
        {"Naive", naiveModel},           {"SMA(5)", smaModel(5)},
        {"SMA(20)", smaModel(20)},       {"EMA(0.3)", emaModel(0.3), emaWalk(0.3)},
        {"LinReg(20)", linRegModel(20)}, {"Holt", holtModel(0.5, 0.3), holtWalk(0.5, 0.3, 1.0)},
        {"HoltDamped", holtDampedModel(0.5, 0.3, 0.9), holtWalk(0.5, 0.3, 0.9)},
        {"Drift(60)", driftModel(60)},   {"AR(5)", arModel(5, 250), arWalk(5, 250)}};
    int M = models.size();

    int K = min(MAX_BLOCKS, (n - WARMUP - VAL_DAYS) / BLOCK_DAYS);
    bool oos = K >= 1;
    int s = oos ? n - K * BLOCK_DAYS : n;            // first out-of-sample day
    int pStart = oos ? s - VAL_DAYS : max(10, n - VAL_DAYS);
    vector<Series> preds;                              // preds[m][t - pStart] predicts day t
    for (int i = 0; i < M; i++)
        preds.push_back(models[i].fast ? models[i].fast(prices, pStart)
                                       : walkForward(models[i].second, prices, pStart));

    auto rmseOn = [&](int mi, int from, int to) {
        double se = 0;
        for (int t = from; t < to; t++) { double e = prices[t] - preds[mi][t - pStart]; se += e * e; }
        return sqrt(se / (to - from));
    };
    auto pickOn = [&](int from, int to) {  // best non-naive model on days [from, to)
        int b = 1;
        double best = numeric_limits<double>::max();
        for (int mi = 1; mi < M; mi++) {
            double x = rmseOn(mi, from, to);
            if (x < best) { best = x; b = mi; }
        }
        return b;
    };
    int active = pickOn(max(pStart, n - VAL_DAYS), n);  // model used for the forward forecast
    r.activeModel = models[active].first;

    Series sel;  // the rolling-selection predictions (only the out-of-sample days are filled in)
    vector<int> chosen;
    if (oos) {
        sel.assign(n - pStart, 0.0);
        for (int b = 0; b < K; b++) {
            int t0 = s + b * BLOCK_DAYS, mi = pickOn(t0 - VAL_DAYS, t0);
            chosen.push_back(mi);
            for (int t = t0; t < t0 + BLOCK_DAYS; t++) sel[t - pStart] = preds[mi][t - pStart];
        }
        r.oosOk = true;
        r.oosDays = n - s;
        r.oosBlocks = K;
        auto slice = [&](const Series& pr, int from, int to) {
            return Series(pr.begin() + (from - pStart), pr.begin() + (to - pStart));
        };
        Series actual(prices.begin() + s, prices.end());
        vector<Err> errs;
        for (int i = 0; i < M; i++) errs.push_back(errors(actual, slice(preds[i], s, n)));
        Err eSel = errors(actual, slice(sel, s, n));
        int best = 0;
        for (int i = 1; i < M; i++) if (errs[i].rmse < errs[best].rmse) best = i;
        r.bestModel = models[best].first;
        r.bestRmse = errs[best].rmse;
        r.naiveRmse = errs[0].rmse;
        r.activeSkill = errs[0].rmse > 0 ? 100.0 * (1 - eSel.rmse / errs[0].rmse) : 0;

        // direction: compare with the best constant guess (always up or always down)
        int up = 0, moves = 0;
        for (int t = s; t < n; t++) {
            double c = prices[t] - prices[t - 1];
            if (c != 0) { moves++; up += c > 0; }
        }
        double upFrac = moves ? (double)up / moves : 0.5, p0 = max(upFrac, 1 - upFrac);
        r.upPct = 100.0 * upFrac;
        Dir dSel = directionOn(prices, sel, pStart, s, n, p0);
        r.dirAcc = dSel.acc; r.dirN = dSel.n; r.dirZ = dSel.z; r.dirP = dSel.p;

        // Diebold-Mariano style test: is the selected model's squared error lower than naive's?
        // d[t] = naive squared error minus selected squared error; a positive average means the model is better.
        // Squared errors cluster (calm weeks, wild weeks), so d[t] is autocorrelated and the ordinary standard
        // error is too small. The Newey-West long-run variance corrects for that.
        vector<double> d(n - s);
        double mean = 0, var = 0;
        for (int t = s; t < n; t++) {
            double en = prices[t] - preds[0][t - pStart], es = prices[t] - sel[t - pStart];
            d[t - s] = en * en - es * es;
            mean += d[t - s];
        }
        double N = (double)d.size();
        mean /= N;
        for (double x : d) var += (x - mean) * (x - mean);
        var /= (N - 1);
        // Twice the textbook Newey-West bandwidth (10 for 320 days instead of 5). simulate_test_size.py shows why:
        // squared errors are persistent, and a longer bandwidth gives fewer false alarms in that case.
        int bandwidth = (int)floor(8.0 * pow(N / 100.0, 2.0 / 9.0));
        double lrv = stats::neweyWestLrv(d, bandwidth);
        r.dmZ = lrv > 0 ? mean / sqrt(lrv / N) : 0;
        r.dmZPlain = var > 0 ? mean / sqrt(var / N) : 0;
        r.dmP = normalSf(r.dmZ);

        if (verbose) {
            cout << "Out-of-sample test: " << r.oosDays << " days in " << K << " blocks of " << BLOCK_DAYS
                 << " days. Before each block the best model was chosen on the " << VAL_DAYS
                 << " days before it.\n\n" << left << setw(14) << "Model" << setw(12) << "MAE"
                 << setw(12) << "RMSE" << "MAPE%\n";
            for (int i = 0; i < M; i++)
                cout << left << setw(14) << models[i].first << fixed << setprecision(3) << setw(12)
                     << errs[i].mae << setw(12) << errs[i].rmse << errs[i].mape << "\n";
            cout << left << setw(14) << "Selected" << fixed << setprecision(3) << setw(12) << eSel.mae
                 << setw(12) << eSel.rmse << eSel.mape << "\n";
            cout << "\nRolling selection:";
            for (int b = 0; b < K; b++) cout << (b ? ", " : " ") << "block " << b + 1 << " -> " << models[chosen[b]].first;
            cout << "\n";
            cout << "\nForecast model: " << r.activeModel << " (skill vs naive: " << setprecision(2)
                 << r.activeSkill << "%)\n";
            cout << "Best model by RMSE: " << r.bestModel
                 << (best == 0 ? "  (nothing beat the naive baseline - normal for stocks)\n"
                               : "  (beats the naive baseline)\n");
            if (r.activeSkill <= 0)
                cout << "Note: the rolling selection did not beat naive out of sample, so the forecast is for illustration only.\n";
            cout << "\nDirection accuracy (up/down calls on out-of-sample days):\n"
                 << "Always-up baseline: " << r.upPct << "%\n";
            for (int i = 1; i < M; i++) {
                Dir di = directionOn(prices, preds[i], pStart, s, n, p0);
                cout << "  " << models[i].first << ": " << di.acc << "% (z=" << showpos << di.z << noshowpos
                     << ", n=" << di.n << ")\n";
            }
            cout << "  Selected: " << r.dirAcc << "% (z=" << showpos << r.dirZ << noshowpos << ", n=" << r.dirN << ")\n";
            cout << "(z above about 1.96 means better than a coin flip at the 95% level)\n";
            cout << "\nTests on the rolling selection (one test per stock, so no model-picking advantage):\n"
                 << "  Forecast error lower than naive: z=" << showpos << r.dmZ << noshowpos << ", p=" << setprecision(4) << r.dmP << "\n"
                 << "  Direction better than the best constant guess: p=" << r.dirP << "\n"
                 << "  (the forecast z uses a Newey-West standard error that allows for clustered, autocorrelated errors; "
                 << "the plain z without that correction is " << showpos << setprecision(2) << r.dmZPlain << noshowpos << ")\n" << setprecision(2);
        }
        // results.csv is written below
    } else if (verbose) {
        cout << "Not enough history for the out-of-sample test (needs about " << WARMUP + VAL_DAYS + BLOCK_DAYS
             << " trading days; this stock has " << n << ").\nThe forecast uses the model that did best over the last "
             << n - pStart << " days.\n";
        cout << "\nForecast model: " << r.activeModel << " (skill vs naive: 0.00%)\n";
    }

    Series fc = forecast(models[active].second, prices, horizon);  // never the flat naive line
    r.nextDay = fc[0];

    {   // typical daily move: standard deviation of the last 60 daily returns, in %
        int k = min(60, n - 1);
        double mean = 0, var = 0;
        for (int i = n - k; i < n; i++) mean += prices[i] / prices[i - 1] - 1;
        mean /= k;
        for (int i = n - k; i < n; i++) var += pow(prices[i] / prices[i - 1] - 1 - mean, 2);
        r.dailyVol = 100.0 * sqrt(var / k);
    }

    r.rsi = ind::rsi(prices);
    ind::Macd mc = ind::macd(prices);
    string reason;
    r.score = ind::score(prices, r.rsi, mc, reason);
    r.signal = ind::label(r.score);

    int btStart = (int)(n * 0.8);  // the signal strategy has no fitted parts, so it keeps the simple last-20% window
    bt::Result b = bt::run(prices, opens, btStart, 10000.0, cfg.fee, cfg.slip, verbose ? "backtest.csv" : "");
    r.stratRet = b.returnPct; r.bhRet = b.buyHoldPct; r.trades = b.trades;
    r.sharpe = b.sharpe; r.bhSharpe = b.buyHoldSharpe;
    r.ok = true;

    if (verbose) {
        double sd = r.dailyVol / 100.0 * r.lastPrice;  // fallback range: one typical daily move
        if (oos) {
            sd = 0;
            for (int t = s; t < n; t++) sd += pow(prices[t] - sel[t - pStart], 2);
            sd = sqrt(sd / (n - s));
        }
        cout << setprecision(3) << "\nForecast (next " << horizon << " days):\n";
        for (int d = 0; d < horizon; d++)
            cout << "  Day +" << d + 1 << ": " << fc[d] << "  (range " << fc[d] - sd << " to " << fc[d] + sd << ")\n";
        cout << "\nIndicators: RSI(14) = " << r.rsi << ", MACD hist = " << mc.hist << "\n";
        cout << "Signal: " << r.signal << "  (" << reason << ")\n";
        cout << "Signal score: " << showpos << r.score << noshowpos << " (scale -4 to +4)\n";
        bt::print(b);
        ofstream out("results.csv");
        out << "index,actual,predicted\n";
        if (oos)
            for (int t = s; t < n; t++) out << t << "," << prices[t] << "," << sel[t - pStart] << "\n";
        for (int d = 0; d < horizon; d++) out << n + d << ",," << fc[d] << "\n";
        cout << "Saved results.csv\n";
    }
    return r;
}

// ---------- Batch mode (stocks are analysed in parallel) ----------
void runFolder(const string& dir, int horizon, int threads, bool sequential) {
    vector<fs::path> files;
    for (auto& e : fs::directory_iterator(dir))
        if (e.path().extension() == ".csv") files.push_back(e.path());
    sort(files.begin(), files.end());
    if (files.empty()) throw runtime_error("No .csv files in " + dir);
    if (threads <= 0) threads = (int)max(1u, thread::hardware_concurrency());
    threads = (int)min<size_t>((size_t)threads, files.size());

    struct Slot { Report r; string err; };
    vector<Slot> slots(files.size());
    atomic<size_t> next{0};
    atomic<int> finished{0}, closeFallbacks{0};
    atomic<long long> loadUs{0}, readUs{0}, validationUs{0}, analyseUs{0};
    mutex io;
    auto t0 = chrono::steady_clock::now();
    auto loadTimed = [&](size_t k) {
        PriceLoadTiming timing;
        auto begin = chrono::steady_clock::now();
        auto record = [&]() {
            loadUs += chrono::duration_cast<chrono::microseconds>(chrono::steady_clock::now() - begin).count();
            readUs += timing.readUs;
            validationUs += timing.validationUs;
        };
        try {
            PriceData px = loadPrices(files[k].string(), &timing);
            record();
            return px;
        } catch (...) {
            record();
            throw;
        }
    };
    vector<PriceData> loaded;
    size_t loadedBytes = 0;
    if (sequential) {
        loaded.resize(files.size());
        for (size_t k = 0; k < files.size(); ++k) {
            try {
                loaded[k] = loadTimed(k);
                if (loaded[k].openFromClose) ++closeFallbacks;
                loadedBytes += (loaded[k].close.capacity() + loaded[k].open.capacity()) * sizeof(double);
            } catch (const exception& e) {
                slots[k].err = e.what();
            }
        }
    }
    auto analysisStart = chrono::steady_clock::now();
    double loadingWall = chrono::duration<double>(analysisStart - t0).count();
    auto worker = [&]() {
        for (;;) {
            size_t k = next++;
            if (k >= files.size()) return;
            if (slots[k].err.empty()) {
                try {
                    PriceData px;
                    if (sequential) {
                        // Each index is owned by exactly one worker.
                        px = std::move(loaded[k]);
                    } else {
                        px = loadTimed(k);
                        if (px.openFromClose) ++closeFallbacks;
                    }
                    if (cfg.skipJumps && px.jumpDays > 0)
                        throw runtime_error("excluded by --skip-jumps (daily move above 40%)");
                    auto begin = chrono::steady_clock::now();
                    slots[k].r = analyze(files[k].stem().string(), px.close, px.open, horizon, false);
                    slots[k].r.jumpDays = px.jumpDays;        // data-quality figures come from the loader
                    slots[k].r.maxMovePct = px.maxMovePct;
                    analyseUs += chrono::duration_cast<chrono::microseconds>(chrono::steady_clock::now() - begin).count();
                } catch (const exception& e) {
                    slots[k].err = e.what();
                }
            }
            int f = ++finished;
            if (f % 250 == 0) {
                lock_guard<mutex> g(io);
                cout << "  processed " << f << " of " << files.size() << "...\n" << flush;
            }
        }
    };
    vector<thread> pool;
    pool.reserve(threads - 1);
    try {
        for (int t = 1; t < threads; t++) pool.emplace_back(worker);
    } catch (const system_error& e) {
        threads = (int)pool.size() + 1;
        cerr << "Warning: using " << threads << " threads after thread startup failed: " << e.what() << "\n";
    } catch (...) {
        for (auto& t : pool) t.join();
        throw;
    }
    worker();
    for (auto& t : pool) t.join();
    auto analysisEnd = chrono::steady_clock::now();
    double secs = chrono::duration<double>(analysisEnd - t0).count();
    double analysisWall = chrono::duration<double>(analysisEnd - analysisStart).count();
    if (closeFallbacks > 0)
        cerr << "Warning: " << closeFallbacks << " files have no Open column; using Close for fills.\n";

    // Correct for testing thousands of stocks: Benjamini-Hochberg false discovery rate
    vector<size_t> valid;
    vector<double> pDir, pDm;
    for (size_t k = 0; k < slots.size(); k++)
        if (slots[k].err.empty() && slots[k].r.ok && slots[k].r.oosOk) {
            valid.push_back(k);
            pDir.push_back(slots[k].r.dirP);
            pDm.push_back(slots[k].r.dmP);
        }
    vector<double> qDir = bhQ(pDir), qDm = bhQ(pDm);
    for (size_t i = 0; i < valid.size(); i++) {
        slots[valid[i]].r.dirQ = qDir[i];
        slots[valid[i]].r.dmQ = qDm[i];
    }

    // results are written in file order, so the output is the same whatever the thread count
    ofstream out("summary.csv");
    out << "stock,days,last_price,best_model,best_rmse,naive_rmse,beats_naive,"
           "next_day_forecast,rsi,signal,strategy_return_pct,buyhold_return_pct,trades,"
           "forecast_model,skill_vs_naive_pct,direction_acc_pct,direction_n,direction_z,"
           "always_up_pct,expected_change_pct,signal_score,daily_vol_pct,"
           "oos_days,oos_blocks,dm_z,dm_p,dm_q,dir_p,dir_q,dm_z_plain,sharpe,buyhold_sharpe,jump_days,max_move_pct\n";
    int done = 0, skipped = 0, buy = 0, sell = 0, beatBH = 0, noOos = 0, jumpStocks = 0;
    double sharpeSum = 0, bhSharpeSum = 0;
    ofstream dq("data_quality.csv");
    int skillPos = 0, dmRaw = 0, dmFdr = 0, dirRaw = 0, dirFdr = 0;
    for (size_t k = 0; k < files.size(); k++) {
        const Report& r = slots[k].r;
        if (!slots[k].err.empty()) {
            cerr << "Skipped " << files[k].stem().string() << ": " << slots[k].err << "\n";
            skipped++;
            continue;
        }
        if (!r.ok) { skipped++; continue; }
        bool bn = r.oosOk && r.bestRmse < r.naiveRmse;
        double chg = r.lastPrice != 0 ? 100.0 * (r.nextDay / r.lastPrice - 1) : 0;
        out << r.name << "," << r.days << "," << r.lastPrice << "," << r.bestModel << ","
            << r.bestRmse << "," << r.naiveRmse << "," << (bn ? "yes" : "no") << ","
            << r.nextDay << "," << r.rsi << "," << r.signal << "," << r.stratRet << ","
            << r.bhRet << "," << r.trades << "," << r.activeModel << "," << r.activeSkill
            << "," << r.dirAcc << "," << r.dirN << "," << r.dirZ << "," << r.upPct << ","
            << chg << "," << r.score << "," << r.dailyVol << "," << r.oosDays << "," << r.oosBlocks
            << "," << r.dmZ << "," << r.dmP << "," << r.dmQ << "," << r.dirP << "," << r.dirQ << "," << r.dmZPlain
            << "," << r.sharpe << "," << r.bhSharpe << "," << r.jumpDays << "," << r.maxMovePct << "\n";
        if (r.jumpDays > 0) {
            if (jumpStocks == 0) { dq << "stock,jump_days,max_move_pct\n"; }
            dq << r.name << "," << r.jumpDays << "," << r.maxMovePct << "\n";
            ++jumpStocks;
        }
        sharpeSum += r.sharpe; bhSharpeSum += r.bhSharpe;
        done++; buy += r.signal == "BUY"; sell += r.signal == "SELL"; beatBH += r.stratRet > r.bhRet;
        if (!r.oosOk) { noOos++; continue; }
        skillPos += r.activeSkill > 0;
        dmRaw += r.dmP < 0.05;  dmFdr += r.dmQ < 0.05;
        dirRaw += r.dirP < 0.05; dirFdr += r.dirQ < 0.05;
    }
    out.close();
    dq.close();
    if (!out) throw runtime_error("Cannot write summary.csv");
    int m = (int)valid.size();
    if (sequential)
        cout << fixed << setprecision(2) << "Phase times: loading files " << readUs / 1e6
             << " s, validation (including CSV parsing) " << validationUs / 1e6
             << " s, analysis " << analysisWall << " s\n";
    if (sequential)
        cout << fixed << setprecision(2) << "Loading phase: " << loadingWall
             << " s, parallel analysis phase: " << analysisWall
             << " s, loaded price capacity: " << loadedBytes / (1024.0 * 1024.0) << " MiB\n";
    cout << fixed << setprecision(2) << "\nAnalysed " << done << " stocks (" << skipped << " skipped) in "
         << secs << " s using " << threads << " thread(s)\n"
         << "  (per-file elapsed times summed: loading files " << loadUs / 1e6 << " s, analysis "
         << analyseUs / 1e6 << " s)\n"
         << "  Current signals: " << buy << " BUY, " << sell << " SELL, " << done - buy - sell << " HOLD\n"
         << "  Strategy beat buy & hold on " << beatBH << " stocks\n"
         << "  Average Sharpe ratio: strategy " << (done ? sharpeSum / done : 0) << ", buy & hold "
         << (done ? bhSharpeSum / done : 0) << "\n"
         << "  Data quality: " << jumpStocks << " stocks have a daily move above " << 100 * HUGE_MOVE
         << "%" << (jumpStocks ? " (listed in data_quality.csv; usually an unadjusted split or bad data)" : "") << "\n"
         << "Out-of-sample tests on " << m << " stocks (" << noOos << " had too little history):\n"
         << "  Selected model had lower error than naive (positive skill): " << skillPos << " stocks\n"
         << "  Forecast significantly better than naive (p<0.05): " << dmRaw << " stocks (at most about "
         << (int)(0.05 * m + 0.5) << " by luck); surviving the false-discovery correction: " << dmFdr << "\n"
         << "  Direction significantly better than the best constant guess (p<0.05): " << dirRaw
         << " stocks (at most about " << (int)(0.05 * m + 0.5) << " by luck); surviving the correction: " << dirFdr << "\n"
         << "Saved summary.csv (open it in Excel and sort/filter)\n"
         << "Educational project, not financial advice.\n" << flush;
}

int main(int argc, char** argv) {
    if (argc < 2) {
        cout << "Usage:\n  ./forecast data/TCS.csv 5   (one stock)\n"
                "  ./forecast data 5           (every CSV in a folder)\n"
                "Options: --classic (original rule without the trend term), --threads=N (default: all cores),\n"
                "         --load=sequential|concurrent (default sequential),\n"
                "         --fee=PCT (percent per trade, default 0.1), --slip=PCT (percent slippage per trade, default 0)\n";
        return 1;
    }
    int horizon = 5, threads = 0;  // threads 0 = use every core
    bool sequential = true;
    for (int i = 2; i < argc; i++) {
        string a = argv[i];
        if (a == "--classic") ind::useTrend = false;
        else if (a == "--load=sequential") sequential = true;
        else if (a == "--load=concurrent") sequential = false;
        else if (a.rfind("--threads=", 0) == 0) threads = max(1, atoi(a.c_str() + 10));
        else if (a.rfind("--fee=", 0) == 0) cfg.fee = atof(a.c_str() + 6) / 100.0;    // percent per trade
        else if (a == "--skip-jumps") cfg.skipJumps = true;  // leave out stocks with a daily move above 40%
        else if (a.rfind("--slip=", 0) == 0) cfg.slip = atof(a.c_str() + 7) / 100.0;  // percent, against you
        else if (isdigit((unsigned char)a[0])) horizon = max(1, atoi(a.c_str()));
    }
    try {
        string path = argv[1];
        if (fs::is_directory(path)) runFolder(path, horizon, threads, sequential);
        else {
            PriceData px = loadPrices(path);
            if (px.openFromClose)
                cerr << "Warning: no Open column; using Close for fills.\n";
            Report r = analyze(fs::path(path).stem().string(), px.close, px.open, horizon, true);
            if (!r.ok) throw runtime_error("Need at least 60 rows of price data");
            if (px.jumpDays > 0)
                cout << "Data quality warning: " << px.jumpDays << " day(s) with a close-to-close move above "
                     << 100 * HUGE_MOVE << "% (largest " << px.maxMovePct
                     << "%). This is usually an unadjusted split or bad data.\n";
            cout << "Educational project, not financial advice.\n";
        }
    } catch (const exception& e) {
        cerr << "Error: " << e.what() << "\n";
        return 1;
    }
    return 0;
}
