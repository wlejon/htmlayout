#include "css/check.h"

#include "../from_chars_compat.h"
#include "css/calc_text.h"
#include "css/color.h"
#include "css/custom_values.h"
#include "css/font_design.h"
#include "css/font_rules.h"
#include "css/font_variants.h"
#include "css/math_functions.h"
#include "css/properties.h"
#include "css/ratio.h"
#include "css/shorthand_internal.h"
#include "css/text_values.h"
#include "css/value_functions.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <initializer_list>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace htmlayout::css {

namespace {

using Words = std::vector<std::string_view>;

// What painting and the engine read that knownProperties() has no default for.
constexpr std::string_view kAlsoRead[] = {
    "backdrop-filter", "caret-color", "scrollbar-color", "scrollbar-width", "background-attachment", "list-style-image",
    "color-interpolation-filters", "flood-color", "flood-opacity", "lighting-color",
};
// Properties of CSS whose absence nobody sees: hints, printing, and what
// asks for the look or the behaviour there is anyway.
constexpr std::string_view kMissedByNobody[] = {
    "all", "clip", "touch-action", "print-color-adjust", "color-adjust", "text-rendering", "text-size-adjust",
    "font-smooth", "page", "page-break-before", "page-break-after",
    "page-break-inside", "speak", "string-set", "bookmark-level", "bookmark-label", "bookmark-state",
    "contain-intrinsic-size", "contain-intrinsic-width", "contain-intrinsic-height", "overflow-anchor", "shape-rendering",
    "vector-effect", "color-rendering",
};

Words split(std::string_view s) {
    Words out;
    size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && s[i] == ' ') ++i;
        const size_t from = i;
        while (i < s.size() && s[i] != ' ') ++i;
        if (i > from) out.push_back(s.substr(from, i - from));
    }
    return out;
}

// The properties whose value is one of a few words, and the words.
const std::unordered_map<std::string_view, Words>& keywordProperties() {
    static const std::unordered_map<std::string_view, Words> table = [] {
        std::unordered_map<std::string_view, Words> t;
        const auto put = [&](std::string_view names, std::string_view words) {
            for (std::string_view n : split(names)) t[n] = split(words);
        };
        put("display",
            "none block inline inline-block flex inline-flex grid inline-grid contents list-item flow-root run-in "
            "table inline-table table-row table-cell table-caption table-row-group table-header-group "
            "table-footer-group table-column table-column-group ruby ruby-base ruby-text ruby-base-container "
            "ruby-text-container math flow subgrid");
        put("scroll-behavior", "auto smooth");
        put("appearance", "auto none button checkbox listbox menulist menulist-button meter progress-bar push-button radio "
                          "searchfield slider-horizontal square-button textarea textfield base-select");
        put("scroll-snap-stop", "normal always");
        put("position", "static relative absolute fixed sticky");
        put("float", "none left right inline-start inline-end footnote");
        put("clear", "none left right both inline-start inline-end");
        put("visibility", "visible hidden collapse");
        put("overflow-x overflow-y", "visible hidden clip scroll auto overlay");
        put("box-sizing", "content-box border-box");
        put("flex-direction", "row row-reverse column column-reverse");
        put("flex-wrap", "nowrap wrap wrap-reverse balance");
        put("text-align", "start end left right center justify match-parent justify-all");
        put("text-transform", "none capitalize uppercase lowercase full-width full-size-kana math-auto");
        put("border-top-style border-right-style border-bottom-style border-left-style column-rule-style",
            "none hidden dotted dashed solid double groove ridge inset outset");
        put("outline-style", "auto none dotted dashed solid double groove ridge inset outset");
        put("text-decoration-style", "solid double dotted dashed wavy");
        put("word-break", "normal break-all keep-all break-word auto-phrase manual");
        put("hyphens", "none manual auto");
        put("math-style math-shift", "normal compact");
        put("line-break", "auto loose normal strict anywhere");
        put("text-decoration-skip-ink", "auto none all");
        put("overflow-wrap word-wrap","normal break-word anywhere");
        put("object-fit", "fill contain cover none scale-down");
        put("pointer-events",
            "auto none visiblepainted visiblefill visiblestroke visible painted fill stroke all bounding-box");
        put("user-select", "auto none text all contain element");
        put("border-collapse", "collapse separate");
        put("table-layout", "auto fixed");
        put("caption-side", "top bottom block-start block-end inline-start inline-end");
        put("empty-cells", "show hide");
        put("direction", "ltr rtl");
        put("writing-mode", "horizontal-tb vertical-rl vertical-lr sideways-rl sideways-lr lr rl tb lr-tb rl-tb tb-rl");
        put("isolation", "auto isolate");
        put("backface-visibility", "visible hidden");
        put("transform-style", "flat preserve-3d");
        put("list-style-position", "inside outside");
        put("resize", "none both horizontal vertical block inline");
        put("font-kerning", "auto normal none");
        put("font-optical-sizing", "auto none");
        put("column-fill", "auto balance balance-all");
        put("column-span", "none all auto");
        put("break-before break-after",
            "auto avoid always all avoid-page page left right recto verso avoid-column column avoid-region region");
        put("break-inside", "auto avoid avoid-page avoid-column avoid-region");
        put("box-decoration-break", "slice clone");
        put("field-sizing", "fixed content");
        put("interpolate-size", "numeric-only allow-keywords");
        put("scrollbar-gutter", "auto stable");
        put("scroll-target-group", "none auto");
        put("scroll-marker-group", "none before after");
        put("overlay", "none auto");
        put("image-rendering", "auto smooth high-quality crisp-edges pixelated optimizespeed optimizequality");
        put("content-visibility", "visible auto hidden");
        put("container-type", "normal size inline-size scroll-state");
        put("position-try-order", "normal most-width most-height most-block-size most-inline-size");
        put("mask-type mask-border-mode", "luminance alpha");
        put("overscroll-behavior-x overscroll-behavior-y", "auto contain none chain");
        put("text-anchor", "start middle end");
        put("fill-rule clip-rule", "nonzero evenodd");
        put("stroke-linecap", "butt round square");
        put("stroke-linejoin", "miter miter-clip round bevel arcs");
        put("vector-effect", "none non-scaling-stroke");
        put("color-interpolation color-interpolation-filters", "auto srgb linearrgb");
        put("shape-rendering", "auto optimizespeed crispedges geometricprecision");
        put("text-rendering", "auto optimizespeed optimizelegibility geometricprecision");
        put("dominant-baseline", "auto text-bottom alphabetic ideographic middle central mathematical hanging text-top "
                                 "text-before-edge text-after-edge");
        return t;
    }();
    return table;
}

// A colour by CSS's rules. The system's names and what depends on the element
// are resolved later than a parse; and a mix of colours is checked by its parts then.
bool isColor(std::string_view v) {
    if (v.starts_with("#"))
        return (v.size() == 4 || v.size() == 5 || v.size() == 7 || v.size() == 9) &&
               std::all_of(v.begin() + 1, v.end(), [](unsigned char c) { return std::isxdigit(c) != 0; });
    static const std::unordered_set<std::string_view> later = {
        "currentcolor", "transparent", "accentcolor", "accentcolortext", "activetext", "buttonborder", "buttonface",
        "buttontext", "canvas", "canvastext", "field", "fieldtext", "graytext", "highlight", "highlighttext", "linktext",
        "mark", "marktext", "selecteditem", "selecteditemtext", "visitedtext"};
    if (later.count(v)) return true;
    if (v.starts_with("color-mix(") || v.starts_with("light-dark(") || v.starts_with("contrast-color(")) return true;
    if (v.find("from ") != std::string_view::npos || v.find("calc(") != std::string_view::npos) return true;
    Color c;
    return tryParseColor(std::string(v), c);
}

const std::unordered_set<std::string_view>& colorProperties() {
    static const std::unordered_set<std::string_view> set = {
        "color", "background-color", "border-top-color", "border-right-color", "border-bottom-color",
        "border-left-color", "column-rule-color", "text-decoration-color", "stop-color",
        "text-emphasis-color",
    };
    return set;
}

// Lengths, and the words each takes besides.
const std::unordered_map<std::string_view, Words>& lengthProperties() {
    static const std::unordered_map<std::string_view, Words> table = [] {
        std::unordered_map<std::string_view, Words> t;
        const auto put = [&](std::string_view names, std::string_view words) {
            for (std::string_view n : split(names)) t[n] = split(words);
        };
        const std::string_view size =
            "auto none min-content max-content fit-content stretch contain intrinsic min-intrinsic content";
        put("width height min-width min-height max-width max-height flex-basis", size);
        put("top right bottom left margin-top margin-right margin-bottom margin-left", "auto");
        put("padding-top padding-right padding-bottom padding-left text-indent outline-offset", "");
        put("border-top-width border-right-width border-bottom-width border-left-width outline-width column-rule-width",
            "thin medium thick");
        put("row-gap column-gap letter-spacing word-spacing", "normal");
        put("cx cy r x y", "");
        put("rx ry", "auto");
        put("column-width", "auto");
        put("font-size",
            "xx-small x-small small medium large x-large xx-large xxx-large smaller larger math");
        return t;
    }();
    return table;
}

// The shorthands each word of which is a value of one longhand, and how many
// words they take. The logical names of a longhand are kept as shorthands.
struct EachWord {
    std::string_view longhand;
    uint8_t most;
};
const std::unordered_map<std::string_view, EachWord>& eachWordOf() {
    static const std::unordered_map<std::string_view, EachWord> table = [] {
        std::unordered_map<std::string_view, EachWord> t = {
            {"margin", {"margin-top", 4}}, {"padding", {"padding-top", 4}}, {"inset", {"top", 4}}, {"gap", {"row-gap", 2}},
            {"border-width", {"border-top-width", 4}}, {"border-style", {"border-top-style", 4}},
            {"border-color", {"border-top-color", 4}}, {"overflow", {"overflow-x", 2}},
            {"block-size", {"height", 1}}, {"inline-size", {"width", 1}},
            {"min-block-size", {"min-height", 1}}, {"min-inline-size", {"min-width", 1}},
            {"max-block-size", {"max-height", 1}}, {"max-inline-size", {"max-width", 1}},
        };
        const auto axes = [&t](std::string_view longhand, std::initializer_list<std::string_view> both,
                               std::initializer_list<std::string_view> sides) {
            for (std::string_view n : both) t[n] = {longhand, 2};
            for (std::string_view n : sides) t[n] = {longhand, 1};
        };
        axes("top", {"inset-block", "inset-inline"},
             {"inset-block-start", "inset-block-end", "inset-inline-start", "inset-inline-end"});
        axes("margin-top", {"margin-block", "margin-inline"},
             {"margin-block-start", "margin-block-end", "margin-inline-start", "margin-inline-end"});
        axes("padding-top", {"padding-block", "padding-inline"},
             {"padding-block-start", "padding-block-end", "padding-inline-start", "padding-inline-end"});
        return t;
    }();
    return table;
}

std::string lower(std::string_view s);

bool isUnit(std::string_view unit) { return isLengthUnit(unit); }

bool has(const Words& words, std::string_view w) { return std::find(words.begin(), words.end(), w) != words.end(); }

// What is known of a property, found once for each declaration parsed.
struct Property {
    enum class Takes : uint8_t { Anything, Words, Color, ColorOrAuto, Length } takes = Takes::Anything;
    const Words* words = nullptr;  // the words of Words, and those Length takes besides
    bool shorthand = false;
    const Property* each = nullptr;  // a shorthand's each word is a value of this longhand
    uint8_t mostWords = 0;           // and how many of them there may be
    bool wordsTogether = false;      // several of Words, or a word and a length, make a value
};

const Property* find(std::string_view p) {
    static const std::unordered_map<std::string_view, Property> table = [] {
        std::unordered_map<std::string_view, Property> t;
        for (const PropertyDef& def : knownProperties()) t[def.name];
        for (std::string_view n : kAlsoRead) t[n];
        for (std::string_view n : kMissedByNobody) t[n];
        for (const auto& [name, words] : keywordProperties()) t[name] = {Property::Takes::Words, &words};
        for (const auto& [name, words] : lengthProperties()) t[name] = {Property::Takes::Length, &words};
        for (std::string_view n : colorProperties()) t[n].takes = Property::Takes::Color;
        for (std::string_view n : {"outline-color", "caret-color", "accent-color"}) t[n].takes = Property::Takes::ColorOrAuto;
        for (std::string_view n : shorthandProperties()) {
            t[n].shorthand = true;
            if (const auto e = eachWordOf().find(n); e != eachWordOf().end()) {
                const Property* longhand = &t[e->second.longhand];
                t[n].each = longhand;
                t[n].mostWords = e->second.most;
            }
        }
        for (std::string_view n : {"display", "scrollbar-gutter", "container-type", "scroll-marker-group", "text-indent"})
            t[n].wordsTogether = true;
        return t;
    }();
    auto it = table.find(p);
    if (it == table.end()) it = table.find(aliasedProperty(p));
    return it == table.end() ? nullptr : &it->second;
}

bool isLength(std::string_view v) {
    double n = 0;
    if (!v.empty() && v.front() == '+') v.remove_prefix(1);
    const auto [end, ec] = htmlayout::from_chars_fp(v.data(), v.data() + v.size(), n);
    if (ec != std::errc()) return false;
    const std::string_view unit(end, static_cast<size_t>(v.data() + v.size() - end));
    return unit.empty() ? n == 0.0 : unit == "px" || unit == "%" || isUnit(unit);
}

bool longhandTakes(const Property& p, std::string_view v) {
    if (p.takes == Property::Takes::Anything || v.empty()) return true;
    if (v.front() == '-' && v.size() > 1 && std::isalpha(static_cast<unsigned char>(v[1]))) return true;  // prefixed
    switch (p.takes) {
        case Property::Takes::Words:
            // Two words are another syntax (`display: block flow`).
            return has(*p.words, v) || (p.wordsTogether && v.find(' ') != std::string_view::npos);
        case Property::Takes::ColorOrAuto:
            if (v == "auto" || v == "invert") return true;
            [[fallthrough]];
        case Property::Takes::Color:
            return isColor(v);
        case Property::Takes::Length:
            if (v.find('(') != std::string_view::npos) {
                // A calculation that comes to a plain number, an angle or a
                // time is no length.
                if (!isMathFunctionName(v.substr(0, v.find('('))) || topLevelParts(v, ' ').size() != 1) return true;
                std::string text(v);
                std::vector<CalcType> types;
                if (simplifyCalculations(text, &types) != CalcState::Good) return true;
                return types.size() == 1 && (types[0] == CalcType::Length || types[0] == CalcType::Percent ||
                                             types[0] == CalcType::LengthPercent);
            }
            return isLength(v) || has(*p.words, v) || (p.wordsTogether && v.find(' ') != std::string_view::npos);
        case Property::Takes::Anything: break;
    }
    return true;
}

// Whether every calculation in `v` is well formed and, for the few properties
// that take one kind of number everywhere, of that kind. Names in one mean
// something in a relative colour and in calc-size() alone.
bool calculationsHold(std::string_view p, std::string_view v) {
    if (v.find('(') == std::string_view::npos || hasValueFunctions(v)) return true;
    std::string text(v);
    std::vector<CalcType> types;
    switch (simplifyCalculations(text, &types)) {
        case CalcState::Bad: return false;
        case CalcState::Named: {
            const std::string low = lower(v);
            return low.find("from ") != std::string::npos || low.find("calc-size(") != std::string::npos;
        }
        case CalcState::Good: break;
        default: return true;
    }
    const auto all = [&](CalcType one, CalcType other) {
        return std::all_of(types.begin(), types.end(), [&](CalcType t) { return t == one || t == other; });
    };
    if (p == "opacity") return all(CalcType::Number, CalcType::Percent);
    if (p == "rotate") return all(CalcType::Angle, CalcType::Number);
    if (p == "transition-duration" || p == "transition-delay" || p == "animation-duration" || p == "animation-delay")
        return all(CalcType::Time, CalcType::Time);
    return true;
}

// SVG's painting properties, whose lengths may be plain numbers.
enum class SvgValue : uint8_t { Paint, Alpha, Number, Length, WidthLike, Dashes, Marker, Order, OneWord };

const std::unordered_map<std::string_view, SvgValue>& svgProperties() {
    static const std::unordered_map<std::string_view, SvgValue> table = {
        {"fill", SvgValue::Paint}, {"stroke", SvgValue::Paint},
        {"fill-opacity", SvgValue::Alpha}, {"stroke-opacity", SvgValue::Alpha},
        {"stop-opacity", SvgValue::Alpha}, {"flood-opacity", SvgValue::Alpha},
        {"stroke-miterlimit", SvgValue::Number}, {"stroke-dashoffset", SvgValue::Length},
        {"stroke-width", SvgValue::WidthLike}, {"stroke-dasharray", SvgValue::Dashes},
        {"marker", SvgValue::Marker}, {"marker-start", SvgValue::Marker},
        {"marker-mid", SvgValue::Marker}, {"marker-end", SvgValue::Marker},
        {"paint-order", SvgValue::Order},
        {"fill-rule", SvgValue::OneWord}, {"clip-rule", SvgValue::OneWord}, {"stroke-linecap", SvgValue::OneWord},
        {"stroke-linejoin", SvgValue::OneWord}, {"text-anchor", SvgValue::OneWord}, {"vector-effect", SvgValue::OneWord},
        {"color-interpolation", SvgValue::OneWord}, {"color-interpolation-filters", SvgValue::OneWord},
        {"shape-rendering", SvgValue::OneWord}, {"text-rendering", SvgValue::OneWord},
        {"dominant-baseline", SvgValue::OneWord}, {"image-rendering", SvgValue::OneWord},
    };
    return table;
}

// A number, and what comes after it as `unit`.
bool isNumberWith(std::string_view v, std::string_view& unit, double& n) {
    if (!v.empty() && v.front() == '+') v.remove_prefix(1);
    const auto [end, ec] = htmlayout::from_chars_fp(v.data(), v.data() + v.size(), n);
    if (ec != std::errc() || end == v.data() || end[-1] == '.') return false;
    unit = std::string_view(end, static_cast<size_t>(v.data() + v.size() - end));
    return true;
}

bool svgTakes(std::string_view p, SvgValue takes, std::string_view v) {
    if (v.empty()) return true;
    if (v.front() == '-' && v.size() > 1 && std::isalpha(static_cast<unsigned char>(v[1]))) return true;  // prefixed
    std::string_view unit;
    double n = 0;
    // A url(...) at the start is taken off, and the space after it.
    const auto takeUrl = [&v] {
        if (!v.starts_with("url(")) return false;
        const char quote = v.size() > 4 && (v[4] == '"' || v[4] == '\'') ? v[4] : 0;
        size_t end = quote ? v.find(quote, 5) : 4;
        if (end != std::string_view::npos) end = v.find(')', end);
        v.remove_prefix(end == std::string_view::npos ? v.size() : end + 1);
        while (!v.empty() && v.front() == ' ') v.remove_prefix(1);
        return true;
    };
    const auto length = [&](std::string_view w, bool negative) {
        if (w.find('(') != std::string_view::npos) return true;
        return isNumberWith(w, unit, n) && (unit.empty() || isUnit(unit)) && (negative || n >= 0);
    };
    switch (takes) {
        case SvgValue::Paint: {
            const bool server = takeUrl();
            if (server && v.empty()) return true;
            return v == "none" || (!server && (v == "context-fill" || v == "context-stroke")) || isColor(v);
        }
        case SvgValue::Alpha:
            return v.find('(') != std::string_view::npos || (isNumberWith(v, unit, n) && (unit.empty() || unit == "%"));
        case SvgValue::Number:
            return v.find('(') != std::string_view::npos || (isNumberWith(v, unit, n) && unit.empty() && n >= 0);
        case SvgValue::Length: return length(v, true);
        case SvgValue::WidthLike: return length(v, false);
        case SvgValue::Dashes: {
            if (v == "none" || v.find('(') != std::string_view::npos) return true;
            for (size_t i = 0; (i = v.find_first_not_of(" ,\t\n\r\f", i)) != std::string_view::npos;) {
                const size_t end = std::min(v.find_first_of(" ,\t\n\r\f", i), v.size());
                if (!length(v.substr(i, end - i), false)) return false;
                i = end;
            }
            return true;
        }
        case SvgValue::Marker: return v == "none" || (takeUrl() && v.empty());
        case SvgValue::Order: {
            if (v == "normal") return true;
            const Words words = split(v);
            for (size_t i = 0; i < words.size(); ++i) {
                if (words[i] != "fill" && words[i] != "stroke" && words[i] != "markers") return false;
                for (size_t j = 0; j < i; ++j)
                    if (words[i] == words[j]) return false;
            }
            return true;
        }
        case SvgValue::OneWord: {
            const auto it = keywordProperties().find(p);
            return it == keywordProperties().end() || has(it->second, v);
        }
    }
    return true;
}

// math-depth: `auto-add`, an integer, or `add()` of one.
bool isMathDepth(std::string_view v) {
    if (v == "auto-add") return true;
    if (v.starts_with("add(") && v.ends_with(")")) v = v.substr(4, v.size() - 5);
    while (!v.empty() && v.front() == ' ') v.remove_prefix(1);
    while (!v.empty() && v.back() == ' ') v.remove_suffix(1);
    if (!v.empty() && (v.front() == '-' || v.front() == '+')) v.remove_prefix(1);
    return !v.empty() && std::all_of(v.begin(), v.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
}

std::string lower(std::string_view s) {
    const size_t from = s.find_first_not_of(" \t\n\r\f");
    if (from == std::string_view::npos) return {};
    std::string out(s.substr(from, s.find_last_not_of(" \t\n\r\f") - from + 1));
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

// How many letters apart, a swap of two neighbours counting as one; more than
// `most` is told as `most` + 1.
int apart(std::string_view a, std::string_view b, int most) {
    if (std::abs(static_cast<int>(a.size()) - static_cast<int>(b.size())) > most) return most + 1;
    std::vector<int> two(b.size() + 1), one(b.size() + 1), now(b.size() + 1);
    for (size_t j = 0; j <= b.size(); ++j) one[j] = static_cast<int>(j);
    for (size_t i = 1; i <= a.size(); ++i) {
        now[0] = static_cast<int>(i);
        for (size_t j = 1; j <= b.size(); ++j) {
            now[j] = std::min({one[j] + 1, now[j - 1] + 1, one[j - 1] + (a[i - 1] != b[j - 1])});
            if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1]) now[j] = std::min(now[j], two[j - 2] + 1);
        }
        std::swap(two, one);
        std::swap(one, now);
    }
    return std::min(one[b.size()], most + 1);
}

template <class Range, class Name>
std::string nearestOf(std::string_view to, const Range& range, Name name) {
    int best = to.size() < 5 ? 2 : 3;  // one letter off in a short word, two in a longer
    std::string found;
    for (const auto& r : range) {
        const std::string_view n = name(r);
        const int d = apart(to, n, best - 1);
        if (d > 0 && d < best) {
            best = d;
            found = std::string(n);
        }
    }
    return found;
}

bool isWideKeyword(std::string_view v) {
    return v == "inherit" || v == "initial" || v == "unset" || v == "revert" || v == "revert-layer" || v == "revert-rule";
}

}  // namespace

bool isLengthUnit(std::string_view unit) {
    static const std::unordered_set<std::string_view> units = {
        // Those css/length.cpp resolves.
        "%", "px", "em", "rem", "ex", "ch", "vw", "vh", "vi", "vb", "vmin", "vmax", "svw", "svh", "svi", "svb", "svmin",
        "svmax", "lvw", "lvh", "lvi", "lvb", "lvmin", "lvmax", "dvw", "dvh", "dvi", "dvb", "dvmin", "dvmax", "cm", "mm",
        "q", "in", "pc", "pt"};
    return units.count(unit) != 0;
}

bool isReadProperty(std::string_view p) {
    return find(p) && std::find(std::begin(kMissedByNobody), std::end(kMissedByNobody), p) == std::end(kMissedByNobody);
}

DeclarationProblem checkDeclaration(std::string_view property, std::string_view value) {
    if (property == "--" || !referencesHold(value)) return DeclarationProblem::BadValue;
    if (property.starts_with("--")) return DeclarationProblem::None;
    const std::string p = lower(property);
    const Property* known = find(p);
    if (!known) return p.starts_with('-') ? DeclarationProblem::None : DeclarationProblem::UnknownProperty;
    if (!calculationsHold(p, value)) return DeclarationProblem::BadValue;
    if (isTextProperty(p))
        return hasValueFunctions(value) || textValue(p, value) ? DeclarationProblem::None : DeclarationProblem::BadValue;
    if (p.starts_with("font-variant") || p.starts_with("font-synthesis")) {
        const std::string v = lower(trimmed(value));
        if (hasValueFunctions(value) || isWideKeyword(v)) return DeclarationProblem::None;
        const bool takes = known->shorthand ? !expandShorthand(p, std::string(value)).empty() : isFontVariantValue(p, value);
        return takes ? DeclarationProblem::None : DeclarationProblem::BadValue;
    }
    if (p == "font-stretch" || p == "font-width" || p == "font-variation-settings" || p == "font-size-adjust" ||
        p == "font-palette") {
        const std::string v = lower(trimmed(value));
        if (hasValueFunctions(value) || isWideKeyword(v)) return DeclarationProblem::None;
        FontAxes axes;
        const bool takes = p == "font-variation-settings" ? parseFontVariations(value, axes)
                           : p == "font-size-adjust"      ? parseFontSizeAdjust(value).has_value()
                           : p == "font-palette"          ? isFontPalette(value)
                                                          : fontStretchOf(value).has_value();
        return takes ? DeclarationProblem::None : DeclarationProblem::BadValue;
    }
    const bool mathDepth = p == "math-depth", flexLonghand = isFlexLonghand(p);
    const auto svg = svgProperties().find(p);
    const bool isSvg = svg != svgProperties().end(), aspectRatio = p == "aspect-ratio", zIndex = p == "z-index";
    if (known->takes == Property::Takes::Anything && !known->shorthand && !mathDepth && !flexLonghand && !isSvg &&
        !aspectRatio && !zIndex)
        return DeclarationProblem::None;
    if (hasValueFunctions(value)) return DeclarationProblem::None;
    const std::string v = lower(value);
    if (isWideKeyword(v)) return DeclarationProblem::None;
    // CSS GCPM 3's running elements, which only a consumer with pages places.
    if (p == "position" && v.starts_with("running(") && v.ends_with(")")) return DeclarationProblem::None;
    if (isSvg) return svgTakes(p, svg->second, v) ? DeclarationProblem::None : DeclarationProblem::BadValue;
    if (mathDepth) return isMathDepth(v) ? DeclarationProblem::None : DeclarationProblem::BadValue;
    if (flexLonghand) return flexLonghandTakes(p, v) ? DeclarationProblem::None : DeclarationProblem::BadValue;
    if (zIndex) return v == "auto" || isFlexNumber(v, true) ? DeclarationProblem::None : DeclarationProblem::BadValue;
    if (aspectRatio) {
        AspectRatioValue ratio;
        return parseAspectRatioValue(v, ratio) ? DeclarationProblem::None : DeclarationProblem::BadValue;
    }
    if (known->shorthand) {
        if (known->each && (known->each->takes == Property::Takes::Length || v.find('(') == std::string::npos)) {
            size_t count = 0;
            for (std::string_view word : topLevelParts(v, ' ')) {
                word = trimmed(word);
                if (word.empty()) continue;
                if (++count > known->mostWords || !longhandTakes(*known->each, word)) return DeclarationProblem::BadValue;
            }
        }
        if ((p == "line-clamp" || isFlexShorthand(p) || isGridShorthand(p)) && !v.empty() && expandShorthand(p, v).empty())
            return DeclarationProblem::BadValue;
        return DeclarationProblem::None;
    }
    return longhandTakes(*known, v) ? DeclarationProblem::None : DeclarationProblem::BadValue;
}

std::string nearestDeclaration(std::string_view property, std::string_view value) {
    const std::string p = lower(property), v = lower(value);
    if (!find(p)) {
        static const std::vector<std::string> names = [] {
            std::vector<std::string> out;
            for (const PropertyDef& def : knownProperties()) out.push_back(def.name);
            for (std::string_view n : {"margin", "padding", "inset", "border", "border-top", "border-right", "border-bottom",
                                       "border-left", "border-width", "border-style", "border-color", "flex", "flex-flow",
                                       "background", "font", "list-style", "columns", "column-rule", "container", "grid-template"})
                out.emplace_back(n);
            return out;
        }();
        return nearestOf(p, names, [](const std::string& s) { return std::string_view(s); });
    }
    const auto k = keywordProperties().find(p);
    if (k == keywordProperties().end()) return {};
    return nearestOf(v, k->second, [](std::string_view s) { return s; });
}

}  // namespace htmlayout::css
