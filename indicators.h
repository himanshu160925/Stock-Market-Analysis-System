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
    if (gain == 0 && loss == 0) return 50;  // completely flat prices: RSI is undefined, 50 = neutral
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

// RSI at every index in one pass (-1 where there is not enough data). Same arithmetic as rsi().
inline Series rsiSeries(const Series& p, int period = 14) {
    Series out(p.size(), -1.0);
    if ((int)p.size() <= period) return out;
    auto value = [](double gain, double loss) {
        if (gain == 0 && loss == 0) return 50.0;  // completely flat prices: RSI is undefined, 50 = neutral
        if (loss == 0) return 100.0;
        return 100.0 - 100.0 / (1.0 + gain / loss);
    };
    double gain = 0, loss = 0;
    for (int i = 1; i <= period; i++) {
        double d = p[i] - p[i - 1];
        if (d > 0) gain += d; else loss -= d;
    }
    gain /= period;
    loss /= period;
    out[period] = value(gain, loss);
    for (size_t i = period + 1; i < p.size(); i++) {
        double d = p[i] - p[i - 1];
        gain = (gain * (period - 1) + (d > 0 ? d : 0)) / period;
        loss = (loss * (period - 1) + (d < 0 ? -d : 0)) / period;
        out[i] = value(gain, loss);
    }
    return out;
}

// MACD at every index in one pass (all zeros until slow + sig prices exist). Same as macd() on each prefix.
inline std::vector<Macd> macdSeries(const Series& p, int fast = 12, int slow = 26, int sig = 9) {
    std::vector<Macd> out(p.size());
    if ((int)p.size() < slow + sig) return out;
    Series f = emaSeries(p, fast), s = emaSeries(p, slow), line(p.size());
    for (size_t i = 0; i < p.size(); i++) line[i] = f[i] - s[i];
    Series sg = emaSeries(line, sig);
    for (size_t i = slow + sig - 1; i < p.size(); i++) {
        out[i].macd = line[i];
        out[i].signal = sg[i];
        out[i].hist = line[i] - sg[i];
        out[i].prevHist = line[i - 1] - sg[i - 1];
    }
    return out;
}

// Simple moving average of the w prices ending at index i (-1 if not enough data)
inline double smaAt(const Series& p, int i, int w) {
    if (i + 1 < w) return -1;
    double s = 0;
    for (int k = i - w + 1; k <= i; k++) s += p[k];
    return s / w;
}
inline double smaLast(const Series& p, int w) { return smaAt(p, (int)p.size() - 1, w); }

// Set to false (./forecast data 5 --classic) to use the original RSI + MACD rule without the trend term
inline bool useTrend = true;

// Signal score from -4 to +4 using the prices up to and including index i:
//   RSI    : oversold +1, overbought -1
//   MACD   : crossover +-2, otherwise momentum +-1
//   Trend  : price > SMA50 > SMA200 (uptrend) +1, price < SMA50 < SMA200 (downtrend) -1
//            (uses SMA20/SMA50 if there are fewer than 200 days of data)
inline int scoreAt(const Series& p, int i, double rsiVal, const Macd& m, std::string* reason) {
    int s = 0;
    if (reason) reason->clear();
    auto note = [&](const char* text) { if (reason) *reason += text; };  // no text is built when reason is null
    if (rsiVal >= 0) {
        if (rsiVal < 30) { s++; note("RSI oversold; "); }
        else if (rsiVal > 70) { s--; note("RSI overbought; "); }
        else note("RSI neutral; ");
    }
    if (m.prevHist <= 0 && m.hist > 0) { s += 2; note("MACD bullish crossover; "); }
    else if (m.prevHist >= 0 && m.hist < 0) { s -= 2; note("MACD bearish crossover; "); }
    else if (m.hist > 0) { s++; note("MACD positive momentum; "); }
    else if (m.hist < 0) { s--; note("MACD negative momentum; "); }

    double fast = useTrend ? smaAt(p, i, 50) : -1, slow = useTrend ? smaAt(p, i, 200) : -1;
    bool longTrend = true;
    if (useTrend && slow < 0) { fast = smaAt(p, i, 20); slow = smaAt(p, i, 50); longTrend = false; }
    if (fast > 0 && slow > 0) {
        if (p[i] > fast && fast > slow) { s++; note(longTrend ? "uptrend (SMA50/200); " : "uptrend (SMA20/50); "); }
        else if (p[i] < fast && fast < slow) { s--; note(longTrend ? "downtrend (SMA50/200); " : "downtrend (SMA20/50); "); }
        else note("trend mixed; ");
    }
    return s;
}

inline int scoreAt(const Series& p, int i, double rsiVal, const Macd& m, std::string& reason) {
    return scoreAt(p, i, rsiVal, m, &reason);
}

// Same, for the latest price
inline int score(const Series& p, double rsiVal, const Macd& m, std::string& reason) {
    return scoreAt(p, (int)p.size() - 1, rsiVal, m, &reason);
}

inline std::string label(int s) { return s >= 2 ? "BUY" : (s <= -2 ? "SELL" : "HOLD"); }

}  // namespace ind
