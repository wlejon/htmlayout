// Media queries (Media Queries 4 and 5): @media conditions and
// window.matchMedia() against a consumer-supplied MediaContext.
//
// A condition is answered in three values: a feature that is not known, or
// that is given a value it does not take, is neither true nor false, and stays
// so under `not`. A query that comes to that does not match, and neither does
// one that breaks the grammar.
#include "css/parser.h"
#include "css/math_parser.h"
#include "css/tokenizer.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace htmlayout::css {

namespace {

enum class Truth { No, Yes, Unknown, Invalid };
enum class Op { Lt, Le, Gt, Ge, Eq };

Truth truth(bool b) { return b ? Truth::Yes : Truth::No; }

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return out;
}

// One px length of `unit` (in lower case); below 0 when it is not a length. The font
// is the initial one (16px), whatever the page sets on its root.
double pxPer(std::string_view unit, const MediaContext& ctx) {
    constexpr double kFont = 16.0;
    struct Unit { std::string_view name; double px; };
    static constexpr Unit kUnits[] = {
        {"px", 1.0}, {"em", kFont}, {"rem", kFont}, {"ex", kFont / 2}, {"rex", kFont / 2}, {"ch", kFont / 2},
        {"rch", kFont / 2}, {"cap", kFont}, {"rcap", kFont}, {"ic", kFont}, {"ric", kFont}, {"lh", kFont * 1.2},
        {"rlh", kFont * 1.2}, {"in", 96.0}, {"cm", 96.0 / 2.54}, {"mm", 96.0 / 25.4}, {"q", 96.0 / 101.6},
        {"pt", 96.0 / 72.0}, {"pc", 16.0}};
    for (const Unit& u : kUnits)
        if (u.name == unit) return u.px;
    if (unit.size() >= 3 && unit[1] == 'v' && (unit[0] == 's' || unit[0] == 'l' || unit[0] == 'd')) unit.remove_prefix(1);
    const double w = ctx.viewportWidth / 100.0, h = ctx.viewportHeight / 100.0;
    if (unit == "vw" || unit == "vi") return w;
    if (unit == "vh" || unit == "vb") return h;
    if (unit == "vmin") return std::min(w, h);
    if (unit == "vmax") return std::max(w, h);
    return -1.0;
}

// What a feature takes, and what it is here.
struct Feature {
    enum Type { None, Length, Resolution, PixelRatio, Ratio, Integer, Flag, Words };
    Type type = None;
    double value = 0;            // a ratio's width
    double den = 1;              // a ratio's height
    std::string_view takes;      // Words: every keyword, each between spaces
    std::string holds;           // Words: those that are so

    bool ranged() const { return type != Flag && type != Words && type != None; }
};

struct Value {
    double v = 0;
    double den = 1;
};

Feature featureOf(const std::string& name, const MediaContext& ctx) {
    const auto number = [](Feature::Type type, double value, double den = 1) {
        Feature f;
        f.type = type;
        f.value = value;
        f.den = den;
        return f;
    };
    const auto words = [](std::string_view takes, const std::string& holds) {
        Feature f;
        f.type = Feature::Words;
        f.takes = takes;
        f.holds = " " + holds + " ";
        return f;
    };
    const double w = ctx.viewportWidth, h = ctx.viewportHeight;
    const double deviceW = ctx.deviceWidth > 0 ? ctx.deviceWidth : w;
    const double deviceH = ctx.deviceHeight > 0 ? ctx.deviceHeight : h;
    const bool print = ctx.mediaType == "print";

    if (name == "width") return number(Feature::Length, w);
    if (name == "height") return number(Feature::Length, h);
    if (name == "device-width") return number(Feature::Length, deviceW);
    if (name == "device-height") return number(Feature::Length, deviceH);
    if (name == "aspect-ratio") return number(Feature::Ratio, w, h);
    if (name == "device-aspect-ratio") return number(Feature::Ratio, deviceW, deviceH);
    if (name == "resolution") return number(Feature::Resolution, ctx.resolution);
    if (name == "-webkit-device-pixel-ratio") return number(Feature::PixelRatio, ctx.resolution);
    if (name == "color") return number(Feature::Integer, 8);
    if (name == "color-index" || name == "monochrome") return number(Feature::Integer, 0);
    if (name == "grid") return number(Feature::Flag, 0);
    if (name == "-webkit-transform-3d") return number(Feature::Flag, 1);

    if (name == "orientation") return words(" portrait landscape ", h >= w ? "portrait" : "landscape");
    if (name == "prefers-color-scheme") return words(" light dark ", ctx.colorScheme);
    if (name == "prefers-reduced-motion") return words(" no-preference reduce ", ctx.reducedMotion ? "reduce" : "no-preference");
    if (name == "prefers-reduced-transparency")
        return words(" no-preference reduce ", ctx.reducedTransparency ? "reduce" : "no-preference");
    if (name == "prefers-reduced-data") return words(" no-preference reduce ", "no-preference");
    if (name == "prefers-contrast") return words(" no-preference more less custom ", ctx.contrast);
    if (name == "forced-colors") return words(" none active ", ctx.forcedColors ? "active" : "none");
    if (name == "inverted-colors") return words(" none inverted ", "none");
    if (name == "hover") return words(" none hover ", ctx.hover ? "hover" : "none");
    if (name == "any-hover") return words(" none hover ", ctx.hover ? "hover" : "none");
    if (name == "pointer") return words(" none coarse fine ", ctx.pointer);
    if (name == "any-pointer")
        return words(" none coarse fine ", !ctx.touch || ctx.pointer == "coarse" ? ctx.pointer
                                           : ctx.pointer == "none"               ? std::string("coarse")
                                                                                 : ctx.pointer + " coarse");
    if (name == "update") return words(" none slow fast ", print ? "none" : "fast");
    if (name == "overflow-block") return words(" none scroll paged ", print ? "paged" : "scroll");
    if (name == "overflow-inline") return words(" none scroll ", print ? "none" : "scroll");
    if (name == "scan") return words(" interlace progressive ", "progressive");
    if (name == "scripting") return words(" none initial-only enabled ", "enabled");
    if (name == "display-mode")
        return words(" fullscreen standalone minimal-ui browser picture-in-picture window-controls-overlay ", ctx.displayMode);
    // A wider gamut holds the narrower ones, a high range the standard one.
    if (name == "color-gamut" || name == "video-color-gamut")
        return words(" srgb p3 rec2020 ", ctx.colorGamut == "rec2020" ? "srgb p3 rec2020"
                                          : ctx.colorGamut == "p3"    ? "srgb p3"
                                                                      : "srgb");
    if (name == "dynamic-range" || name == "video-dynamic-range")
        return words(" standard high ", ctx.highDynamicRange ? "standard high" : "standard");
    return {};
}

bool compare(const Feature& f, Op op, const Value& v, bool valueFirst) {
    const auto single = [](double d) { return static_cast<float>(std::clamp(d, -1e30, 1e30)); };
    const bool ratio = f.type == Feature::Ratio;
    // w/h against v/den, multiplied out so that a side of zero is fine.
    float a = single(ratio ? f.value * v.den : f.value);
    float b = single(ratio ? f.den * v.v : v.v);
    if ((f.type == Feature::Resolution || f.type == Feature::PixelRatio) && std::fabs(a - b) < 1e-4f) a = b;
    if (valueFirst) std::swap(a, b);
    switch (op) {
        case Op::Lt: return a < b;
        case Op::Le: return a <= b;
        case Op::Gt: return a > b;
        case Op::Ge: return a >= b;
        case Op::Eq: return a == b;
    }
    return false;
}

class MediaQuery {
public:
    MediaQuery(const std::string& text, const MediaContext& ctx) : t_(tokenize(text)), ctx_(ctx) {
        while (!t_.empty() && t_.back().type == TokenType::EndOfFile) t_.pop_back();
        // What the end of the text leaves open, it closes.
        size_t open = 0;
        for (const Token& t : t_) {
            if (opens(t)) ++open;
            else if (t.type == TokenType::RightParen && open > 0) --open;
        }
        for (; open > 0; --open) t_.push_back(Token{TokenType::RightParen, ")"});
    }

    // Whether any query of the list matches; no query at all does.
    bool matches() {
        size_t b = 0, e = t_.size();
        trim(b, e);
        if (b == e) return true;
        int depth = 0;
        size_t from = b;
        for (size_t i = b; i <= e; ++i) {
            if (i < e) {
                if (opens(t_[i])) ++depth;
                else if (t_[i].type == TokenType::RightParen) --depth;
                if (t_[i].type != TokenType::Comma || depth > 0) continue;
            }
            if (query(from, i) == Truth::Yes) return true;
            from = i + 1;
        }
        return false;
    }

private:
    static constexpr int kMaxDepth = 64;
    std::vector<Token> t_;
    const MediaContext& ctx_;

    static bool opens(const Token& t) { return t.type == TokenType::LeftParen || t.type == TokenType::Function; }
    static bool isDelim(const Token& t, char c) {
        return t.type == TokenType::Delim && t.value.size() == 1 && t.value[0] == c;
    }

    void skip(size_t& p, size_t e) const {
        while (p < e && t_[p].type == TokenType::Whitespace) ++p;
    }
    void trim(size_t& b, size_t& e) const {
        skip(b, e);
        while (e > b && t_[e - 1].type == TokenType::Whitespace) --e;
    }
    // The ')' of what opens at `open`; `e` when there is none before it.
    size_t closing(size_t open, size_t e) const {
        int depth = 0;
        for (size_t i = open; i < e; ++i) {
            if (opens(t_[i])) ++depth;
            else if (t_[i].type == TokenType::RightParen && --depth == 0) return i;
        }
        return e;
    }
    // The keyword at p, in lower case.
    std::string word(size_t p, size_t e) const {
        return p < e && t_[p].type == TokenType::Ident ? lower(t_[p].value) : std::string();
    }

    // [not | only]? <media-type> [and <condition without or>]?, or a condition.
    Truth query(size_t b, size_t e) {
        trim(b, e);
        if (b == e) return Truth::Invalid;
        size_t p = b;
        std::string type = word(p, e);
        if (type.empty()) return condition(b, e, true, 0);
        const bool negate = type == "not";
        if (negate || type == "only") {
            ++p;
            skip(p, e);
            type = word(p, e);
            if (type.empty()) return negate ? condition(b, e, true, 0) : Truth::Invalid;
        }
        if (type == "not" || type == "only" || type == "and" || type == "or" || type == "layer") return Truth::Invalid;
        ++p;
        skip(p, e);
        Truth t = truth(type == "all" || type == ctx_.mediaType);
        if (p < e) {
            if (word(p, e) != "and") return Truth::Invalid;
            const Truth rest = condition(p + 1, e, false, 0);
            if (rest == Truth::Invalid) return rest;
            t = both(t, rest);
        }
        return negate ? inverse(t) : t;
    }

    static Truth inverse(Truth t) { return t == Truth::Yes ? Truth::No : t == Truth::No ? Truth::Yes : t; }
    static Truth both(Truth a, Truth b) {
        if (a == Truth::No || b == Truth::No) return Truth::No;
        return a == Truth::Yes && b == Truth::Yes ? Truth::Yes : Truth::Unknown;
    }
    static Truth either(Truth a, Truth b) { return inverse(both(inverse(a), inverse(b))); }

    // not X | X [and X]* | X [or X]*, over the whole of [b, e).
    Truth condition(size_t b, size_t e, bool mayOr, int depth) {
        trim(b, e);
        if (depth > kMaxDepth) return Truth::Invalid;
        size_t p = b;
        const bool negate = word(p, e) == "not";
        if (negate) {
            ++p;
            skip(p, e);
        }
        Truth all = inParens(p, e, depth);
        std::string joint;
        for (skip(p, e); p < e && all != Truth::Invalid; skip(p, e)) {
            const std::string w = word(p, e);
            if (negate || (w != "and" && (w != "or" || !mayOr)) || (!joint.empty() && w != joint)) return Truth::Invalid;
            joint = w;
            ++p;
            skip(p, e);
            const Truth next = inParens(p, e, depth);
            if (next == Truth::Invalid) return next;
            all = w == "and" ? both(all, next) : either(all, next);
        }
        return negate ? inverse(all) : all;
    }

    // ( <condition> ) | ( <feature> ), or something in parentheses of no
    // meaning yet; leaves p after it.
    Truth inParens(size_t& p, size_t e, int depth) {
        if (p >= e || !opens(t_[p])) return Truth::Invalid;
        const size_t open = p, close = closing(p, e);
        p = std::min(close + 1, e);
        if (t_[open].type == TokenType::Function) return Truth::Unknown;
        const Truth nested = condition(open + 1, close, true, depth + 1);
        return nested == Truth::Invalid ? feature(open + 1, close) : nested;
    }

    Truth feature(size_t b, size_t e) const {
        trim(b, e);
        if (b == e) return Truth::Unknown;
        if (t_[b].type == TokenType::Ident) {
            size_t p = b + 1;
            skip(p, e);
            if (p == e) return present(lower(t_[b].value));
            if (t_[p].type == TokenType::Colon) return plain(lower(t_[b].value), p + 1, e);
        }
        return range(b, e);
    }

    // (name): whether it is anything but zero or none.
    Truth present(const std::string& name) const {
        const Feature f = featureOf(name, ctx_);
        if (f.type == Feature::None) return Truth::Unknown;
        if (f.type == Feature::Words) return truth(f.holds != " none " && f.holds != " no-preference ");
        return truth(f.value != 0 && f.den != 0);
    }

    // (name: value), (min-name: value), (max-name: value).
    Truth plain(std::string name, size_t b, size_t e) const {
        trim(b, e);
        Op op = Op::Eq;
        const size_t at = name.rfind("-webkit-", 0) == 0 ? 8 : 0;
        const std::string bound = name.substr(at, 4);
        if (bound == "min-" || bound == "max-") {
            op = bound == "min-" ? Op::Ge : Op::Le;
            name.erase(at, 4);
        }
        const Feature f = featureOf(name, ctx_);
        if (f.type == Feature::None || (op != Op::Eq && !f.ranged())) return Truth::Unknown;
        if (f.type == Feature::Words) {
            const std::string w = e - b == 1 ? word(b, e) : std::string();
            const std::string spaced = " " + w + " ";
            if (w.empty() || w.find(' ') != std::string::npos || f.takes.find(spaced) == std::string_view::npos)
                return Truth::Unknown;
            return truth(f.holds.find(spaced) != std::string::npos);
        }
        Value v;
        if (!valueOf(f.type, b, e, v)) return Truth::Unknown;
        return truth(compare(f, op, v, false));
    }

    // name < value, value < name, value < name < value, and the other signs.
    Truth range(size_t b, size_t e) const {
        struct Sign { Op op; size_t at, end; };
        std::vector<Sign> signs;
        int depth = 0;
        for (size_t i = b; i < e; ++i) {
            if (opens(t_[i])) ++depth;
            else if (t_[i].type == TokenType::RightParen) --depth;
            if (depth > 0) continue;
            const bool lt = isDelim(t_[i], '<');
            if (lt || isDelim(t_[i], '>')) {
                const bool eq = i + 1 < e && isDelim(t_[i + 1], '=');
                signs.push_back({lt ? (eq ? Op::Le : Op::Lt) : (eq ? Op::Ge : Op::Gt), i, i + (eq ? 2 : 1)});
                if (eq) ++i;
            } else if (isDelim(t_[i], '=')) {
                signs.push_back({Op::Eq, i, i + 1});
            }
        }
        const auto named = [&](size_t from, size_t to) {
            trim(from, to);
            const Feature f = to - from == 1 ? featureOf(word(from, to), ctx_) : Feature{};
            return f.ranged() ? f : Feature{};
        };
        Value v;
        if (signs.size() == 1) {
            const Sign s = signs[0];
            if (const Feature f = named(b, s.at); f.type != Feature::None)
                return valueOf(f.type, s.end, e, v) ? truth(compare(f, s.op, v, false)) : Truth::Unknown;
            const Feature f = named(s.end, e);
            if (f.type == Feature::None || !valueOf(f.type, b, s.at, v)) return Truth::Unknown;
            return truth(compare(f, s.op, v, true));
        }
        if (signs.size() != 2) return Truth::Unknown;
        const auto way = [](Op op) { return op == Op::Eq ? 0 : op == Op::Lt || op == Op::Le ? -1 : 1; };
        if (way(signs[0].op) == 0 || way(signs[0].op) != way(signs[1].op)) return Truth::Unknown;
        const Feature f = named(signs[0].end, signs[1].at);
        Value last;
        if (f.type == Feature::None || !valueOf(f.type, b, signs[0].at, v) || !valueOf(f.type, signs[1].end, e, last))
            return Truth::Unknown;
        return truth(compare(f, signs[0].op, v, true) && compare(f, signs[1].op, last, false));
    }

    bool valueOf(Feature::Type type, size_t b, size_t e, Value& out) const {
        trim(b, e);
        switch (type) {
            case Feature::Length: return number(b, e, "px", out.v);
            case Feature::Resolution:
                if (e - b == 1 && word(b, e) == "infinite") {
                    out.v = 1e30;
                    return true;
                }
                return number(b, e, "dppx", out.v);
            case Feature::PixelRatio: return number(b, e, "", out.v);
            case Feature::Integer: return integer(b, e, out.v);
            case Feature::Flag: return integer(b, e, out.v) && (out.v == 0 || out.v == 1);
            case Feature::Ratio: {
                size_t slash = b;
                for (int depth = 0; slash < e; ++slash) {
                    if (opens(t_[slash])) ++depth;
                    else if (t_[slash].type == TokenType::RightParen) --depth;
                    else if (depth == 0 && isDelim(t_[slash], '/')) break;
                }
                size_t end = slash;
                trim(b, end);
                if (!number(b, end, "", out.v) || out.v < 0) return false;
                if (slash == e) return true;
                size_t from = slash + 1;
                trim(from, e);
                if (!number(from, e, "", out.den) || out.den < 0) return false;
                if (out.v == 0 && out.den == 0) out.v = 1;
                return true;
            }
            default: return false;
        }
    }

    bool integer(size_t b, size_t e, double& out) const {
        if (!number(b, e, "", out)) return false;
        if (t_[b].type == TokenType::Number) return t_[b].value.find_first_of(".eE") == std::string::npos;
        out = std::floor(out + 0.5);   // (a math function's is rounded)
        return true;
    }

    // One number or math function of `unit`: "px" any length, "dppx" any
    // resolution, "" a plain number.
    bool number(size_t b, size_t e, std::string_view unit, double& out) const {
        if (b >= e) return false;
        const bool function = t_[b].type == TokenType::Function;
        if (function) {
            if (closing(b, e) != e - 1) return false;
        } else if (e - b != 1 || (t_[b].type != TokenType::Number && t_[b].type != TokenType::Dimension)) {
            return false;
        }
        const auto resolve = [&](double n, std::string_view written, MathValue& to) {
            const std::string u = lower(written);
            if (u.empty()) to = {n, {}};
            else if (u == "dppx" || u == "x") to = {n, "dppx"};
            else if (u == "dpi") to = {n / 96.0, "dppx"};
            else if (u == "dpcm") to = {n * 2.54 / 96.0, "dppx"};
            else if (const double px = pxPer(u, ctx_); px >= 0) to = {n * px, "px"};
            else return false;
            return true;
        };
        MathValue v;
        if (function) {
            std::string text;
            for (size_t i = b; i < e; ++i) text += textOf(t_[i]);
            MathParser parser(std::string_view(text), resolve, /*lenient=*/false);
            v = parser.parse();
            if (!parser.ok()) return false;
            if (std::isnan(v.v)) v.v = 0;
        } else if (!resolve(t_[b].numeric, t_[b].unit, v)) {
            return false;
        }
        out = v.v;
        // A length of 0 needs no unit.
        return v.unit == unit || (!function && unit == "px" && v.unit.empty() && v.v == 0);
    }

    static std::string textOf(const Token& t) {
        switch (t.type) {
            case TokenType::Whitespace: return " ";
            case TokenType::Comma: return ",";
            case TokenType::LeftParen: return "(";
            case TokenType::RightParen: return ")";
            case TokenType::Function: return t.value + "(";
            case TokenType::Dimension: return t.value + t.unit;
            case TokenType::Percentage: return t.value + "%";
            case TokenType::Number:
            case TokenType::Ident:
            case TokenType::Delim: return t.value;
            default: return "?";   // (nothing a math function takes)
        }
    }
};

}  // namespace

bool evaluateMediaQuery(const std::string& condition, const MediaContext& ctx) {
    if (condition.empty() || condition == "all") return true;
    return MediaQuery(condition, ctx).matches();
}

}  // namespace htmlayout::css
