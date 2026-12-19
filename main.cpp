// Stock trend forecaster - C++17, no external libraries.
// Build:  g++ -O2 -std=c++17 main.cpp -o forecast
// One stock:   ./forecast data/TCS.csv 5
// All stocks:  ./forecast data 5        (a folder of CSVs -> summary.csv)
// Each CSV needs a header with a "Close" column.

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

#include "backtest.h"
#include "indicators.h"

using namespace std;
namespace fs = std::filesystem;
using Series = vector<double>;
using Model = function<double(const Series&)>;

// ---------- Data loading ----------
Series loadClose(const string& path) {
    ifstream f(path);
    if (!f) throw runtime_error("Cannot open " + path);
    string line, cell;
    getline(f, line);
    int col = -1, idx = 0;
    stringstream hs(line);
    while (getline(hs, cell, ',')) {
        if (cell == "Close") col = idx;
        idx++;
    }
    if (col < 0) throw runtime_error("No 'Close' column in " + path);
    Series s;
    while (getline(f, line)) {
        stringstream ls(line);
        for (int i = 0; i <= col && getline(ls, cell, ','); i++)
            if (i == col) {
                try { s.push_back(stod(cell)); } catch (...) { /* skip non-numeric row */ }
            }
    }
    return s;
}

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
        if (n < p + 40) return h.back();
        Series r(n - 1);
        for (int i = 1; i < n; i++) r[i - 1] = h[i - 1] != 0 ? h[i] / h[i - 1] - 1 : 0;
        int m = r.size(), start = max(p, m - window), d = p + 1;
        vector<vector<double>> A(d, vector<double>(d + 1, 0.0));
        for (int t = start; t < m; t++) {
            vector<double> x(d, 1.0);
            for (int k = 1; k <= p; k++) x[k] = r[t - k];
            for (int a = 0; a < d; a++) {
                for (int b = 0; b < d; b++) A[a][b] += x[a] * x[b];
                A[a][d] += x[a] * r[t];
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
        vector<double> coef(d);
        for (int i = d - 1; i >= 0; i--) {
            double v = A[i][d];
            for (int j = i + 1; j < d; j++) v -= A[i][j] * coef[j];
            coef[i] = v / A[i][i];
        }
        double rhat = coef[0];
        for (int k = 1; k <= p; k++) rhat += coef[k] * r[m - k];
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
    Series out;
    for (size_t i = start; i < p.size(); i++)
        out.push_back(m(Series(p.begin(), p.begin() + i)));
    return out;
}

Series forecast(const Model& m, Series h, int days) {
    Series out;
    for (int d = 0; d < days; d++) { out.push_back(m(h)); h.push_back(out.back()); }
    return out;
}

// ---------- Direction accuracy ----------
// Did the model call the up/down move correctly? (days with no call or no move are skipped)
struct Dir { int n = 0, hits = 0; double acc = 0, z = 0; };

Dir direction(const Series& p, int start, const Series& pred) {
    Dir d;
    for (size_t j = 0; j < pred.size(); j++) {
        double prev = p[start + j - 1], act = p[start + j] - prev, call = pred[j] - prev;
        if (act == 0 || call == 0) continue;
        d.n++;
        if ((act > 0) == (call > 0)) d.hits++;
    }
    if (d.n > 0) {
        d.acc = 100.0 * d.hits / d.n;
        d.z = (d.hits - 0.5 * d.n) / sqrt(0.25 * d.n);  // z-score vs coin-flip
    }
    return d;
}

double upDaysPct(const Series& p, int start) {  // baseline: "always say up"
    int up = 0, n = 0;
    for (size_t i = start; i < p.size(); i++) {
        double c = p[i] - p[i - 1];
        if (c == 0) continue;
        n++; up += c > 0;
    }
    return n ? 100.0 * up / n : 0;
}

// ---------- Analyse one stock ----------
struct Report {
    string name, bestModel, activeModel, signal = "HOLD";
    int days = 0, trades = 0, dirN = 0, score = 0;
    double lastPrice = 0, bestRmse = 0, naiveRmse = 0, nextDay = 0, rsi = -1;
    double stratRet = 0, bhRet = 0, activeSkill = 0, dirAcc = 0, dirZ = 0, upPct = 0, dailyVol = 0;
    bool ok = false;
};

Report analyze(const string& name, const Series& prices, int horizon, bool verbose) {
    Report r;
    r.name = name;
    r.days = prices.size();
    if (prices.size() < 60) return r;  // too little data
    r.lastPrice = prices.back();

    int testStart = (int)(prices.size() * 0.8);
    Series actual(prices.begin() + testStart, prices.end());
    vector<pair<string, Model>> models = {
        {"Naive", naiveModel},           {"SMA(5)", smaModel(5)},
        {"SMA(20)", smaModel(20)},       {"EMA(0.3)", emaModel(0.3)},
        {"LinReg(20)", linRegModel(20)}, {"Holt", holtModel(0.5, 0.3)},
        {"HoltDamped", holtDampedModel(0.5, 0.3, 0.9)},
        {"Drift(60)", driftModel(60)},   {"AR(5)", arModel(5, 250)}};

    if (verbose)
        cout << "Loaded " << prices.size() << " prices, testing on last " << actual.size()
             << " days\n\n" << left << setw(14) << "Model" << setw(12) << "MAE"
             << setw(12) << "RMSE" << "MAPE%\n";

    int best = 0, active = 1;  // best overall / best model that is not the naive baseline
    double bestRmse = numeric_limits<double>::max(), activeRmse = bestRmse;
    vector<Series> preds;
    vector<Err> errs;
    vector<Dir> dirs;
    for (size_t i = 0; i < models.size(); i++) {
        preds.push_back(walkForward(models[i].second, prices, testStart));
        errs.push_back(errors(actual, preds[i]));
        dirs.push_back(direction(prices, testStart, preds[i]));
        if (verbose)
            cout << left << setw(14) << models[i].first << fixed << setprecision(3)
                 << setw(12) << errs[i].mae << setw(12) << errs[i].rmse << errs[i].mape << "\n";
        if (errs[i].rmse < bestRmse) { bestRmse = errs[i].rmse; best = i; }
        if (i >= 1 && errs[i].rmse < activeRmse) { activeRmse = errs[i].rmse; active = i; }
    }
    r.bestModel = models[best].first;
    r.bestRmse = bestRmse;
    r.naiveRmse = errs[0].rmse;
    r.activeModel = models[active].first;
    r.activeSkill = errs[0].rmse > 0 ? 100.0 * (1 - errs[active].rmse / errs[0].rmse) : 0;
    r.dirAcc = dirs[active].acc; r.dirN = dirs[active].n; r.dirZ = dirs[active].z;
    r.upPct = upDaysPct(prices, testStart);
    {   // typical daily move: standard deviation of the last 60 daily returns, in %
        int n = prices.size(), k = min(60, n - 1);
        double mean = 0, var = 0;
        for (int i = n - k; i < n; i++) mean += prices[i] / prices[i - 1] - 1;
        mean /= k;
        for (int i = n - k; i < n; i++) var += pow(prices[i] / prices[i - 1] - 1 - mean, 2);
        r.dailyVol = 100.0 * sqrt(var / k);
    }

    Series fc = forecast(models[active].second, prices, horizon);  // never the flat naive line
    r.nextDay = fc[0];

    r.rsi = ind::rsi(prices);
    ind::Macd mc = ind::macd(prices);
    string reason;
    r.score = ind::score(prices, r.rsi, mc, reason);
    r.signal = ind::label(r.score);

    bt::Result b = bt::run(prices, testStart, 10000.0, 0.001, verbose ? "backtest.csv" : "");
    r.stratRet = b.returnPct; r.bhRet = b.buyHoldPct; r.trades = b.trades;
    r.ok = true;

    if (verbose) {
        double sd = 0;
        for (size_t i = 0; i < actual.size(); i++) sd += pow(actual[i] - preds[active][i], 2);
        sd = sqrt(sd / actual.size());
        cout << "\nForecast model: " << r.activeModel << " (skill vs naive: "
             << setprecision(2) << r.activeSkill << "%)\n";
        cout << "Best model by RMSE: " << r.bestModel
             << (best == 0 ? "  (nothing beat the naive baseline - normal for stocks)\n"
                           : "  (beats the naive baseline)\n");
        if (r.activeSkill <= 0)
            cout << "Note: no model beat naive on error, so the forecast is for illustration only.\n";
        cout << "\nDirection accuracy (up/down calls on test days):\n"
             << "Always-up baseline: " << r.upPct << "%\n";
        for (size_t i = 1; i < models.size(); i++)
            cout << "  " << models[i].first << ": " << dirs[i].acc << "% (z=" << showpos
                 << dirs[i].z << noshowpos << ", n=" << dirs[i].n << ")\n";
        cout << "(z above about 1.96 means better than a coin flip at the 95% level)\n";
        cout << setprecision(3) << "\nForecast (next " << horizon << " days):\n";
        for (int d = 0; d < horizon; d++)
            cout << "  Day +" << d + 1 << ": " << fc[d] << "  (range " << fc[d] - sd
                 << " to " << fc[d] + sd << ")\n";
        cout << "\nIndicators: RSI(14) = " << r.rsi << ", MACD hist = " << mc.hist << "\n";
        cout << "Signal: " << r.signal << "  (" << reason << ")\n";
        cout << "Signal score: " << showpos << r.score << noshowpos << " (scale -4 to +4)\n";
        bt::print(b);
        ofstream out("results.csv");
        out << "index,actual,predicted\n";
        for (size_t i = 0; i < actual.size(); i++)
            out << testStart + i << "," << actual[i] << "," << preds[active][i] << "\n";
        for (int d = 0; d < horizon; d++) out << prices.size() + d << ",," << fc[d] << "\n";
        cout << "Saved results.csv\n";
    }
    return r;
}

// ---------- Batch mode ----------
void runFolder(const string& dir, int horizon) {
    vector<fs::path> files;
    for (auto& e : fs::directory_iterator(dir))
        if (e.path().extension() == ".csv") files.push_back(e.path());
    sort(files.begin(), files.end());
    if (files.empty()) throw runtime_error("No .csv files in " + dir);

    ofstream out("summary.csv");
    out << "stock,days,last_price,best_model,best_rmse,naive_rmse,beats_naive,"
           "next_day_forecast,rsi,signal,strategy_return_pct,buyhold_return_pct,trades,"
           "forecast_model,skill_vs_naive_pct,direction_acc_pct,direction_n,direction_z,"
           "always_up_pct,expected_change_pct,signal_score,daily_vol_pct\n";
    int done = 0, skipped = 0, buy = 0, sell = 0, beatNaive = 0, beatBH = 0, skillPos = 0, dirSig = 0;
    for (auto& f : files) {
        string name = f.stem().string();
        try {
            Report r = analyze(name, loadClose(f.string()), horizon, false);
            if (!r.ok) { skipped++; continue; }
            bool bn = r.bestRmse < r.naiveRmse;
            double chg = r.lastPrice != 0 ? 100.0 * (r.nextDay / r.lastPrice - 1) : 0;
            out << r.name << "," << r.days << "," << r.lastPrice << "," << r.bestModel << ","
                << r.bestRmse << "," << r.naiveRmse << "," << (bn ? "yes" : "no") << ","
                << r.nextDay << "," << r.rsi << "," << r.signal << "," << r.stratRet << ","
                << r.bhRet << "," << r.trades << "," << r.activeModel << "," << r.activeSkill
                << "," << r.dirAcc << "," << r.dirN << "," << r.dirZ << "," << r.upPct << ","
                << chg << "," << r.score << "," << r.dailyVol << "\n";
            done++; buy += r.signal == "BUY"; sell += r.signal == "SELL";
            beatNaive += bn; beatBH += r.stratRet > r.bhRet; skillPos += r.activeSkill > 0;
            dirSig += (r.dirZ > 1.96 && r.dirAcc > r.upPct);
        } catch (const exception& e) {
            cerr << "Skipped " << name << ": " << e.what() << "\n";
            skipped++;
        }
        if ((done + skipped) % 50 == 0) cout << "  processed " << done + skipped << "...\n";
    }
    cout << "\nAnalysed " << done << " stocks (" << skipped << " skipped)\n"
         << "  Current signals: " << buy << " BUY, " << sell << " SELL, "
         << done - buy - sell << " HOLD\n"
         << "  A model beat the naive baseline on " << beatNaive << " stocks\n"
         << "  Best non-naive model had positive skill on " << skillPos << " stocks\n"
         << "  Direction calls better than chance (z>1.96): " << dirSig << " stocks"
         << " (about " << (int)(0.025 * done + 0.5) << " expected by pure luck)\n"
         << "  Strategy beat buy & hold on " << beatBH << " stocks\n"
         << "Saved summary.csv (open it in Excel and sort/filter)\n"
         << "Educational project, not financial advice.\n";
}

int main(int argc, char** argv) {
    if (argc < 2) {
        cout << "Usage:\n  ./forecast data/TCS.csv 5   (one stock)\n"
                "  ./forecast data 5           (every CSV in a folder)\n"
                "  add --classic as a 3rd argument to use the original rule without the trend term\n";
        return 1;
    }
    int horizon = argc >= 3 ? max(1, atoi(argv[2])) : 5;
    if (argc >= 4 && string(argv[3]) == "--classic") ind::useTrend = false;  // original RSI+MACD rule
    try {
        string path = argv[1];
        if (fs::is_directory(path)) runFolder(path, horizon);
        else {
            Report r = analyze(fs::path(path).stem().string(), loadClose(path), horizon, true);
            if (!r.ok) throw runtime_error("Need at least 60 rows of price data");
            cout << "Educational project, not financial advice.\n";
        }
    } catch (const exception& e) {
        cerr << "Error: " << e.what() << "\n";
        return 1;
    }
    return 0;
}
