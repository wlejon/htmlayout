#include "css/anchor.h"
#include "css/cascade_internal.h"
#include "css/logical.h"
#include "css/position_try.h"
#include "css/properties.h"
#include "css/shorthand_internal.h"
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <utility>

namespace htmlayout::css {

namespace {

bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && isSpace(s.front())) s.remove_prefix(1);
    while (!s.empty() && isSpace(s.back())) s.remove_suffix(1);
    return s;
}

bool isIdentChar(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' || static_cast<unsigned char>(c) >= 0x80;
}

bool isGlobalKeyword(std::string_view v) {
    return v == "inherit" || v == "initial" || v == "unset" || v == "revert" || v == "revert-layer";
}

// One anchor function in a value: [begin, end) with its parentheses, and its
// arguments before and after the first comma.
struct Found {
    size_t begin = 0, end = 0;
    AnchorCall call;
    std::string_view head, fallback;
    bool hasFallback = false;
};

bool startsWithWord(std::string_view v, size_t i, std::string_view word) {
    if (v.size() - i < word.size()) return false;
    for (size_t k = 0; k < word.size(); ++k)
        if (std::tolower(static_cast<unsigned char>(v[i + k])) != word[k]) return false;
    return true;
}

bool findAnchorCall(std::string_view v, size_t from, Found& f) {
    constexpr std::string_view kSide = "anchor(", kSize = "anchor-size(";
    for (size_t i = from; i < v.size(); ++i) {
        if (i > 0 && isIdentChar(v[i - 1])) continue;
        const bool side = startsWithWord(v, i, kSide);
        const bool size = !side && startsWithWord(v, i, kSize);
        if (!side && !size) continue;
        const size_t open = i + (side ? kSide.size() : kSize.size());
        int depth = 1;
        size_t j = open, comma = std::string_view::npos;
        for (; j < v.size(); ++j) {
            if (v[j] == '(') ++depth;
            else if (v[j] == ')') { if (--depth == 0) break; }
            else if (v[j] == ',' && depth == 1 && comma == std::string_view::npos) comma = j;
        }
        f = Found{};
        f.begin = i;
        f.end = j < v.size() ? j + 1 : v.size();
        const size_t stop = j;
        f.head = trimmed(v.substr(open, (comma == std::string_view::npos ? stop : comma) - open));
        if (comma != std::string_view::npos) {
            f.fallback = trimmed(v.substr(comma + 1, stop - comma - 1));
            f.hasFallback = true;
        }
        f.call.size = size;
        for (std::string& t : splitTopLevel(f.head, ' ')) {
            if (t.size() > 2 && t[0] == '-' && t[1] == '-') f.call.name = std::move(t);
            else f.call.arg = lowerAscii(t);
        }
        return true;
    }
    return false;
}

std::string pxText(float px) {
    char buf[48];
    std::snprintf(buf, sizeof(buf), "%.4fpx", static_cast<double>(px));
    return buf;
}

// `value` with each anchor function's argument replaced by `map` of it.
std::string rewriteArgs(std::string_view value, const std::function<std::string(const AnchorCall&)>& map) {
    if (!mentionsAnchor(value)) return std::string(value);
    std::string out;
    size_t at = 0;
    Found f;
    while (findAnchorCall(value, at, f)) {
        out.append(value.substr(at, f.begin - at));
        out += f.call.size ? "anchor-size(" : "anchor(";
        out += f.call.name;
        const std::string arg = map(f.call);
        if (!arg.empty()) {
            if (!f.call.name.empty()) out += ' ';
            out += arg;
        }
        if (f.hasFallback) {
            out += ", ";
            out += rewriteArgs(f.fallback, map);
        }
        out += ')';
        at = f.end;
    }
    out.append(value.substr(at));
    return out;
}

std::string swapped(std::string_view v, std::initializer_list<std::pair<std::string_view, std::string_view>> pairs) {
    for (const auto& [a, b] : pairs) {
        if (v == a) return std::string(b);
        if (v == b) return std::string(a);
    }
    return std::string(v);
}

// The other side of the anchor on the same axis.
std::string oppositeSide(const AnchorCall& c) {
    if (c.size) return c.arg;
    if (!c.arg.empty() && c.arg.back() == '%') {
        const double p = std::strtod(c.arg.c_str(), nullptr);
        char buf[48];
        std::snprintf(buf, sizeof(buf), "%.4f%%", 100.0 - p);
        return buf;
    }
    return swapped(c.arg, {{"top", "bottom"}, {"left", "right"}, {"start", "end"}, {"self-start", "self-end"}});
}

SelfAlignment flipped(SelfAlignment a) {
    if (a.at == SelfAlign::Lo) a.at = SelfAlign::Hi;
    else if (a.at == SelfAlign::Hi) a.at = SelfAlign::Lo;
    return a;
}

void flipCells(int8_t& a, int8_t& b) {
    const int8_t lo = static_cast<int8_t>(2 - b);
    b = static_cast<int8_t>(2 - a);
    a = lo;
}

}  // namespace

std::string lowerAscii(std::string_view s) {
    std::string out(s);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return out;
}

std::vector<std::string> splitTopLevel(std::string_view s, char sep) {
    std::vector<std::string> out;
    int depth = 0;
    size_t from = 0;
    const auto take = [&](size_t to) {
        const std::string_view part = trimmed(s.substr(from, to - from));
        if (!part.empty()) out.emplace_back(part);
    };
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (c == '(') ++depth;
        else if (c == ')') --depth;
        else if (depth == 0 && (sep == ' ' ? isSpace(c) : c == sep)) {
            take(i);
            from = i + 1;
        }
    }
    take(s.size());
    return out;
}

bool dashedListHas(std::string_view list, std::string_view name) {
    while (!list.empty()) {
        const size_t comma = list.find(',');
        if (trimmed(list.substr(0, comma)) == name) return true;
        if (comma == std::string_view::npos) return false;
        list.remove_prefix(comma + 1);
    }
    return false;
}

// ---------------------------------------------------------------------------
// anchor() and anchor-size()
// ---------------------------------------------------------------------------

bool substituteAnchors(std::string_view value, const AnchorResolver& resolve, std::string& out) {
    out.clear();
    size_t at = 0;
    Found f;
    while (findAnchorCall(value, at, f)) {
        out.append(value.substr(at, f.begin - at));
        float px = 0.0f;
        if (resolve(f.call, px)) {
            out += pxText(px);
        } else {
            if (!f.hasFallback) return false;
            std::string fallback;
            if (!substituteAnchors(f.fallback, resolve, fallback)) return false;
            out += fallback;
        }
        at = f.end;
    }
    out.append(value.substr(at));
    return true;
}

void collectAnchorCalls(std::string_view value, std::vector<AnchorCall>& out) {
    if (!mentionsAnchor(value)) return;
    size_t at = 0;
    Found f;
    while (findAnchorCall(value, at, f)) {
        out.push_back(f.call);
        if (f.hasFallback) collectAnchorCalls(f.fallback, out);
        at = f.end;
    }
}

// ---------------------------------------------------------------------------
// Self-alignment
// ---------------------------------------------------------------------------

bool startsHigh(const FlowSides& flow, bool xAxis) {
    const std::string_view start = xAxis != flow.vertical ? flow.inlineStart : flow.blockStart;
    return start == "right" || start == "bottom";
}

SelfAlignment parseSelfAlignment(std::string_view value, bool justify, const FlowSides& block, const FlowSides& self) {
    SelfAlignment a;
    const bool xAxis = justify != block.vertical;
    const bool cbFlip = startsHigh(block, xAxis), selfFlip = startsHigh(self, xAxis);
    const auto side = [](bool start, bool flip) { return start != flip ? SelfAlign::Lo : SelfAlign::Hi; };
    for (const std::string& raw : splitTopLevel(value, ' ')) {
        const std::string w = lowerAscii(raw);
        if (w == "safe") a.safe = true;
        else if (w == "unsafe") a.unsafe_ = true;
        else if (w == "stretch") a.at = SelfAlign::Stretch;
        else if (w == "center") a.at = SelfAlign::Center;
        else if (w == "anchor-center") a.at = SelfAlign::AnchorCenter;
        else if (w == "start" || w == "flex-start" || w == "baseline") a.at = side(true, cbFlip);
        else if (w == "end" || w == "flex-end") a.at = side(false, cbFlip);
        else if (w == "self-start") a.at = side(true, selfFlip);
        else if (w == "self-end") a.at = side(false, selfFlip);
        // (Down the page these two are its start.)
        else if (w == "left" && justify) a.at = xAxis ? SelfAlign::Lo : side(true, cbFlip);
        else if (w == "right" && justify) a.at = xAxis ? SelfAlign::Hi : side(true, cbFlip);
    }
    return a;
}

// ---------------------------------------------------------------------------
// position-area
// ---------------------------------------------------------------------------

namespace {

// One keyword of a position-area: the axis it names, or none, and its cells.
struct AreaWord {
    enum Axis : uint8_t { X, Y, Inline, Block, Either, ByOrder } axis = Either;  // ByOrder: block first, inline second
    int8_t c0 = 0, c1 = 2;
    bool logical = false, self = false;  // c0/c1 count from the start side
};

std::optional<AreaWord> areaWord(std::string_view w) {
    AreaWord out;
    if (w == "center") { out.c0 = out.c1 = 1; return out; }
    if (w == "span-all") return out;
    bool span = false;
    if (w.starts_with("span-")) { span = true; w.remove_prefix(5); }
    const auto cells = [&](bool low) {
        out.c0 = low ? int8_t{0} : (span ? int8_t{1} : int8_t{2});
        out.c1 = low ? (span ? int8_t{1} : int8_t{0}) : int8_t{2};
    };
    if (w == "left" || w == "right") { out.axis = AreaWord::X; cells(w == "left"); return out; }
    if (w == "top" || w == "bottom") { out.axis = AreaWord::Y; cells(w == "top"); return out; }

    out.logical = true;
    out.axis = AreaWord::ByOrder;
    // self- comes before the axis in the logical names (self-inline-start)
    // and after it in the physical ones (x-self-start).
    if (w.starts_with("x-")) { out.axis = AreaWord::X; w.remove_prefix(2); }
    else if (w.starts_with("y-")) { out.axis = AreaWord::Y; w.remove_prefix(2); }
    if (w.starts_with("self-")) { out.self = true; w.remove_prefix(5); }
    if (out.axis == AreaWord::ByOrder) {
        if (w.starts_with("inline-")) { out.axis = AreaWord::Inline; w.remove_prefix(7); }
        else if (w.starts_with("block-")) { out.axis = AreaWord::Block; w.remove_prefix(6); }
    }
    if (w != "start" && w != "end") return std::nullopt;
    cells(w == "start");
    return out;
}

}  // namespace

bool parsePositionArea(std::string_view value, const FlowSides& block, const FlowSides& self, PositionArea& out) {
    out = PositionArea{};
    const auto onPage = [&](std::string_view w) {
        std::optional<AreaWord> word = areaWord(w);
        if (word && (word->axis == AreaWord::Inline || word->axis == AreaWord::Block)) {
            const bool vertical = word->self ? self.vertical : block.vertical;
            word->axis = (word->axis == AreaWord::Inline) != vertical ? AreaWord::X : AreaWord::Y;
        }
        return word;
    };
    const std::string low = lowerAscii(trimmed(value));
    if (low.empty() || low == "none") return true;
    const std::vector<std::string> words = splitTopLevel(low, ' ');
    if (words.empty() || words.size() > 2) return false;
    const std::optional<AreaWord> first = onPage(words[0]);
    if (!first) return false;

    AreaWord x, y;  // span-all
    if (words.size() == 1) {
        // One word: the other axis spans, unless the word names no axis, when
        // it is said of both.
        if (first->axis == AreaWord::X) x = *first;
        else if (first->axis == AreaWord::Y) y = *first;
        else x = y = *first;
    } else {
        const std::optional<AreaWord> second = onPage(words[1]);
        if (!second) return false;
        const auto named = [](const AreaWord& w) { return w.axis == AreaWord::X || w.axis == AreaWord::Y; };
        const auto ordered = [](const AreaWord& w) { return w.axis == AreaWord::ByOrder; };
        if ((named(*first) && ordered(*second)) || (ordered(*first) && named(*second))) return false;
        if (named(*first) && named(*second) && first->axis == second->axis) return false;
        bool xFirst = first->axis == AreaWord::X || second->axis == AreaWord::Y;
        if (!named(*first) && !named(*second)) xFirst = (first->self || second->self ? self : block).vertical;
        x = xFirst ? *first : *second;
        y = xFirst ? *second : *first;
    }
    out.set = true;
    out.x0 = x.c0;
    out.x1 = x.c1;
    out.y0 = y.c0;
    out.y1 = y.c1;
    if (x.logical && startsHigh(x.self ? self : block, true)) flipCells(out.x0, out.x1);
    if (y.logical && startsHigh(y.self ? self : block, false)) flipCells(out.y0, out.y1);
    return true;
}

SelfAlign areaAlignment(int c0, int c1) {
    if (c0 == 1 && c1 == 1) return SelfAlign::Center;
    if (c0 == 0 && c1 == 2) return SelfAlign::AnchorCenter;
    return c0 == 0 ? SelfAlign::Hi : SelfAlign::Lo;
}

// ---------------------------------------------------------------------------
// Position options
// ---------------------------------------------------------------------------

const std::array<std::string_view, PosPropCount> kPosPropNames = {
    "top", "right", "bottom", "left",
    "margin-top", "margin-right", "margin-bottom", "margin-left",
    "width", "height", "min-width", "min-height", "max-width", "max-height",
};

std::vector<TryOption> parseTryFallbacks(std::string_view value) {
    std::vector<TryOption> out;
    const std::string_view v = trimmed(value);
    if (v.empty() || lowerAscii(v) == "none") return out;
    for (const std::string& item : splitTopLevel(v, ',')) {
        TryOption o;
        bool isArea = false, isTactic = false;
        for (const std::string& w : splitTopLevel(item, ' ')) {
            if (w.size() > 2 && w[0] == '-' && w[1] == '-') { o.rule = w; isTactic = true; continue; }
            const std::string l = lowerAscii(w);
            if (l == "flip-block") { o.tactics.push_back(TryTactic::FlipBlock); isTactic = true; }
            else if (l == "flip-inline") { o.tactics.push_back(TryTactic::FlipInline); isTactic = true; }
            else if (l == "flip-x") { o.tactics.push_back(TryTactic::FlipX); isTactic = true; }
            else if (l == "flip-y") { o.tactics.push_back(TryTactic::FlipY); isTactic = true; }
            else if (l == "flip-start") { o.tactics.push_back(TryTactic::FlipStart); isTactic = true; }
            else isArea = true;
        }
        if (isArea) {
            PositionArea probe;
            if (isTactic || !parsePositionArea(item, {}, {}, probe) || !probe.set) continue;
            o.area = item;
        }
        out.push_back(std::move(o));
    }
    return out;
}

void applyTryRule(PositionStyle& s, const PositionTryRule& rule, const ComputedStyle& style, const FlowSides& block) {
    const FlowSides self = flowSides(style);
    const auto set = [&](const std::string& prop, const std::string& given) {
        std::string value = given;
        if (isGlobalKeyword(value)) {
            // The properties a rule may set do not inherit; `revert` leaves
            // what the box's own style says.
            if (value != "initial" && value != "unset") return;
            value = initialValue(prop);
        }
        if (prop == "position-area") {
            PositionArea a;
            if (parsePositionArea(value, block, self, a)) s.area = a;
            return;
        }
        if (prop == "position-anchor") { s.anchor = value; return; }
        if (prop == "justify-self" || prop == "align-self") {
            const bool justify = prop == "justify-self";
            (justify != block.vertical ? s.alignX : s.alignY) = parseSelfAlignment(value, justify, block, self);
            return;
        }
        for (size_t i = 0; i < PosPropCount; ++i)
            if (kPosPropNames[i] == prop) { s.v[i] = value; return; }
    };
    for (const Declaration& d : rule.declarations) {
        if (d.problem == DeclarationProblem::BadValue || d.important) continue;
        const std::string value =
            d.value.find("var(") == std::string::npos ? d.value : substituteVars(d.value, style, nullptr);
        if (isShorthandProperty(d.property)) {
            for (const ExpandedDecl& e : expandDeclaration(d.property, value, self)) set(e.property, e.value);
        } else {
            set(d.property, value);
        }
    }
}

void applyTryTactic(PositionStyle& s, TryTactic tactic, const FlowSides& block) {
    if (tactic == TryTactic::FlipBlock) tactic = block.vertical ? TryTactic::FlipX : TryTactic::FlipY;
    if (tactic == TryTactic::FlipInline) tactic = block.vertical ? TryTactic::FlipY : TryTactic::FlipX;
    const auto swapFlipped = [&](PosProp a, PosProp b) {
        std::swap(s.v[a], s.v[b]);
        s.v[a] = rewriteArgs(s.v[a], oppositeSide);
        s.v[b] = rewriteArgs(s.v[b], oppositeSide);
    };
    switch (tactic) {
        case TryTactic::FlipBlock:
        case TryTactic::FlipY:
            swapFlipped(PosTop, PosBottom);
            std::swap(s.v[PosMarginTop], s.v[PosMarginBottom]);
            s.alignY = flipped(s.alignY);
            flipCells(s.area.y0, s.area.y1);
            return;
        case TryTactic::FlipInline:
        case TryTactic::FlipX:
            swapFlipped(PosLeft, PosRight);
            std::swap(s.v[PosMarginLeft], s.v[PosMarginRight]);
            s.alignX = flipped(s.alignX);
            flipCells(s.area.x0, s.area.x1);
            return;
        case TryTactic::FlipStart: {
            // The start corner stays: the block's start side trades with the
            // inline one, and so do the end sides. That is the top with the
            // left, unless one axis alone starts at its high end.
            const bool highX = startsHigh(block, true), highY = startsHigh(block, false), rtl = highX != highY;
            const PosProp start = rtl ? PosRight : PosLeft, end = rtl ? PosLeft : PosRight;
            const PosProp mStart = rtl ? PosMarginRight : PosMarginLeft, mEnd = rtl ? PosMarginLeft : PosMarginRight;
            std::swap(s.v[PosTop], s.v[start]);
            std::swap(s.v[PosBottom], s.v[end]);
            std::swap(s.v[PosMarginTop], s.v[mStart]);
            std::swap(s.v[PosMarginBottom], s.v[mEnd]);
            std::swap(s.v[PosWidth], s.v[PosHeight]);
            std::swap(s.v[PosMinWidth], s.v[PosMinHeight]);
            std::swap(s.v[PosMaxWidth], s.v[PosMaxHeight]);
            const auto turned = [rtl](const AnchorCall& c) -> std::string {
                if (c.size)
                    return swapped(c.arg, {{"width", "height"}, {"block", "inline"}, {"self-block", "self-inline"}});
                return rtl ? swapped(c.arg, {{"top", "right"}, {"bottom", "left"}})
                           : swapped(c.arg, {{"top", "left"}, {"bottom", "right"}});
            };
            for (std::string& v : s.v) v = rewriteArgs(v, turned);
            if (rtl) {
                s.alignX = flipped(s.alignX);
                flipCells(s.area.x0, s.area.x1);
            }
            std::swap(s.alignX, s.alignY);
            std::swap(s.area.x0, s.area.y0);
            std::swap(s.area.x1, s.area.y1);
            if (rtl) {
                s.alignX = flipped(s.alignX);
                flipCells(s.area.x0, s.area.x1);
            }
            return;
        }
    }
}

// position-try: <position-try-order>? <position-try-fallbacks>
std::vector<ExpandedDecl> expandPositionTryShorthand(const std::string& value) {
    const std::string low = lowerAscii(trimmed(value));
    if (isGlobalKeyword(low)) return {{"position-try-order", low}, {"position-try-fallbacks", low}};
    std::string order = "normal", rest(trimmed(value));
    const size_t space = low.find_first_of(" \t\n\r\f");
    const std::string first = low.substr(0, space);
    if (first == "normal" || first.starts_with("most-")) {
        order = first;
        rest = space == std::string::npos ? std::string() : std::string(trimmed(std::string_view(rest).substr(space)));
    }
    return {{"position-try-order", order}, {"position-try-fallbacks", rest.empty() ? "none" : rest}};
}

// ---------------------------------------------------------------------------
// The rules a cascade holds
// ---------------------------------------------------------------------------

const PositionTryRule* PositionTryRules::positionTry(std::string_view name) const {
    for (auto it = positionTries_.rbegin(); it != positionTries_.rend(); ++it)
        if (it->name == name) return &*it;
    return nullptr;
}

void PositionTryRules::addPositionTries(const Stylesheet& sheet, const MediaContext* media) {
    for (const PositionTryRule& r : sheet.positionTries) {
        bool applies = true;
        if (media)
            for (const std::string& cond : r.mediaConditions) applies = applies && evaluateMediaQuery(cond, *media);
        if (applies) positionTries_.push_back(r);
    }
}

}  // namespace htmlayout::css
