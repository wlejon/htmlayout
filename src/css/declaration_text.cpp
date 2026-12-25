#include "css/declaration_text.h"

#include "css/check.h"
#include "css/math_functions.h"
#include "css/text_values.h"
#include "css/value_functions.h"

#include <algorithm>
#include <cstddef>
#include <utility>

namespace htmlayout::css {

namespace {

bool isCapital(char c) { return c >= 'A' && c <= 'Z'; }
char lowerOf(char c) { return isCapital(c) ? static_cast<char>(c - 'A' + 'a') : c; }
bool hasCapital(std::string_view s) { return std::any_of(s.begin(), s.end(), isCapital); }
bool isNameChar(char c) {
    return (c >= 'a' && c <= 'z') || isCapital(c) || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '\\' ||
           static_cast<unsigned char>(c) >= 0x80;
}

// Whether a value of `p` may hold a name whose letters' case counts.
bool takesNames(std::string_view p) {
    if (p == "font" || p == "content" || p == "will-change" || p == "timeline-scope" || p == "page" || p == "string-set")
        return true;
    for (std::string_view start : {"animation", "transition", "grid", "counter-", "container", "list-style", "font-family",
                                   "font-variant", "view-transition", "anchor-", "position-anchor", "position-try",
                                   "scroll-timeline", "view-timeline"})
        if (p.starts_with(start)) return true;
    return false;
}

// The words CSS spells with a capital inside, given in lower case; empty for any other.
std::string_view inOwnSpelling(std::string_view word, bool called) {
    static constexpr std::string_view functions[] = {"translateX", "translateY", "translateZ", "scaleX", "scaleY", "scaleZ",
                                                     "rotateX", "rotateY", "rotateZ", "skewX", "skewY"};
    static constexpr std::string_view keywords[] = {"geometricPrecision", "optimizeLegibility", "optimizeSpeed", "optimizeQuality",
                                                    "crispEdges", "visiblePainted", "visibleFill", "visibleStroke", "linearRGB"};
    const auto same = [&](std::string_view s) {
        return s.size() == word.size() && std::equal(s.begin(), s.end(), word.begin(), [](char a, char b) { return lowerOf(a) == b; });
    };
    if (called) { for (std::string_view s : functions) if (same(s)) return s; }
    else for (std::string_view s : keywords) if (same(s)) return s;
    return {};
}

}  // namespace

void lowerValue(std::string_view property, std::string& value) {
    if ((!hasCapital(value) && property != "transform") || property.starts_with("--") || !isReadProperty(property) || hasValueFunctions(value)) return;
    if (takesNames(property)) {
        // The CSS-wide keywords are no names.
        std::string low = value;
        std::transform(low.begin(), low.end(), low.begin(), lowerOf);
        for (std::string_view wide : {"inherit", "initial", "unset", "revert", "revert-layer", "revert-rule", "none"})
            if (low == wide) value = low;
        return;
    }
    for (size_t i = 0; i < value.size();) {
        const char c = value[i];
        if (c == '"' || c == '\'') {
            for (++i; i < value.size() && value[i] != c; ++i)
                if (value[i] == '\\') ++i;
            ++i;
            continue;
        }
        if (!isNameChar(c)) { ++i; continue; }
        size_t end = i;
        while (end < value.size() && isNameChar(value[end])) ++end;
        const bool own = std::string_view(value).substr(i).starts_with("--");
        if (!own) std::transform(value.begin() + static_cast<std::ptrdiff_t>(i), value.begin() + static_cast<std::ptrdiff_t>(end),
                                 value.begin() + static_cast<std::ptrdiff_t>(i), lowerOf);
        if (const auto proper = inOwnSpelling(std::string_view(value).substr(i, end - i), end < value.size() && value[end] == '('); !own && !proper.empty())
            value.replace(i, end - i, proper);
        // The address of a url( ) that is not in quotes.
        if (end - i == 3 && value.compare(i, 4, "url(") == 0)
            for (++end; end < value.size() && value[end] != ')' && value[end] != '"' && value[end] != '\''; ++end)
                if (value[end] == '\\') ++end;
        i = end;
    }
}

void settleDeclaration(Declaration& d) {
    if (!d.property.starts_with("--")) {
        if (hasCapital(d.property)) std::transform(d.property.begin(), d.property.end(), d.property.begin(), lowerOf);
        lowerValue(d.property, d.value);
        foldMath(d.value);
    }
    d.problem = checkDeclaration(d.property, d.value);
    if (d.problem == DeclarationProblem::None && isTextProperty(d.property) && !hasValueFunctions(d.value))
        if (auto canonical = textValue(d.property, d.value)) d.value = std::move(*canonical);
}

}  // namespace htmlayout::css
