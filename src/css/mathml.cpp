#include "css/mathml.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>

namespace htmlayout::css {

namespace {

bool is(std::string_view a, std::string_view lower) {
    if (a.size() != lower.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(a[i])) != lower[i]) return false;
    return true;
}

bool isToken(std::string_view tag) {
    return is(tag, "mi") || is(tag, "mn") || is(tag, "mo") || is(tag, "mtext") || is(tag, "ms");
}

// A mathsize as a font-size, its white space off. Words and bare numbers are
// not lengths, and give nothing.
std::string_view sizeOf(std::string_view v) {
    while (!v.empty() && std::isspace(static_cast<unsigned char>(v.front()))) v.remove_prefix(1);
    while (!v.empty() && std::isspace(static_cast<unsigned char>(v.back()))) v.remove_suffix(1);
    if (v.empty() || v == "0") return v;
    if (v.find('(') != std::string_view::npos) return v;
    const bool number = std::isdigit(static_cast<unsigned char>(v.front())) || v.front() == '.' || v.front() == '+';
    const bool unit = v.back() == '%' || std::isalpha(static_cast<unsigned char>(v.back()));
    return number && unit ? v : std::string_view{};
}

// scriptlevel's values as math-depth has them, for the levels that are used.
constexpr std::string_view kLevels[] = {"0", "1", "2", "3", "4", "5", "6", "7", "8", "9"};
constexpr std::string_view kDeeper[] = {"add(0)", "add(1)", "add(2)", "add(3)", "add(4)",
                                        "add(5)", "add(6)", "add(7)", "add(8)", "add(9)"};
constexpr std::string_view kShallower[] = {"add(0)",  "add(-1)", "add(-2)", "add(-3)", "add(-4)",
                                           "add(-5)", "add(-6)", "add(-7)", "add(-8)", "add(-9)"};

std::string_view depthOf(std::string_view level) {
    while (!level.empty() && std::isspace(static_cast<unsigned char>(level.front()))) level.remove_prefix(1);
    while (!level.empty() && std::isspace(static_cast<unsigned char>(level.back()))) level.remove_suffix(1);
    const char sign = !level.empty() && (level[0] == '+' || level[0] == '-') ? level[0] : '\0';
    if (sign) level.remove_prefix(1);
    if (level.size() != 1 || level[0] < '0' || level[0] > '9') return {};
    const size_t n = static_cast<size_t>(level[0] - '0');
    return sign == '+' ? kDeeper[n] : sign == '-' ? kShallower[n] : kLevels[n];
}

}  // namespace

bool isMathElement(std::string_view tag) {
    static constexpr std::string_view kTags[] = {
        "math", "mrow", "mi", "mn", "mo", "mtext", "ms", "mspace", "mfrac", "msqrt", "mroot", "msub", "msup", "msubsup",
        "munder", "mover", "munderover", "mmultiscripts", "mprescripts", "none", "mtable", "mtr", "mlabeledtr", "mtd",
        "mstyle", "mpadded", "mphantom", "merror", "semantics", "annotation", "annotation-xml", "maction", "menclose",
    };
    if (tag.empty()) return false;
    const char first = static_cast<char>(std::tolower(static_cast<unsigned char>(tag[0])));
    if (first != 'm' && first != 's' && first != 'n' && first != 'a') return false;
    return std::any_of(std::begin(kTags), std::end(kTags), [&](std::string_view t) { return is(tag, t); });
}

void collectMathHints(const ElementRef& elem, std::vector<std::pair<std::string_view, std::string_view>>& out) {
    const std::string_view tag = elem.tagName();
    bool mathematical = isMathElement(tag);
    if (const ElementRef* parent = elem.parent(); parent && (isMathElement(parent->tagName()) || parent->isMathML())) {
        const std::string_view p = parent->tagName();
        // An <a>, and an element MathML does not know, are rows.
        if (!mathematical && elem.isMathML() && !isToken(p) && !is(p, "annotation-xml")) {
            mathematical = true;
            out.push_back({"display", "block math"});
            out.push_back({"font-size", "math"});
        }
        const auto script = [&](std::string_view depth) {
            out.push_back({"math-depth", depth});
            out.push_back({"math-style", "compact"});
        };
        const auto cramped = [&] { out.push_back({"math-shift", "compact"}); };
        if (is(p, "mfrac")) {
            script("auto-add");
            if (elem.childIndex() == 1) cramped();
        } else if (is(p, "mroot")) {
            if (elem.childIndex() > 0) script("add(2)");
        } else if (is(p, "semantics") || is(p, "maction")) {
            if (elem.childIndex() > 0) out.push_back({"display", "none"});
        } else {
            const bool under = is(p, "munder"), over = is(p, "mover"), both = is(p, "munderover");
            const bool sub = is(p, "msub"), subsup = is(p, "msubsup"), many = is(p, "mmultiscripts");
            if (under || over || both || sub || subsup || many || is(p, "msup")) {
                const int index = elem.childIndex();
                const bool accentUnder = (under || both) && is(parent->getAttribute("accentunder"), "true");
                const bool accentOver = (over || both) && is(parent->getAttribute("accent"), "true");
                if (index > 0) script("add(1)");
                if ((accentUnder && index == 1) || (accentOver && index == (both ? 2 : 1)))
                    out.push_back({"font-size", "inherit"});
                if (((sub || subsup) && index == 1) || (many && index % 2 == 1) || (accentUnder && index == 1) ||
                    (accentOver && index == 0))
                    cramped();
            }
        }
    }

    if (!mathematical) return;
    if (const std::string_view v = elem.getAttribute("dir"); is(v, "rtl")) out.push_back({"direction", "rtl"});
    else if (is(v, "ltr")) out.push_back({"direction", "ltr"});
    if (const std::string_view v = elem.getAttribute("displaystyle"); is(v, "true"))
        out.push_back({"math-style", "normal"});
    else if (is(v, "false"))
        out.push_back({"math-style", "compact"});
    if (const std::string_view depth = depthOf(elem.getAttribute("scriptlevel")); !depth.empty())
        out.push_back({"math-depth", depth});
    if (const std::string_view v = elem.getAttribute("mathcolor"); !v.empty()) out.push_back({"color", v});
    if (const std::string_view v = elem.getAttribute("mathbackground"); !v.empty())
        out.push_back({"background-color", v});
    if (const std::string_view v = sizeOf(elem.getAttribute("mathsize")); !v.empty()) out.push_back({"font-size", v});
    if (is(tag, "mi") && is(elem.getAttribute("mathvariant"), "normal")) out.push_back({"text-transform", "none"});
}

int resolveMathDepth(std::string_view value, int parentDepth, bool parentIsCompact) {
    if (value == "auto-add") return parentDepth + (parentIsCompact ? 1 : 0);
    const bool adds = value.substr(0, 4) == "add(";
    const std::string number(adds ? value.substr(4) : value);
    char* end = nullptr;
    const long n = std::strtol(number.c_str(), &end, 10);
    if (end == number.c_str()) return parentDepth;
    return static_cast<int>(std::clamp(n + (adds ? parentDepth : 0L), -1000L, 1000L));
}

float mathDepthScale(int parentDepth, int depth) {
    return std::pow(0.71f, static_cast<float>(std::clamp(depth - parentDepth, -20, 20)));
}

}  // namespace htmlayout::css
