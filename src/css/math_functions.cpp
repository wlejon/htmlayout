#include "css/math_functions.h"
#include "css/math_parser.h"

#include <algorithm>
#include <cstdio>

namespace htmlayout::css {

namespace {

constexpr double kPi = 3.14159265358979323846;

bool identChar(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' || static_cast<unsigned char>(c) >= 0x80;
}

std::string lowered(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

// The ')' closing the '(' at `open`, or npos.
size_t closing(std::string_view s, size_t open) {
    int depth = 0;
    char quote = 0;
    for (size_t i = open; i < s.size(); ++i) {
        const char c = s[i];
        if (quote) { if (c == quote) quote = 0; continue; }
        if (c == '"' || c == '\'') quote = c;
        else if (c == '(') ++depth;
        else if (c == ')' && --depth == 0) return i;
    }
    return std::string_view::npos;
}

// Units folded to one of a kind; the rest by their own name.
bool foldUnit(double n, std::string_view unit, MathValue& out) {
    if (unit.empty()) { out = {n, {}}; return true; }
    if (unit == "%") { out = {n, "%"}; return true; }
    struct Unit { std::string_view name, as; double k; };
    static constexpr Unit kUnits[] = {
        {"px", "px", 1}, {"cm", "px", 96 / 2.54}, {"mm", "px", 96 / 25.4}, {"q", "px", 96 / 101.6}, {"in", "px", 96},
        {"pt", "px", 96.0 / 72}, {"pc", "px", 16}, {"deg", "deg", 1}, {"rad", "deg", 180 / kPi}, {"grad", "deg", 0.9},
        {"turn", "deg", 360}, {"s", "s", 1}, {"ms", "s", 0.001}, {"em", "em", 1}, {"rem", "rem", 1}, {"ex", "ex", 1},
        {"ch", "ch", 1}, {"vw", "vw", 1}, {"vh", "vh", 1}, {"vmin", "vmin", 1}, {"vmax", "vmax", 1}, {"fr", "fr", 1},
        {"dppx", "dppx", 1}, {"x", "dppx", 1},
    };
    const std::string l = lowered(unit);
    for (const Unit& u : kUnits)
        if (u.name == l) { out = {n * u.k, u.as}; return true; }
    return false;
}

double roundTo(double a, double b, std::string_view how) {
    if (b == 0 || std::isnan(a) || std::isnan(b)) return std::numeric_limits<double>::quiet_NaN();
    b = std::fabs(b);
    if (std::isinf(b)) {
        if (std::isinf(a)) return std::numeric_limits<double>::quiet_NaN();
        if (how == "up") return a > 0 ? b : a;
        if (how == "down") return a < 0 ? -b : a;
        return std::copysign(0.0, a);
    }
    if (std::isinf(a)) return a;
    const double low = std::floor(a / b) * b, high = std::ceil(a / b) * b;
    if (how == "up") return high;
    if (how == "down") return low;
    if (how == "to-zero") return std::fabs(low) < std::fabs(high) ? low : high;
    return a - low < high - a ? low : high;   // half goes up
}

}  // namespace

bool isMathFunctionName(std::string_view n) {
    static constexpr std::string_view kNames[] = {"calc", "min", "max", "clamp", "round", "mod", "rem", "sin", "cos",
                                                  "tan", "asin", "acos", "atan", "atan2", "pow", "sqrt", "hypot", "log",
                                                  "exp", "abs", "sign", "progress"};
    return std::find(std::begin(kNames), std::end(kNames), n) != std::end(kNames);
}

bool applyMathFunction(std::string_view name, std::string_view keyword, std::span<const MathValue> a, bool lenient,
                       MathValue& out) {
    if (a.empty()) return false;
    const auto count = [&](size_t from, size_t to) { return a.size() >= from && a.size() <= to; };
    // What the arguments share; a mix is a mistake.
    std::string_view unit = a[0].unit;
    for (const MathValue& x : a) {
        if (x.unit == unit) continue;
        if (!lenient) return false;
        if (unit.empty()) unit = x.unit;
    }
    const auto plain = [&] { return lenient || unit.empty(); };
    const auto radians = [&](const MathValue& x) { return x.unit == "deg" ? x.v * kPi / 180 : x.v; };

    if (name == "calc") { out = a[0]; return a.size() == 1; }
    if (name == "min" || name == "max" || name == "hypot") {
        double v = name == "hypot" ? 0 : a[0].v;
        for (const MathValue& x : a) {
            if (name == "min") v = std::min(v, x.v);
            else if (name == "max") v = std::max(v, x.v);
            else v = std::hypot(v, x.v);
        }
        out = {v, unit};
        return true;
    }
    if (name == "clamp") {
        if (a.size() < 3) { out = a[0]; return lenient; }
        out = {std::max(a[0].v, std::min(a[1].v, a[2].v)), unit};
        return a.size() == 3;
    }
    if (name == "round") {
        if (!count(1, 2) || (a.size() == 1 && !plain())) return false;
        out = {roundTo(a[0].v, a.size() == 2 ? a[1].v : 1.0, keyword), unit};
        return true;
    }
    if (name == "mod" || name == "rem") {
        if (a.size() != 2) return false;
        double v = std::fmod(a[0].v, a[1].v);
        if (std::isinf(a[1].v) && std::isfinite(a[0].v))
            v = name == "mod" && std::signbit(a[0].v) != std::signbit(a[1].v) ? std::numeric_limits<double>::quiet_NaN() : a[0].v;
        else if (name == "mod" && v != 0 && std::signbit(v) != std::signbit(a[1].v)) v += a[1].v;
        out = {v, unit};
        return true;
    }
    if (name == "sin" || name == "cos" || name == "tan") {
        if (a.size() != 1 || (!unit.empty() && unit != "deg")) return false;
        const double r = radians(a[0]);
        double v = name == "sin" ? std::sin(r) : name == "cos" ? std::cos(r) : std::tan(r);
        if (std::fabs(v) < 1e-15) v = 0;
        out = {v, {}};
        return true;
    }
    if (name == "asin" || name == "acos" || name == "atan") {
        if (a.size() != 1 || !plain()) return false;
        const double r = name == "asin" ? std::asin(a[0].v) : name == "acos" ? std::acos(a[0].v) : std::atan(a[0].v);
        out = {r * 180 / kPi, "deg"};
        return true;
    }
    if (name == "atan2") {
        if (a.size() != 2) return false;
        out = {std::atan2(a[0].v, a[1].v) * 180 / kPi, "deg"};
        return true;
    }
    if (name == "pow") {
        if (a.size() != 2 || !plain()) return false;
        out = {std::pow(a[0].v, a[1].v), {}};
        return true;
    }
    if (name == "sqrt" || name == "exp") {
        if (a.size() != 1 || !plain()) return false;
        out = {name == "sqrt" ? std::sqrt(a[0].v) : std::exp(a[0].v), {}};
        return true;
    }
    if (name == "log") {
        if (!count(1, 2) || !plain()) return false;
        out = {a.size() == 2 ? std::log(a[0].v) / std::log(a[1].v) : std::log(a[0].v), {}};
        return true;
    }
    if (name == "abs") { out = {std::fabs(a[0].v), unit}; return a.size() == 1; }
    if (name == "sign") {
        out = {a[0].v > 0 ? 1.0 : a[0].v < 0 ? -1.0 : a[0].v, {}};
        return a.size() == 1;
    }
    if (name == "progress") {
        if (a.size() != 3) return false;
        const double span = a[2].v - a[1].v;
        double v = span == 0 ? (a[0].v < a[1].v ? 0.0 : a[0].v > a[1].v ? 1.0 : 0.0) : (a[0].v - a[1].v) / span;
        if (keyword != "no-clamp") v = std::clamp(v, 0.0, 1.0);
        out = {v, {}};
        return true;
    }
    return false;
}

std::string cssNumber(double v) {
    if (std::isnan(v)) return "0";
    v = std::clamp(v, -1e9, 1e9);
    char buf[48];
    std::snprintf(buf, sizeof buf, "%.6f", v);
    std::string s = buf;
    s.erase(s.find_last_not_of('0') + 1);
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s == "-0" ? "0" : s;
}

bool foldMath(std::string& value) {
    if (value.find('(') == std::string::npos) return false;
    const std::string_view v = value;
    std::string out;
    bool changed = false;
    size_t i = 0;
    while (i < v.size()) {
        const char c = v[i];
        if (c == '"' || c == '\'') {
            const size_t end = std::min(v.find(c, i + 1), v.size() - 1);
            out.append(v, i, end + 1 - i);
            i = end + 1;
            continue;
        }
        if (!identChar(c)) { out += c; ++i; continue; }
        size_t j = i;
        while (j < v.size() && identChar(v[j])) ++j;
        if (j >= v.size() || v[j] != '(') { out.append(v, i, j - i); i = j; continue; }
        const std::string name = lowered(v.substr(i, j - i));
        const size_t close = closing(v, j);
        if (name == "url" || close == std::string_view::npos) {
            const size_t end = close == std::string_view::npos ? v.size() : close + 1;
            out.append(v, i, end - i);
            i = end;
            continue;
        }
        if (isMathFunctionName(name)) {
            MathParser parser(v.substr(i, close + 1 - i), foldUnit, /*lenient=*/false);
            const MathValue r = parser.parse();
            if (parser.ok() && std::isfinite(r.v) &&
                (parser.sawOther() || r.unit.empty() || r.unit == "deg" || r.unit == "s")) {
                out += cssNumber(r.v);
                out += r.unit;
                i = close + 1;
                changed = true;
                continue;
            }
        }
        // Something in it may still fold.
        out.append(v, i, j + 1 - i);
        i = j + 1;
    }
    if (changed) value = std::move(out);
    return changed;
}

std::string scaleLengths(const std::string& value, double k) {
    static constexpr std::string_view kScaled[] = {
        "px", "cm", "mm", "q", "in", "pt", "pc", "rem", "vw", "vh", "vi", "vb", "vmin", "vmax", "svw", "svh", "svi", "svb",
        "lvw", "lvh", "lvi", "lvb", "dvw", "dvh", "dvi", "dvb", "svmin", "svmax", "lvmin", "lvmax", "dvmin", "dvmax",
        "rlh", "rcap", "ric", "rex", "rch", "cqw", "cqh", "cqi", "cqb", "cqmin", "cqmax"};
    std::string out;
    size_t i = 0;
    while (i < value.size()) {
        const char c = value[i];
        if (c == '"' || c == '\'') {
            const size_t end = std::min(value.find(c, i + 1), value.size() - 1);
            out.append(value, i, end + 1 - i);
            i = end + 1;
            continue;
        }
        const bool digit = std::isdigit(static_cast<unsigned char>(c)) ||
                           (c == '.' && i + 1 < value.size() && std::isdigit(static_cast<unsigned char>(value[i + 1])));
        if (digit) {
            double n = 0;
            const char* const end = value.data() + value.size();
            const auto [ptr, ec] = htmlayout::from_chars_fp(value.data() + i, end, n);
            if (ec != std::errc()) { out += c; ++i; continue; }
            const size_t unitAt = static_cast<size_t>(ptr - value.data());
            size_t j = unitAt;
            while (j < value.size() && std::isalpha(static_cast<unsigned char>(value[j]))) ++j;
            const std::string unit = lowered(std::string_view(value).substr(unitAt, j - unitAt));
            if (std::find(std::begin(kScaled), std::end(kScaled), unit) != std::end(kScaled)) {
                out += cssNumber(n * k);
                out += unit;
            } else {
                out.append(value, i, j - i);
            }
            i = std::max(j, i + 1);
            continue;
        }
        if (identChar(c) || c == '#') {
            // A name, whole: the 2 of `lib2px` is no length.
            size_t j = i + 1;
            while (j < value.size() && identChar(value[j])) ++j;
            // ("-5px": the sign, then the length.)
            if (c == '-' && i + 1 < value.size() && !std::isalpha(static_cast<unsigned char>(value[i + 1])) &&
                value[i + 1] != '-' && value[i + 1] != '_') {
                out += c;
                ++i;
                continue;
            }
            if (j < value.size() && value[j] == '(' && lowered(std::string_view(value).substr(i, j - i)) == "url") {
                const size_t close = closing(value, j);
                j = close == std::string::npos ? value.size() : close + 1;
            }
            out.append(value, i, j - i);
            i = j;
            continue;
        }
        out += c;
        ++i;
    }
    return out;
}

}  // namespace htmlayout::css
