#include "css/length.h"
#include "../from_chars_compat.h"
#include "css/math_functions.h"
#include "css/math_parser.h"
#include "css/units.h"
#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>

namespace htmlayout::css {

// Current viewport for vw/vh/vmin/vmax resolution, set by layoutTree() before each
// pass. Thread-local so concurrent layout passes on separate documents/threads do
// not race on viewport dimensions. 0 means "unknown".
static thread_local float g_viewportWidth = 0.0f;
static thread_local float g_viewportHeight = 0.0f;

// Root element (<html>) font-size, used to resolve rem units. Threaded the same
// thread-local way as the viewport since rem, like vw/vh, needs a document-global
// reference the per-site resolver has no node to reach. Defaults to 16 (the
// initial font-size) until layoutTree() sets the real root size.
static thread_local float g_rootFontSize = 16.0f;

// ch and ex are font-metric units: 1ch is the advance of "0" in the element's
// font, 1ex its x-height. Both depend on the font family AND size, which vary
// per element, so they can't be a once-per-pass global like the viewport. Layout
// sets this thread-local context (absolute px for the element's current font) right
// before it resolves that element's own lengths. 0 means "unset" — the resolver then
// falls back to the CSS-defined 0.5em approximation so callers without a font in hand
// (intrinsic-width probes, standalone resolveLength) keep working.
static thread_local float g_chPx = 0.0f;
static thread_local float g_exPx = 0.0f;

void setLengthViewport(float width, float height) {
    g_viewportWidth = width;
    g_viewportHeight = height;
}

void setLengthRootFontSize(float px) {
    g_rootFontSize = (px > 0.0f) ? px : 16.0f;
}

void setLengthFontMetrics(float chPx, float exPx) {
    g_chPx = chPx;
    g_exPx = exPx;
}

// The units of the element's line, font and query container, for a value they
// were not taken out of when its style was computed (css/units.h): by the
// usual proportions of a font, and with the viewport for the container.
static float elementUnitInPx(float num, std::string_view unit, float vw, float vh, float fontSize) {
    if (unit.size() > 2 && (unit[0] == 'c' || unit[0] == 'C') && (unit[1] == 'q' || unit[1] == 'Q')) {
        const char axis = static_cast<char>(unit[2] | 0x20);
        if (unit.size() == 3) return num * (axis == 'w' || axis == 'i' ? vw : vh) / 100.0f;
        return num * ((unit[3] | 0x20) == 'i' ? std::min(vw, vh) : std::max(vw, vh)) / 100.0f;
    }
    if (unit.size() > 2 && (unit[0] == 'r' || unit[0] == 'R')) {
        unit.remove_prefix(1);
        fontSize = g_rootFontSize;
    }
    switch (unit[0] | 0x20) {
        case 'l': return num * fontSize * 1.2f;
        case 'i': return num * fontSize;
        case 'c': return num * fontSize * ((unit[1] | 0x20) == 'a' ? 0.7f : 0.5f);
        default: return num * fontSize * 0.5f;
    }
}

// `num` of `unit`, in px; a unit it does not know leaves the number as it is.
static float lengthInPx(float num, std::string_view unit, float referenceSize, float fontSize) {
    // The small, large and dynamic viewports are the one there is: no bar of
    // the browser's own comes and goes over it.
    if (unit.size() >= 3 && unit[1] == 'v' && (unit[0] == 'd' || unit[0] == 's' || unit[0] == 'l')) unit.remove_prefix(1);
    // Viewport units resolve against the real viewport (set by layoutTree). When a
    // viewport dimension is unknown (0), fall back to the percentage reference.
    const auto vwRef = [&] { return g_viewportWidth  > 0.0f ? g_viewportWidth  : referenceSize; };
    const auto vhRef = [&] { return g_viewportHeight > 0.0f ? g_viewportHeight : referenceSize; };

    // Dispatched on length first, so `px` — far and away the common case — is
    // reached in one compare instead of walking past thirteen others.
    switch (unit.size()) {
    case 0:
        return num;
    case 1:
        if (unit[0] == '%') return num * referenceSize / 100.0f;
        if (unit[0] == 'Q' || unit[0] == 'q') return num * 96.0f / 101.6f;
        break;
    case 2:
        if (unit == "px") return num;
        if (unit == "em") return num * fontSize;
        if (unit == "vw") return num * vwRef() / 100.0f;
        if (unit == "vh") return num * vhRef() / 100.0f;
        if (unit == "vi") return num * vwRef() / 100.0f;
        if (unit == "vb") return num * vhRef() / 100.0f;
        if (unit == "pt") return num * 96.0f / 72.0f;
        if (unit == "ch") return num * (g_chPx > 0.0f ? g_chPx : fontSize * 0.5f);
        if (unit == "ex") return num * (g_exPx > 0.0f ? g_exPx : fontSize * 0.5f);
        if (unit == "cm") return num * 96.0f / 2.54f;
        if (unit == "mm") return num * 96.0f / 25.4f;
        if (unit == "in") return num * 96.0f;
        if (unit == "pc") return num * 96.0f / 6.0f;
        break;
    case 3:
        if (unit == "rem") return num * g_rootFontSize;
        break;
    case 4:
        if (unit == "vmin") return num * std::min(vwRef(), vhRef()) / 100.0f;
        if (unit == "vmax") return num * std::max(vwRef(), vhRef()) / 100.0f;
        break;
    default:
        break;
    }

    // Rare from here on: a unit written in capitals, or one of the element's.
    const bool capitals = std::any_of(unit.begin(), unit.end(), [](char c) { return c >= 'A' && c <= 'Z'; });
    if (capitals && unit.size() <= 6) {
        char small[6];
        std::transform(unit.begin(), unit.end(), small,
                       [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
        return lengthInPx(num, std::string_view(small, unit.size()), referenceSize, fontSize);
    }
    if (isElementUnit(unit)) return elementUnitInPx(num, unit, vwRef(), vhRef(), fontSize);
    return num;
}

// Callers screen out the keywords before calling this, and from_chars rejects
// them anyway (falling through to the thin/medium/thick ladder, which returns 0
// for them) — so re-testing them here would just be a second round of
// strlen-per-literal on the hottest path in layout.
float resolveSingleLength(const std::string& value, float referenceSize, float fontSize) {
    if (value.empty()) return 0.0f;

    const char* begin = value.data();
    const char* end = begin + value.size();
    float num = 0.0f;

    auto [ptr, ec] = htmlayout::from_chars_fp(begin, end, num);
    if (ec != std::errc()) {
        if (value == "thin") return 1.0f;
        if (value == "medium") return 3.0f;
        if (value == "thick") return 5.0f;
        return 0.0f;
    }
    // The unit is a view of the tail, not a copy of it: this runs on every length
    // of every node of every pass.
    return lengthInPx(num, std::string_view(ptr, static_cast<size_t>(end - ptr)), referenceSize, fontSize);
}

float evalLengthCalc(const std::string& expr, float referenceSize, float fontSize) {
    const auto resolve = [&](double n, std::string_view unit, MathValue& out) {
        if (unit.empty()) out = {n, {}};
        else if (unit == "deg") out = {n, "deg"};
        else out = {static_cast<double>(lengthInPx(static_cast<float>(n), unit, referenceSize, fontSize)), "px"};
        return true;
    };
    MathParser parser(std::string_view(expr), resolve, /*lenient=*/true);
    const float result = static_cast<float>(parser.parse().v);
    if (!std::isfinite(result)) return 0.0f;
    return std::clamp(result, -1e7f, 1e7f);
}

bool isLengthMathFunction(std::string_view v) {
    // Every length resolution asks this, and almost every one of them is a plain
    // `16px`. A math function is `name(...)`, so a value that doesn't end in ')'
    // cannot be one — check that first and the common case leaves after a single
    // byte compare.
    if (v.size() < 5 || v.back() != ')') return false;
    const size_t open = v.find('(');
    char name[16];
    if (open == 0 || open > sizeof name) return false;
    for (size_t i = 0; i < open; i++) {
        // ASCII-lower by hand: std::tolower is locale-aware, which means a
        // function call and a table lookup per character, on a path this hot.
        const char c = v[i];
        name[i] = c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    }
    return isMathFunctionName(std::string_view(name, open));
}

} // namespace htmlayout::css
