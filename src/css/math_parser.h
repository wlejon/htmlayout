#pragma once
// Internal: one parser for the math functions of CSS Values 4 §10 and
// progress() of Values 5, over any units. Lengths (css/length.cpp) resolve
// every unit to px as they are read; foldMath() (css/math_functions.h) keeps
// the units it cannot resolve and gives up where two of them meet.
#include "css/math_functions.h"
#include "from_chars_compat.h"

#include <cctype>
#include <cmath>
#include <limits>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace htmlayout::css {

// `Resolve` is bool(double number, std::string_view unit, MathValue& out).
template <class Resolve>
class MathParser {
public:
    // `lenient`: values of different types add up as plain numbers do, and a
    // division by zero leaves its left side alone, as lengths always have.
    MathParser(std::string_view text, Resolve resolve, bool lenient)
        : s_(text), resolve_(resolve), lenient_(lenient) {}

    MathValue parse() {
        MathValue v = sum();
        skip();
        if (!lenient_ && p_ != s_.size()) ok_ = false;
        return v;
    }
    bool ok() const { return ok_; }
    // Whether a function besides calc, min, max and clamp was met.
    bool sawOther() const { return sawOther_; }

private:
    std::string_view s_;
    Resolve resolve_;
    bool lenient_;
    size_t p_ = 0;
    int depth_ = 0;
    bool ok_ = true;
    bool sawOther_ = false;

    static bool space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }
    static bool digit(char c) { return c >= '0' && c <= '9'; }
    static bool letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

    void skip() { while (p_ < s_.size() && space(s_[p_])) ++p_; }
    bool at(char c) const { return p_ < s_.size() && s_[p_] == c; }
    MathValue fail() { ok_ = false; return {}; }

    std::string word() {
        std::string out;
        while (p_ < s_.size() && (letter(s_[p_]) || digit(s_[p_]) || s_[p_] == '-' || s_[p_] == '_'))
            out += static_cast<char>(std::tolower(static_cast<unsigned char>(s_[p_++])));
        return out;
    }

    MathValue sum() {
        // Every nesting level comes through here: the bound keeps a hostile
        // `((((` from running the stack out.
        if (depth_ >= 64) { p_ = s_.size(); return fail(); }
        ++depth_;
        MathValue left = product();
        for (;;) {
            skip();
            if (!at('+') && !at('-')) break;
            const char op = s_[p_++];
            const MathValue right = product();
            if (left.unit != right.unit) {
                if (!lenient_) ok_ = false;
                if (left.unit.empty()) left.unit = right.unit;
            }
            left.v = op == '+' ? left.v + right.v : left.v - right.v;
        }
        --depth_;
        return left;
    }

    MathValue product() {
        MathValue left = primary();
        for (;;) {
            skip();
            if (at('*')) {
                ++p_;
                const MathValue right = primary();
                if (!left.unit.empty() && !right.unit.empty() && !lenient_) ok_ = false;
                if (left.unit.empty()) left.unit = right.unit;
                left.v *= right.v;
            } else if (at('/')) {
                ++p_;
                const MathValue right = primary();
                if (!right.unit.empty()) {
                    // A length over a length is a number.
                    if (left.unit == right.unit) left.unit = {};
                    else if (!lenient_) ok_ = false;
                }
                if (right.v != 0.0) left.v /= right.v;
                else if (!lenient_) left.v = left.v == 0 ? std::numeric_limits<double>::quiet_NaN()
                                                         : std::copysign(std::numeric_limits<double>::infinity(), left.v);
            } else {
                break;
            }
        }
        return left;
    }

    MathValue primary() {
        skip();
        if (p_ >= s_.size()) return fail();
        const char c = s_[p_];
        if (c == '(') {
            ++p_;
            const MathValue v = sum();
            skip();
            if (at(')')) ++p_;
            else if (!lenient_) ok_ = false;
            return v;
        }
        const auto numberAt = [&](size_t i) {
            return i < s_.size() && (digit(s_[i]) || (s_[i] == '.' && i + 1 < s_.size() && digit(s_[i + 1])));
        };
        const bool sign = c == '+' || c == '-';
        if (numberAt(sign ? p_ + 1 : p_)) return number();
        if (letter(c) || (sign && p_ + 1 < s_.size() && (letter(s_[p_ + 1]) || s_[p_ + 1] == '-'))) {
            const std::string name = word();
            if (at('(')) { ++p_; return function(name); }
            return constant(name);
        }
        if (sign && lenient_ && p_ + 1 < s_.size() && s_[p_ + 1] == '(') {
            ++p_;
            MathValue v = primary();
            if (c == '-') v.v = -v.v;
            return v;
        }
        ++p_;
        return fail();
    }

    MathValue number() {
        if (at('+')) ++p_;
        double n = 0;
        const char* const begin = s_.data() + p_;
        const char* const end = s_.data() + s_.size();
        const auto [ptr, ec] = htmlayout::from_chars_fp(begin, end, n);
        if (ec != std::errc()) { ++p_; return fail(); }
        p_ = static_cast<size_t>(ptr - s_.data());
        const size_t unit = p_;
        if (at('%')) ++p_;
        else while (p_ < s_.size() && letter(s_[p_])) ++p_;
        MathValue out;
        if (!resolve_(n, s_.substr(unit, p_ - unit), out)) return fail();
        return out;
    }

    MathValue constant(const std::string& name) {
        constexpr double inf = std::numeric_limits<double>::infinity();
        if (name == "pi") return {3.14159265358979323846, {}};
        if (name == "-pi") return {-3.14159265358979323846, {}};
        if (name == "e") return {2.71828182845904523536, {}};
        if (name == "-e") return {-2.71828182845904523536, {}};
        if (name == "infinity") return {inf, {}};
        if (name == "-infinity") return {-inf, {}};
        if (name == "nan") return {std::numeric_limits<double>::quiet_NaN(), {}};
        return fail();
    }

    MathValue function(std::string name) {
        bool negate = false;
        if (name == "-webkit-calc" || name == "-moz-calc") name = "calc";
        else if (lenient_ && name.size() > 1 && name[0] == '-') { negate = true; name.erase(0, 1); }
        if (!isMathFunctionName(name)) return fail();
        if (name != "calc" && name != "min" && name != "max" && name != "clamp") sawOther_ = true;
        std::string keyword;   // round()'s strategy, `no-clamp` of progress()
        std::vector<MathValue> args;
        bool noneLow = false, noneHigh = false;   // clamp(none, ...)
        for (;;) {
            skip();
            const size_t before = p_;
            bool taken = false;
            if (p_ < s_.size() && letter(s_[p_])) {
                const std::string w = word();
                skip();
                if (w == "none" && name == "clamp" && (at(',') || at(')'))) {
                    (args.empty() ? noneLow : noneHigh) = true;
                    args.push_back({});
                    taken = true;
                } else if (args.empty() && name == "round" && at(',') &&
                           (w == "nearest" || w == "up" || w == "down" || w == "to-zero" || w == "line-width")) {
                    keyword = w;
                    ++p_;
                    continue;
                } else {
                    p_ = before;
                }
            }
            if (!taken) args.push_back(sum());
            skip();
            if (at(',')) { ++p_; continue; }
            if (args.size() == 1 && name == "progress" && p_ < s_.size() && letter(s_[p_])) {
                keyword = word();   // progress(<v> no-clamp?, ...)
                skip();
                if (at(',')) { ++p_; continue; }
            }
            break;
        }
        if (at(')')) ++p_;
        else if (!lenient_) ok_ = false;
        if (name == "clamp" && args.size() == 3) {
            if (noneLow) args[0] = {-std::numeric_limits<double>::infinity(), args[1].unit};
            if (noneHigh) args[2] = {std::numeric_limits<double>::infinity(), args[1].unit};
        }
        MathValue out;
        if (!applyMathFunction(name, keyword, args, lenient_, out)) return fail();
        if (negate) out.v = -out.v;
        return out;
    }
};

}  // namespace htmlayout::css
