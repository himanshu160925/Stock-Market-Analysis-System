#pragma once
// Read the project's simple, unquoted CSV format. Reject a malformed file as
// a unit so missing rows cannot silently change the trading-day sequence.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cctype>
#include <charconv>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

struct PriceData {
    std::vector<double> close, open;
    bool openFromClose = false;
    int jumpDays = 0;          // days whose close moved by more than HUGE_MOVE from the previous close
    double maxMovePct = 0;     // largest absolute one-day close-to-close move, in percent
};

// A one-day close-to-close move bigger than this is almost certainly a data problem (for example an
// unadjusted split or bonus issue), because NSE price bands are much narrower. Such days are counted and
// reported; the file is NOT rejected, so you decide what to do with the affected stocks.
inline constexpr double HUGE_MOVE = 0.40;

namespace price_csv {
struct Field { const char* begin; const char* end; };

inline Field trim(Field f) {
    while (f.begin < f.end && std::isspace(static_cast<unsigned char>(*f.begin))) ++f.begin;
    while (f.begin < f.end && std::isspace(static_cast<unsigned char>(f.end[-1]))) --f.end;
    return f;
}

inline Field fieldAt(const char* line, const char* end, int column) {
    for (int i = 0; i < column; ++i) {
        const char* comma = static_cast<const char*>(std::memchr(line, ',', end - line));
        if (!comma) return {end, end};
        line = comma + 1;
    }
    const char* comma = static_cast<const char*>(std::memchr(line, ',', end - line));
    return trim({line, comma ? comma : end});
}

inline bool equals(Field f, const char* text) {
    size_t n = std::strlen(text);
    return static_cast<size_t>(f.end - f.begin) == n && std::memcmp(f.begin, text, n) == 0;
}

inline bool positivePrice(Field f, double& value) {
    if (f.begin == f.end) return false;
    // from_chars does not use the locale and is usually much faster than strtod.
    const char* first = *f.begin == '+' ? f.begin + 1 : f.begin;  // strtod allowed a leading +
    auto res = std::from_chars(first, f.end, value);
    return res.ec == std::errc() && res.ptr == f.end && std::isfinite(value) && value > 0;
}

inline bool isoDate(Field f) {
    if (f.end - f.begin != 10 || f.begin[4] != '-' || f.begin[7] != '-') return false;
    for (int i : {0, 1, 2, 3, 5, 6, 8, 9})
        if (f.begin[i] < '0' || f.begin[i] > '9') return false;
    int y = (f.begin[0]-'0')*1000 + (f.begin[1]-'0')*100 + (f.begin[2]-'0')*10 + f.begin[3]-'0';
    int m = (f.begin[5]-'0')*10 + f.begin[6]-'0';
    int d = (f.begin[8]-'0')*10 + f.begin[9]-'0';
    const int days[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    if (y == 0 || m < 1 || m > 12) return false;
    bool leap = y % 4 == 0 && (y % 100 != 0 || y % 400 == 0);
    return d >= 1 && d <= days[m-1] + (m == 2 && leap);
}
}  // namespace price_csv

inline PriceData parsePrices(const std::string& buf, const std::string& path) {
    using namespace price_csv;
    if (buf.empty()) throw std::runtime_error("Empty CSV: " + path);
    const char* p = buf.data();
    const char* end = p + buf.size();
    if (buf.size() >= 3 && static_cast<unsigned char>(p[0]) == 0xef &&
        static_cast<unsigned char>(p[1]) == 0xbb && static_cast<unsigned char>(p[2]) == 0xbf) p += 3;
    const char* nl = static_cast<const char*>(std::memchr(p, '\n', end - p));
    const char* headerEnd = nl ? nl : end;
    int closeCol = -1, openCol = -1, dateCol = -1, col = 0;
    const char* h = p;
    while (h <= headerEnd) {
        const char* comma = static_cast<const char*>(std::memchr(h, ',', headerEnd - h));
        Field f = trim({h, comma ? comma : headerEnd});
        auto assign = [&](int& target) {
            if (target >= 0) throw std::runtime_error("Duplicate column in " + path);
            target = col;
        };
        if (equals(f, "Close")) assign(closeCol);
        if (equals(f, "Open")) assign(openCol);
        if (equals(f, "Date")) assign(dateCol);
        if (!comma) break;
        h = comma + 1;
        ++col;
    }
    if (closeCol < 0) throw std::runtime_error("No 'Close' column in " + path);
    PriceData out;
    out.openFromClose = openCol < 0;
    out.close.reserve(1024);
    out.open.reserve(1024);
    const char* previousDate = nullptr;
    const int lastColumn = std::max(closeCol, std::max(openCol, dateCol));
    size_t lineNumber = 1;
    const char* line = nl ? nl + 1 : end;
    while (line < end) {
        ++lineNumber;
        const char* le = static_cast<const char*>(std::memchr(line, '\n', end - line));
        if (!le) le = end;
        Field row = trim({line, le});
        auto fail = [&](const char* reason) {
            throw std::runtime_error(path + " line " + std::to_string(lineNumber) + ": " + reason);
        };
        if (row.begin != row.end) {
            Field closeField{le, le}, openField{le, le}, dateField{le, le};
            const char* cell = line;
            for (int column = 0; column <= lastColumn; ++column) {
                const char* comma = static_cast<const char*>(std::memchr(cell, ',', le - cell));
                Field f = trim({cell, comma ? comma : le});
                if (column == closeCol) closeField = f;
                if (column == openCol) openField = f;
                if (column == dateCol) dateField = f;
                if (!comma) break;
                cell = comma + 1;
            }
            double c, o;
            if (!positivePrice(closeField, c)) fail("invalid Close");
            if (openCol >= 0 && !positivePrice(openField, o)) fail("invalid Open");
            if (dateCol >= 0) {
                if (!isoDate(dateField)) fail("invalid Date (expected YYYY-MM-DD)");
                if (previousDate && std::memcmp(dateField.begin, previousDate, 10) <= 0)
                    fail("duplicate or unordered Date");
                previousDate = dateField.begin;
            }
            if (!out.close.empty()) {
                double move = std::fabs(c / out.close.back() - 1.0);
                out.maxMovePct = std::max(out.maxMovePct, 100.0 * move);
                if (move > HUGE_MOVE) ++out.jumpDays;
            }
            out.close.push_back(c);
            out.open.push_back(openCol < 0 ? c : o);
        }
        if (le == end) break;
        line = le + 1;
    }
    if (out.close.empty()) throw std::runtime_error("No price rows in " + path);
    return out;
}

struct PriceLoadTiming {
    long long readUs = 0;
    long long validationUs = 0;
};

// Validation time includes parsing the CSV rows.
inline PriceData loadPrices(const std::string& path, PriceLoadTiming* timing = nullptr) {
    using Clock = std::chrono::steady_clock;
    auto begin = Clock::now();
    std::ifstream f(path, std::ios::binary);
    if (!f) throw std::runtime_error("Cannot open " + path);
    f.seekg(0, std::ios::end);
    std::streamoff length = f.tellg();
    if (length < 0) throw std::runtime_error("Cannot read " + path);
    f.seekg(0);
    std::string buf(static_cast<size_t>(length), '\0');
    if (length && !f.read(&buf[0], length)) throw std::runtime_error("Cannot read " + path);
    auto parsed = Clock::now();
    if (timing) timing->readUs = std::chrono::duration_cast<std::chrono::microseconds>(parsed - begin).count();
    try {
        PriceData result = parsePrices(buf, path);
        if (timing) timing->validationUs = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - parsed).count();
        return result;
    } catch (...) {
        if (timing) timing->validationUs = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - parsed).count();
        throw;
    }
}
