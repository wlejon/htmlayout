// The flex shorthands, and what the flex and alignment longhands take.
#include "css/shorthand_internal.h"

#include "../from_chars_compat.h"

#include <algorithm>
#include <cctype>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

namespace htmlayout::css {

namespace {

bool isSpace(char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; }

// Split at white space outside parentheses, in lower case.
std::vector<std::string> words(std::string_view value) {
    std::vector<std::string> out;
    std::string cur;
    int depth = 0;
    for (char c : value) {
        if (c == '(') ++depth;
        if (c == ')') --depth;
        if (isSpace(c) && depth <= 0) {
            if (!cur.empty()) out.push_back(cur);
            cur.clear();
        } else {
            cur += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

bool oneOf(std::string_view v, std::initializer_list<std::string_view> list) {
    return std::find(list.begin(), list.end(), v) != list.end();
}

bool isWide(std::string_view v) { return oneOf(v, {"inherit", "initial", "unset", "revert", "revert-layer"}); }

// A number and what follows it; false when `v` does not begin with one.
bool readNumber(std::string_view v, double& n, std::string_view& rest) {
    if (!v.empty() && v.front() == '+') v.remove_prefix(1);
    const auto [end, ec] = htmlayout::from_chars_fp(v.data(), v.data() + v.size(), n);
    if (ec != std::errc()) return false;
    rest = std::string_view(end, static_cast<size_t>(v.data() + v.size() - end));
    return true;
}

bool isMathFunction(std::string_view v) {
    const size_t open = v.find('(');
    if (open == std::string_view::npos || open == 0 || v.back() != ')') return false;
    return oneOf(v.substr(0, open),
                 {"calc", "min", "max", "clamp", "round", "mod", "rem", "sin", "cos", "tan", "asin", "acos", "atan",
                  "atan2", "pow", "sqrt", "hypot", "log", "exp", "abs", "sign", "progress", "sibling-index",
                  "sibling-count"});
}

// Whether a math function holds a length or a percentage: a digit with a unit
// after it.
bool hasDimension(std::string_view v) {
    for (size_t i = 1; i < v.size(); ++i) {
        const char before = v[i - 1];
        if (std::isdigit(static_cast<unsigned char>(before)) == 0 && before != '.') continue;
        if (v[i] == '%') return true;
        if (std::isalpha(static_cast<unsigned char>(v[i])) == 0) continue;
        const bool exponent = v[i] == 'e' && i + 1 < v.size() &&
                              (std::isdigit(static_cast<unsigned char>(v[i + 1])) != 0 || v[i + 1] == '-' || v[i + 1] == '+');
        if (!exponent) return true;
    }
    return false;
}

// `zeroAlone`: whether a bare 0 is a length here.
bool isBasisWord(std::string_view v, bool zeroAlone) {
    if (v.empty()) return false;
    if (oneOf(v, {"auto", "content", "min-content", "max-content", "fit-content", "stretch", "intrinsic",
                  "min-intrinsic", "-webkit-fill-available", "-webkit-fit-content", "-webkit-min-content",
                  "-webkit-max-content", "-moz-fit-content", "-moz-min-content", "-moz-max-content", "-moz-available"}))
        return true;
    if (isMathFunction(v)) return hasDimension(v);
    if (v.starts_with("calc-size(")) return v.back() == ')';
    if (v.starts_with("fit-content(") && v.back() == ')') {
        const auto inner = words(v.substr(12, v.size() - 13));
        double n = 0;
        std::string_view unit;
        if (inner.size() != 1) return false;
        if (isMathFunction(inner[0])) return hasDimension(inner[0]);
        return readNumber(inner[0], n, unit) && n >= 0 && (n == 0 || !unit.empty());
    }
    double n = 0;
    std::string_view unit;
    if (!readNumber(v, n, unit) || n < 0) return false;
    if (unit.empty()) return n == 0 && zeroAlone;
    return unit == "%" || std::all_of(unit.begin(), unit.end(),
                                      [](unsigned char c) { return std::isalpha(c) != 0; });
}

// The words of `flex-wrap` as serialized, or empty: `nowrap`, or `wrap` or
// `wrap-reverse` with `balance` beside it or alone.
std::string wrapOf(const std::vector<std::string>& parts) {
    if (parts.size() == 1 && parts[0] == "nowrap") return "nowrap";
    bool wrap = false, reverse = false, balance = false;
    for (const auto& p : parts) {
        if (p == "wrap" && !wrap && !reverse) wrap = true;
        else if (p == "wrap-reverse" && !wrap && !reverse) reverse = true;
        else if (p == "balance" && !balance) balance = true;
        else return {};
    }
    if (reverse) return balance ? "wrap-reverse balance" : "wrap-reverse";
    if (balance) return "balance";
    return wrap ? "wrap" : "";
}

bool isPosition(std::string_view v, bool self, bool inlineAxis) {
    return oneOf(v, {"center", "start", "end", "flex-start", "flex-end"}) ||
           (self && oneOf(v, {"self-start", "self-end", "anchor-center"})) ||
           (inlineAxis && oneOf(v, {"left", "right"}));
}

bool isAlignment(std::string_view property, const std::vector<std::string>& v) {
    const bool inlineAxis = property.starts_with("justify-");
    const bool content = property.ends_with("-content"), items = property.ends_with("-items");
    if (v.empty() || v.size() > 2) return false;
    if (v.size() == 1) {
        if (oneOf(v[0], {"normal", "stretch"}) || isPosition(v[0], !content, inlineAxis)) return true;
        if (v[0] == "baseline") return !(content && inlineAxis);
        if (content) return oneOf(v[0], {"space-between", "space-around", "space-evenly"});
        if (items) return inlineAxis && v[0] == "legacy";
        return v[0] == "auto";
    }
    if (oneOf(v[0], {"first", "last"})) return v[1] == "baseline" && !(content && inlineAxis);
    if (oneOf(v[0], {"safe", "unsafe"})) return isPosition(v[1], !content, inlineAxis);
    if (items && inlineAxis && (v[0] == "legacy" || v[1] == "legacy"))
        return oneOf(v[v[0] == "legacy" ? 1 : 0], {"left", "right", "center"});
    return false;
}

}  // namespace

bool isFlexNumber(std::string_view v, bool integer) {
    if (v.empty()) return false;
    if (isMathFunction(v)) return !hasDimension(v);
    double n = 0;
    std::string_view rest;
    if (!readNumber(v, n, rest) || !rest.empty()) return false;
    return integer ? v.find_first_of(".e") == std::string_view::npos : n >= 0;
}

bool isFlexShorthand(std::string_view p) { return p == "flex" || p == "flex-flow"; }

std::vector<ExpandedDecl> expandFlexShorthand(const std::string& property, const std::string& value) {
    const auto parts = words(value);
    if (parts.empty()) return {};
    if (property == "flex-flow") {
        if (parts.size() == 1 && isWide(parts[0])) return {{"flex-direction", parts[0]}, {"flex-wrap", parts[0]}};
        std::string direction;
        std::vector<std::string> rest;
        for (const auto& p : parts) {
            if (!oneOf(p, {"row", "row-reverse", "column", "column-reverse"})) rest.push_back(p);
            else if (direction.empty()) direction = p;
            else return {};
        }
        std::string wrap = rest.empty() ? "nowrap" : wrapOf(rest);
        if (wrap.empty()) return {};
        // `wrap row balance`: the words of one longhand stand together.
        if (rest.size() == 2 && parts.size() == 3 && parts[1] == direction) return {};
        return {{"flex-direction", direction.empty() ? "row" : direction}, {"flex-wrap", wrap}};
    }

    const auto all = [](std::string grow, std::string shrink, std::string basis) {
        return std::vector<ExpandedDecl>{{"flex-grow", std::move(grow)},
                                         {"flex-shrink", std::move(shrink)},
                                         {"flex-basis", std::move(basis)}};
    };
    if (parts.size() == 1) {
        if (isWide(parts[0])) return all(parts[0], parts[0], parts[0]);
        if (parts[0] == "none") return all("0", "0", "auto");
    }
    if (parts.size() > 3) return {};
    std::string grow, shrink, basis;
    size_t lastFactor = 0;
    for (size_t i = 0; i < parts.size(); ++i) {
        const std::string& p = parts[i];
        // A bare 0 is a factor until there are two of them.
        if (shrink.empty() && isFlexNumber(p, false)) {
            if (grow.empty()) {
                grow = p;
            } else if (lastFactor + 1 == i) {
                shrink = p;
            } else {
                return {};   // the two factors stand together
            }
            lastFactor = i;
        } else if (basis.empty() && isBasisWord(p, true)) {
            basis = p == "0" ? "0px" : p;
        } else {
            return {};
        }
    }
    return all(grow.empty() ? "1" : grow, shrink.empty() ? "1" : shrink, basis.empty() ? "0%" : basis);
}

bool isFlexLonghand(std::string_view p) {
    return p == "order" || p == "flex-grow" || p == "flex-shrink" || p == "flex-basis" || p == "flex-wrap" ||
           p == "flex-direction" || p == "align-items" || p == "align-self" || p == "align-content" ||
           p == "justify-items" || p == "justify-self" || p == "justify-content";
}

bool flexLonghandTakes(std::string_view property, std::string_view value) {
    const auto parts = words(value);
    if (parts.empty()) return true;
    if (property == "flex-wrap") return !wrapOf(parts).empty();
    if (property.starts_with("align-") || property.starts_with("justify-"))
        return parts[0].front() == '-' || isAlignment(property, parts);
    if (parts.size() != 1) return false;
    if (property == "order") return isFlexNumber(parts[0], true);
    if (property == "flex-basis") return isBasisWord(parts[0], true);
    if (property == "flex-direction") return oneOf(parts[0], {"row", "row-reverse", "column", "column-reverse"});
    return isFlexNumber(parts[0], false);
}

}  // namespace htmlayout::css
