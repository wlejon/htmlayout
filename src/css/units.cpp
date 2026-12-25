#include "css/units.h"

#include "../from_chars_compat.h"
#include "css/math_functions.h"

#include <algorithm>
#include <cctype>
#include <iterator>

namespace htmlayout::css {

namespace {

constexpr std::string_view kAbsolute[] = {"px", "cm", "mm", "q", "in", "pt", "pc"};
constexpr std::string_view kFont[] = {"em", "rem", "ex", "ch"};
constexpr std::string_view kViewport[] = {"vw", "vh", "vi", "vb", "vmin", "vmax"};
constexpr std::string_view kElement[] = {"lh",  "rlh", "cap", "rcap", "ic",  "ric",   "rex",
                                         "rch", "cqw", "cqh", "cqi",  "cqb", "cqmin", "cqmax"};

template <size_t N>
bool among(const std::string_view (&list)[N], std::string_view s) {
    return std::find(std::begin(list), std::end(list), s) != std::end(list);
}

char lowerOf(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }
bool isDigit(char c) { return c >= '0' && c <= '9'; }
bool isLetter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool isNameChar(char c) { return isLetter(c) || isDigit(c) || c == '-' || c == '_' || static_cast<unsigned char>(c) >= 0x80; }

// `unit` in lower case, in `out`; false for one longer than any unit is.
bool lowered(std::string_view unit, char (&out)[6], std::string_view& as) {
    if (unit.empty() || unit.size() > sizeof out) return false;
    std::transform(unit.begin(), unit.end(), out, lowerOf);
    as = {out, unit.size()};
    return true;
}

}  // namespace

bool isLengthUnitName(std::string_view unit) {
    char buf[6];
    std::string_view u;
    if (!lowered(unit, buf, u)) return false;
    if (among(kAbsolute, u) || among(kFont, u) || among(kElement, u)) return true;
    if (u.size() > 2 && u[1] == 'v' && (u[0] == 's' || u[0] == 'l' || u[0] == 'd')) u.remove_prefix(1);
    return among(kViewport, u);
}

bool isElementUnit(std::string_view unit) {
    char buf[6];
    std::string_view u;
    return lowered(unit, buf, u) && among(kElement, u);
}

bool hasElementUnit(std::string_view v) {
    for (size_t i = 0; i + 2 < v.size(); ++i) {
        if (!isDigit(v[i]) || !isLetter(v[i + 1])) continue;
        const char c = lowerOf(v[i + 1]);
        if (c != 'c' && c != 'l' && c != 'r' && c != 'i') continue;
        size_t end = i + 1;
        while (end < v.size() && isLetter(v[end])) ++end;
        if (isElementUnit(v.substr(i + 1, end - i - 1))) return true;
        i = end - 1;
    }
    return false;
}

bool rewriteUnits(std::string& value, const std::function<std::optional<double>(std::string_view unit)>& pxOf) {
    std::string out;
    bool changed = false;
    size_t i = 0;
    while (i < value.size()) {
        const char c = value[i];
        if (c == '"' || c == '\'') {
            size_t end = i + 1;
            while (end < value.size() && value[end] != c) end += value[end] == '\\' ? 2 : 1;
            end = std::min(end + 1, value.size());
            out.append(value, i, end - i);
            i = end;
            continue;
        }
        const auto digitAt = [&](size_t at) { return at < value.size() && isDigit(value[at]); };
        if (isDigit(c) || (c == '.' && digitAt(i + 1))) {
            double n = 0;
            const char* const end = value.data() + value.size();
            const auto [ptr, ec] = htmlayout::from_chars_fp(value.data() + i, end, n);
            const size_t unitAt = ec == std::errc() ? static_cast<size_t>(ptr - value.data()) : i + 1;
            size_t j = unitAt;
            while (j < value.size() && isNameChar(value[j])) ++j;
            char buf[6];
            std::string_view unit;
            std::optional<double> px;
            if (ec == std::errc() && lowered(std::string_view(value).substr(unitAt, j - unitAt), buf, unit)) px = pxOf(unit);
            if (px) {
                out += cssNumber(n * *px) + "px";
                changed = true;
            } else {
                out.append(value, i, j - i);
            }
            i = j;
            continue;
        }
        // A sign belongs to the number after it.
        const bool sign = c == '-' && (digitAt(i + 1) || (i + 1 < value.size() && value[i + 1] == '.' && digitAt(i + 2)));
        if (!sign && (isNameChar(c) || c == '#')) {
            size_t j = i + 1;
            while (j < value.size() && isNameChar(value[j])) ++j;
            const bool url = j - i == 3 && j < value.size() && value[j] == '(' && lowerOf(value[i]) == 'u' &&
                             lowerOf(value[i + 1]) == 'r' && lowerOf(value[i + 2]) == 'l';
            if (url) {
                char quote = 0;
                for (; j < value.size(); ++j) {
                    if (value[j] == '\\') { ++j; continue; }
                    if (quote) { if (value[j] == quote) quote = 0; }
                    else if (value[j] == '"' || value[j] == '\'') quote = value[j];
                    else if (value[j] == ')') break;
                }
                j = std::min(j + 1, value.size());
            }
            out.append(value, i, j - i);
            i = j;
            continue;
        }
        out += c;
        ++i;
    }
    if (changed) value = std::move(out);
    return changed;
}

}  // namespace htmlayout::css
