#include "../price_loader.h"
#include <cmath>
#include <iostream>
#include <string>

int main() {
    int failures = 0;
    auto check = [&](bool ok, const char* label) {
        if (!ok) { std::cerr << "FAIL: " << label << "\n"; ++failures; }
    };
    auto rejects = [&](const std::string& csv, const char* reason) {
        try { parsePrices(csv, "fixture"); }
        catch (const std::runtime_error& e) {
            return std::string(e.what()).find(reason) != std::string::npos;
        }
        return false;
    };
    auto valid = parsePrices("\xef\xbb\xbf" "Date,Open,Close\r\n2024-02-28, 10,11\r\n2024-02-29,12,13\r\n", "fixture");
    check(valid.close.size() == 2 && valid.open[0] == 10 && valid.close[1] == 13 &&
          !valid.openFromClose, "valid CRLF and BOM");
    auto closeOnly = parsePrices("Close\n2\n3\n", "fixture");
    check(closeOnly.openFromClose && closeOnly.open == closeOnly.close, "close-only fallback");
    check(rejects("", "Empty CSV"), "empty file");
    check(rejects("Date,Open\n2024-01-01,1\n", "No 'Close'"), "missing close column");
    check(rejects("Close,Close\n1,2\n", "Duplicate column"), "duplicate column");
    for (const char* value : {"", "0", "-1", "nan", "inf", "12abc"}) {
        check(rejects(std::string("Date,Open,Close\n2024-01-01,1,") + value + "\n", "invalid Close"),
              "invalid close");
    }
    check(rejects("Date,Open,Close\n2024-01-01,,1\n", "invalid Open"), "missing open");
    check(rejects("Date,Close\n2023-02-29,1\n", "invalid Date"), "invalid calendar date");
    check(rejects("Date,Close\n2024-01-01,1\n2024-01-01,2\n", "duplicate or unordered"), "duplicate date");
    check(rejects("Date,Close\n2024-01-02,1\n2024-01-01,2\n", "duplicate or unordered"), "reversed dates");
    check(rejects("Date,Close\n", "No price rows"), "no data");
    if (!failures) std::cout << "Price loader tests passed\n";
    return failures ? 1 : 0;
}
