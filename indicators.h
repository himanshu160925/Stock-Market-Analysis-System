#pragma once
// Technical indicators: EMA series, RSI (Wilder), MACD, and a simple signal.
#include <cmath>
#include <string>
#include <vector>

namespace ind {

using Series = std::vector<double>;

// Full EMA series (same length as input)
inline Series emaSeries(const Series& x, int period) {
    Series out(x.size(), 0.0);
    if (x.empty()) return out;
    double k = 2.0 / (period + 1);
    out[0] = x[0];
    for (size_t i = 1; i < x.size(); i++) out[i] = k * x[i] + (1 - k) * out[i - 1];
    return out;
}

// RSI using Wilder's smoothing. Returns the latest RSI (0-100), or -1 if not enough data.
inline double rsi(const Series& p, int period = 14) {
    if ((int)p.size() <= period) return -1;
    double gain = 0, loss = 0;
    for (int i = 1; i <= period; i++) {
        double d = p[i] - p[i - 1];
        if (d > 0) gain += d; else loss -= d;
    }
    gain /= period;
    loss /= period;
    for (size_t i = period + 1; i < p.size(); i++) {
        double d = p[i] - p[i - 1];
        gain = (gain * (period - 1) + (d > 0 ? d : 0)) / period;
        loss = (loss * (period - 1) + (d < 0 ? -d : 0)) / period;
    }
    if (loss == 0) return 100;
    double rs = gain / loss;
    return 100.0 - 100.0 / (1.0 + rs);
}

struct Macd {
    double macd = 0, signal = 0, hist = 0;      // latest values
    double prevHist = 0;                        // previous histogram (for crossover check)
};

// MACD = EMA(12) - EMA(26); signal = EMA(9) of MACD; hist = MACD - signal
inline Macd macd(const Series& p, int fast = 12, int slow = 26, int sig = 9) {
    Macd r;
    if ((int)p.size() < slow + sig) return r;
    Series f = emaSeries(p, fast), s = emaSeries(p, slow);
    Series line(p.size());
    for (size_t i = 0; i < p.size(); i++) line[i] = f[i] - s[i];
    Series sg = emaSeries(line, sig);
    size_t n = p.size();
    r.macd = line[n - 1];
    r.signal = sg[n - 1];
    r.hist = r.macd - r.signal;
    r.prevHist = line[n - 2] - sg[n - 2];
    return r;
}

// Simple moving average of the last w prices (-1 if not enough data)
inline double smaLast(const Series& p, int w) {
    int n = p.size();
    if (n < w) return -1;
    double s = 0;
    for (int i = n - w; i < n; i++) s += p[i];
    return s / w;
}

// Set to false (./forecast data 5 --classic) to use the original RSI + MACD rule without the trend term
inline bool useTrend = true;

// Signal score from -4 to +4, three independent ingredients:
//   RSI    : oversold +1, overbought -1
//   MACD   : crossover +-2, otherwise momentum +-1
//   Trend  : price > SMA50 > SMA200 (uptrend) +1, price < SMA50 < SMA200 (downtrend) -1
//            (uses SMA20/SMA50 if there are fewer than 200 days of data)
inline int score(const Series& p, double rsiVal, const Macd& m, std::string& reason) {
    int s = 0;
    reason.clear();
    if (rsiVal >= 0) {
        if (rsiVal < 30) { s++; reason += "RSI oversold; "; }
        else if (rsiVal > 70) { s--; reason += "RSI overbought; "; }
        else reason += "RSI neutral; ";
    }
    if (m.prevHist <= 0 && m.hist > 0) { s += 2; reason += "MACD bullish crossover; "; }
    else if (m.prevHist >= 0 && m.hist < 0) { s -= 2; reason += "MACD bearish crossover; "; }
    else if (m.hist > 0) { s++; reason += "MACD positive momentum; "; }
    else if (m.hist < 0) { s--; reason += "MACD negative momentum; "; }

    double fast = useTrend ? smaLast(p, 50) : -1, slow = useTrend ? smaLast(p, 200) : -1;
    std::string name = "SMA50/200";
    if (useTrend && slow < 0) { fast = smaLast(p, 20); slow = smaLast(p, 50); name = "SMA20/50"; }
    if (fast > 0 && slow > 0) {
        if (p.back() > fast && fast > slow) { s++; reason += "uptrend (" + name + "); "; }
        else if (p.back() < fast && fast < slow) { s--; reason += "downtrend (" + name + "); "; }
        else reason += "trend mixed; ";
    }
    return s;
}

inline std::string label(int s) { return s >= 2 ? "BUY" : (s <= -2 ? "SELL" : "HOLD"); }

}  // namespace ind
