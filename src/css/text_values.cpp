#include "css/text_values.h"

#include "../from_chars_compat.h"
#include "css/math_functions.h"
#include "css/value_functions.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <unordered_map>
#include <utility>

namespace htmlayout::css {

namespace {

using Words = std::vector<std::string>;
using Value = std::optional<std::string>;

bool isDigit(char c) { return c >= '0' && c <= '9'; }

bool oneOf(std::string_view v, std::initializer_list<std::string_view> list) {
    return std::find(list.begin(), list.end(), v) != list.end();
}

bool isWide(std::string_view v) { return oneOf(v, {"inherit", "initial", "unset", "revert", "revert-layer"}); }

void appendUtf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

// A quoted string in double quotes with its escapes read; empty optional when `v` is
// not one string.
Value stringValue(std::string_view v) {
    if (v.size() < 2 || (v.front() != '"' && v.front() != '\'') || v.back() != v.front()) return std::nullopt;
    const char quote = v.front();
    std::string out = "\"";
    size_t i = 1;
    for (; i < v.size() && v[i] != quote; ++i) {
        if (v[i] != '\\') {
            if (v[i] == '"') out += '\\';
            out += v[i];
            continue;
        }
        if (++i >= v.size()) return std::nullopt;
        if (std::isxdigit(static_cast<unsigned char>(v[i])) != 0) {
            uint32_t cp = 0;
            size_t n = 0;
            for (; n < 6 && i + n < v.size() && std::isxdigit(static_cast<unsigned char>(v[i + n])) != 0; ++n) {
                const char c = static_cast<char>(std::tolower(static_cast<unsigned char>(v[i + n])));
                cp = cp * 16 + static_cast<uint32_t>(isDigit(c) ? c - '0' : c - 'a' + 10);
            }
            i += n;
            // One white space ends the escape and belongs to it.
            if (!(i < v.size() && std::isspace(static_cast<unsigned char>(v[i])) != 0)) --i;
            if (cp == 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp < 0xE000)) cp = 0xFFFD;
            if (cp == '"' || cp == '\\') out += '\\';
            appendUtf8(out, cp);
        } else if (v[i] != '\n') {
            if (v[i] == '"' || v[i] == '\\') out += '\\';
            out += v[i];
        }
    }
    if (i + 1 != v.size()) return std::nullopt;
    return out + '"';
}

// The value's words, in lower case outside quotes.
Words wordsOf(std::string_view value) {
    Words out;
    for (const std::string_view part : topLevelParts(value, ' ')) {
        if (part.empty()) continue;
        std::string w(part);
        char quote = 0;
        for (size_t i = 0; i < w.size(); ++i) {
            if (quote) {
                if (w[i] == '\\') ++i;
                else if (w[i] == quote) quote = 0;
            } else if (w[i] == '"' || w[i] == '\'') {
                quote = w[i];
            } else {
                w[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(w[i])));
            }
        }
        out.push_back(std::move(w));
    }
    return out;
}

std::string join(const Words& words) {
    std::string out;
    for (const std::string& w : words) {
        if (w.empty()) continue;
        if (!out.empty()) out += ' ';
        out += w;
    }
    return out;
}

// What a number, a dimension or a math function is of.
struct Quantity {
    bool ok = false;
    bool function = false;
    bool length = false;
    bool percent = false;
    double n = 0;           // of a plain one
    std::string_view unit;  // of a plain one
    bool number() const { return ok && !length && !percent; }
};

bool isMathCall(std::string_view v) {
    const size_t open = v.find('(');
    if (open == std::string_view::npos || open == 0 || v.back() != ')') return false;
    const std::string_view name = v.substr(0, open);
    return isMathFunctionName(name) || name == "sibling-index" || name == "sibling-count";
}

// Marks what stands in a math function, leaving out what sign() and progress()
// make a number of.
void scanMath(std::string_view v, Quantity& q) {
    for (size_t i = 0; i < v.size();) {
        if (std::isalpha(static_cast<unsigned char>(v[i])) != 0) {
            size_t e = i;
            while (e < v.size() && (std::isalnum(static_cast<unsigned char>(v[e])) != 0 || v[e] == '-')) ++e;
            const std::string_view name = v.substr(i, e - i);
            if (e < v.size() && v[e] == '(' && (name == "sign" || name == "progress")) {
                int depth = 0;
                do {
                    if (v[e] == '(') ++depth;
                    if (v[e] == ')') --depth;
                    ++e;
                } while (e < v.size() && depth > 0);
            }
            i = e;
            continue;
        }
        if (!isDigit(v[i]) && !(v[i] == '.' && i + 1 < v.size() && isDigit(v[i + 1]))) {
            ++i;
            continue;
        }
        double n = 0;
        const auto [end, ec] = htmlayout::from_chars_fp(v.data() + i, v.data() + v.size(), n);
        i = ec == std::errc() ? static_cast<size_t>(end - v.data()) : i + 1;
        if (i < v.size() && v[i] == '%') q.percent = true;
        else if (i < v.size() && std::isalpha(static_cast<unsigned char>(v[i])) != 0) q.length = true;
        while (i < v.size() && std::isalpha(static_cast<unsigned char>(v[i])) != 0) ++i;
    }
}

Quantity quantity(std::string_view v) {
    Quantity q;
    if (v.empty()) return q;
    if (isMathCall(v)) {
        q.ok = q.function = true;
        scanMath(v, q);
        return q;
    }
    std::string_view s = v;
    if (s.front() == '+') {
        s.remove_prefix(1);
        if (s.empty() || s.front() == '-') return q;
    }
    const size_t first = !s.empty() && s.front() == '-' ? 1 : 0;
    if (first >= s.size() || (!isDigit(s[first]) && s[first] != '.')) return q;
    const auto [end, ec] = htmlayout::from_chars_fp(s.data(), s.data() + s.size(), q.n);
    if (ec != std::errc() || end[-1] == '.') return q;
    q.unit = std::string_view(end, static_cast<size_t>(s.data() + s.size() - end));
    q.percent = q.unit == "%";
    q.length = !q.unit.empty() && !q.percent;
    q.ok = q.unit.empty() || isLengthUnit(q.unit);
    return q;
}

// A length, or a percentage where `percent`; a bare 0 gets its unit.
Value lengthValue(const std::string& w, bool percent) {
    const Quantity q = quantity(w);
    if (!q.ok || (q.percent && !percent)) return std::nullopt;
    if (q.number()) {
        if (q.function || q.n != 0) return std::nullopt;
        return "0px";
    }
    return w;
}

// An integer; a math function that comes to a number is rounded to one.
std::optional<long> integerValue(const std::string& w) {
    const Quantity q = quantity(w);
    if (!q.number()) return std::nullopt;
    if (!q.function) {
        if (w.find_first_of(".e") != std::string::npos) return std::nullopt;
        return static_cast<long>(q.n);
    }
    std::string folded = w;
    foldMath(folded);
    std::string_view s = folded;
    while (s.starts_with("calc(") && s.ends_with(")")) s = s.substr(5, s.size() - 6);
    const Quantity f = quantity(s);
    if (!f.number() || f.function) return std::nullopt;
    return static_cast<long>(std::floor(f.n + 0.5));
}

// The properties of one word, and the words.
const std::unordered_map<std::string_view, std::vector<std::string_view>>& oneWord() {
    static const std::unordered_map<std::string_view, std::vector<std::string_view>> table = {
        {"text-align", {"start", "end", "left", "right", "center", "justify", "match-parent", "justify-all",
                        "-webkit-left", "-webkit-right", "-webkit-center", "-webkit-match-parent"}},
        {"text-align-all", {"start", "end", "left", "right", "center", "justify", "match-parent"}},
        {"text-align-last", {"auto", "start", "end", "left", "right", "center", "justify", "match-parent"}},
        {"text-justify", {"auto", "none", "inter-word", "inter-character", "distribute"}},
        {"text-group-align", {"none", "start", "end", "left", "right", "center"}},
        {"white-space-collapse", {"collapse", "preserve", "preserve-breaks", "preserve-spaces", "break-spaces"}},
        {"text-wrap-mode", {"wrap", "nowrap"}},
        {"text-wrap-style", {"auto", "balance", "stable", "pretty", "avoid-orphans"}},
        {"text-spacing-trim",
         {"normal", "auto", "space-all", "trim-both", "trim-all", "trim-start", "space-first"}},
        {"wrap-inside", {"auto", "avoid"}},
        {"wrap-before", {"auto", "avoid", "avoid-line", "avoid-flex", "line", "flex"}},
        {"wrap-after", {"auto", "avoid", "avoid-line", "avoid-flex", "line", "flex"}},
        {"hyphens", {"none", "manual", "auto"}},
        {"line-break", {"auto", "loose", "normal", "strict", "anywhere"}},
        {"overflow-wrap", {"normal", "break-word", "anywhere"}},
        {"word-wrap", {"normal", "break-word", "anywhere"}},
        {"word-break", {"normal", "break-all", "keep-all", "break-word", "auto-phrase", "manual"}},
        {"direction", {"ltr", "rtl"}},
        {"unicode-bidi",
         {"normal", "embed", "isolate", "bidi-override", "isolate-override", "plaintext", "-webkit-isolate"}},
        {"writing-mode", {"horizontal-tb", "vertical-rl", "vertical-lr", "sideways-rl", "sideways-lr", "lr", "rl", "tb",
                          "lr-tb", "rl-tb", "tb-rl"}},
        {"text-orientation", {"mixed", "upright", "sideways", "sideways-right"}},
        {"baseline-source", {"auto", "first", "last"}},
        {"ruby-align", {"start", "center", "space-between", "space-around"}},
        {"ruby-merge", {"separate", "merge", "auto"}},
        {"ruby-overhang", {"auto", "none"}},
        {"text-box-trim", {"none", "trim-start", "trim-end", "trim-both"}},
        {"text-decoration-style", {"solid", "double", "dotted", "dashed", "wavy"}},
        {"text-decoration-skip-ink", {"auto", "none", "all"}},
    };
    return table;
}

// Words of which each may come once, in any order: `sets` are the alternatives
// in the order they are written back. Empty optional for a word of none or of
// one taken already.
Value inOrder(const Words& words, std::initializer_list<std::initializer_list<std::string_view>> sets) {
    Words found(sets.size());
    for (const std::string& w : words) {
        size_t at = 0;
        for (const auto& set : sets) {
            if (oneOf(w, set)) break;
            ++at;
        }
        if (at == sets.size() || !found[at].empty()) return std::nullopt;
        found[at] = w;
    }
    return words.empty() ? Value() : Value(join(found));
}

Value textIndent(const Words& words) {
    std::string length, rest;
    bool hanging = false, eachLine = false;
    for (const std::string& w : words) {
        if (w == "hanging") {
            if (std::exchange(hanging, true)) return std::nullopt;
        } else if (w == "each-line") {
            if (std::exchange(eachLine, true)) return std::nullopt;
        } else {
            const Value v = lengthValue(w, true);
            if (!v || !length.empty()) return std::nullopt;
            length = *v;
        }
    }
    if (length.empty()) return std::nullopt;
    return join({length, hanging ? "hanging" : "", eachLine ? "each-line" : ""});
}

Value hangingPunctuation(const Words& words) {
    if (words.size() == 1 && words[0] == "none") return "none";
    if (!inOrder(words, {{"first"}, {"force-end", "allow-end"}, {"last"}})) return std::nullopt;
    return join(words);
}

Value hyphenateLimitChars(const Words& words) {
    if (words.empty() || words.size() > 3) return std::nullopt;
    Words out;
    for (const std::string& w : words) {
        if (w == "auto") {
            out.push_back(w);
            continue;
        }
        const auto n = integerValue(w);
        if (!n || *n < 0) return std::nullopt;
        out.push_back(std::to_string(*n));
    }
    // A missing third is the second; a missing second is auto.
    if (out.size() == 3 && out[2] == out[1]) out.pop_back();
    if (out.size() == 2 && out[1] == "auto") out.pop_back();
    return join(out);
}

Value textFit(const Words& words) {
    if (words.size() == 1 && words[0] == "none") return "none";
    if (words.empty() || words.size() > 3 || !oneOf(words[0], {"grow", "shrink"})) return std::nullopt;
    size_t i = 1;
    if (i < words.size() && oneOf(words[i], {"consistent", "per-line", "per-line-all"})) ++i;
    if (i < words.size()) {
        const Quantity q = quantity(words[i]);
        if (!q.ok || !q.percent || q.length || (!q.function && q.n < 0)) return std::nullopt;
        ++i;
    }
    return i == words.size() ? Value(join(words)) : std::nullopt;
}

// `digits` and its count may stand together ("digits+3"), as a sign begins a number.
Value textCombine(const Words& words) {
    if (words.size() == 1 && oneOf(words[0], {"none", "all"})) return words[0];
    if (words.empty() || words.size() > 2 || !words[0].starts_with("digits")) return std::nullopt;
    std::string count = words[0].substr(6);
    if (!count.empty() && (words.size() == 2 || count[0] != '+')) return std::nullopt;
    if (words.size() == 2) count = words[1];
    if (count.empty()) return "digits 2";
    // Integers only: a number with a point or an exponent is of another type.
    for (size_t i = 0; i < count.size(); ++i)
        if (count[i] == '.' || (count[i] == 'e' && i > 0 && isDigit(count[i - 1]))) return std::nullopt;
    const auto n = integerValue(count);
    if (!n || *n < 2 || *n > 4) return std::nullopt;
    return "digits " + std::to_string(*n);
}

Value textEdge(const Words& words) {
    if (words.size() == 1) {
        if (oneOf(words[0], {"auto", "text", "ideographic", "ideographic-ink"})) return words[0];
        return std::nullopt;
    }
    if (words.size() != 2 || !oneOf(words[0], {"text", "ideographic", "ideographic-ink", "cap", "ex"}) ||
        !oneOf(words[1], {"text", "ideographic", "ideographic-ink", "alphabetic"}))
        return std::nullopt;
    return words[0] == words[1] ? words[0] : join(words);
}

Value initialLetter(const Words& words) {
    if (words.size() == 1 && words[0] == "normal") return "normal";
    if (words.empty() || words.size() > 2) return std::nullopt;
    std::string size, sink;
    for (const std::string& w : words) {
        if (oneOf(w, {"drop", "raise"})) {
            if (!sink.empty()) return std::nullopt;
            sink = w;
            continue;
        }
        const Quantity q = quantity(w);
        if (!q.number()) return std::nullopt;
        if (size.empty()) {
            if (!q.function && q.n < 1) return std::nullopt;
            size = w;
        } else {
            const auto n = integerValue(w);
            if (!sink.empty() || !n || *n < 1) return std::nullopt;
            sink = std::to_string(*n);
        }
    }
    return size.empty() ? Value() : Value(join({size, sink}));
}

Value rubyPosition(const Words& words) {
    if (words.size() == 1 && words[0] == "inter-character") return words[0];
    Value v = inOrder(words, {{"alternate"}, {"over", "under"}});
    if (v && *v == "alternate over") return "alternate";
    return v;
}

Value emphasisStyle(const Words& words) {
    if (words.size() == 1) {
        if (words[0] == "none") return words[0];
        if (Value s = stringValue(words[0])) return s;
    }
    Value v = inOrder(words, {{"filled", "open"}, {"dot", "circle", "double-circle", "triangle", "sesame"}});
    if (v && v->starts_with("filled ")) return v->substr(7);
    return v;
}

Value emphasisPosition(const Words& words) {
    if (words.size() == 1 && words[0] == "auto") return words[0];
    Value v = inOrder(words, {{"over", "under"}, {"right", "left"}});
    if (!v || !(v->starts_with("over") || v->starts_with("under"))) return std::nullopt;
    if (v->ends_with(" right")) v->resize(v->size() - 6);
    return v;
}

enum class Kind : uint8_t {
    TextTransform, Autospace, WhiteSpaceTrim, Indent, HangingPunctuation, WordSpaceTransform, HyphenateCharacter,
    HyphenateLimitChars, HyphenateLimitLines, HyphenateLimitZone, TabSize, AutospaceSize, TextFit, Spacing, Combine,
    BoxEdge, LineFitEdge, InitialLetter, RubyPosition, EmphasisStyle, EmphasisPosition, UnderlinePosition, DecorationLine,
};

const std::unordered_map<std::string_view, Kind>& kinds() {
    static const std::unordered_map<std::string_view, Kind> table = {
        {"text-transform", Kind::TextTransform},
        {"text-autospace", Kind::Autospace},
        {"white-space-trim", Kind::WhiteSpaceTrim},
        {"text-indent", Kind::Indent},
        {"hanging-punctuation", Kind::HangingPunctuation},
        {"word-space-transform", Kind::WordSpaceTransform},
        {"hyphenate-character", Kind::HyphenateCharacter},
        {"hyphenate-limit-chars", Kind::HyphenateLimitChars},
        {"hyphenate-limit-lines", Kind::HyphenateLimitLines},
        {"hyphenate-limit-zone", Kind::HyphenateLimitZone},
        {"tab-size", Kind::TabSize},
        {"text-autospace-size", Kind::AutospaceSize},
        {"text-fit", Kind::TextFit},
        {"letter-spacing", Kind::Spacing},
        {"word-spacing", Kind::Spacing},
        {"text-combine-upright", Kind::Combine},
        {"text-box-edge", Kind::BoxEdge},
        {"line-fit-edge", Kind::LineFitEdge},
        {"initial-letter", Kind::InitialLetter},
        {"ruby-position", Kind::RubyPosition},
        {"text-emphasis-style", Kind::EmphasisStyle},
        {"text-emphasis-position", Kind::EmphasisPosition},
        {"text-underline-position", Kind::UnderlinePosition},
        {"text-decoration-line", Kind::DecorationLine},
    };
    return table;
}

Value valueOfKind(Kind kind, const Words& words) {
    const bool one = words.size() == 1;
    const std::string first = words.empty() ? std::string() : words[0];
    switch (kind) {
        case Kind::TextTransform:
            if (one && oneOf(first, {"none", "math-auto"})) return first;
            return inOrder(words, {{"capitalize", "uppercase", "lowercase"}, {"full-width"}, {"full-size-kana"}});
        case Kind::Autospace: {
            if (one && oneOf(first, {"normal", "auto", "no-autospace"})) return first;
            Value v = inOrder(words, {{"ideograph-alpha"}, {"ideograph-numeric"}, {"punctuation"}, {"insert", "replace"}});
            if (v && oneOf(*v, {"insert", "replace"})) return std::nullopt;
            return v;
        }
        case Kind::WhiteSpaceTrim:
            if (one && first == "none") return first;
            return inOrder(words, {{"discard-before"}, {"discard-after"}, {"discard-inner"}});
        case Kind::Indent: return textIndent(words);
        case Kind::HangingPunctuation: return hangingPunctuation(words);
        case Kind::WordSpaceTransform:
            if (one && first == "none") return first;
            return inOrder(words, {{"space", "ideographic-space"}, {"auto-phrase"}});
        case Kind::HyphenateCharacter:
            if (one && first == "auto") return first;
            return one ? stringValue(first) : std::nullopt;
        case Kind::HyphenateLimitChars: return hyphenateLimitChars(words);
        case Kind::HyphenateLimitLines: {
            if (one && first == "no-limit") return first;
            const auto n = one ? integerValue(first) : std::nullopt;
            return n && *n >= 0 ? Value(std::to_string(*n)) : std::nullopt;
        }
        case Kind::HyphenateLimitZone: return one ? lengthValue(first, true) : std::nullopt;
        case Kind::TabSize: {
            const Quantity q = one ? quantity(first) : Quantity();
            return q.ok && !q.percent && (q.function || q.n >= 0) ? Value(first) : std::nullopt;
        }
        case Kind::AutospaceSize: return one && quantity(first).number() ? Value(first) : std::nullopt;
        case Kind::TextFit: return textFit(words);
        case Kind::Spacing:
            if (one && first == "normal") return first;
            return one ? lengthValue(first, true) : std::nullopt;
        case Kind::Combine: return textCombine(words);
        case Kind::BoxEdge: return textEdge(words);
        case Kind::LineFitEdge:
            if (one && first == "leading") return first;
            return one && first == "auto" ? std::nullopt : textEdge(words);
        case Kind::InitialLetter: return initialLetter(words);
        case Kind::RubyPosition: return rubyPosition(words);
        case Kind::EmphasisStyle: return emphasisStyle(words);
        case Kind::EmphasisPosition: return emphasisPosition(words);
        case Kind::UnderlinePosition:
            if (one && first == "auto") return first;
            return inOrder(words, {{"from-font", "under"}, {"left", "right"}});
        case Kind::DecorationLine:
            if (one && oneOf(first, {"none", "spelling-error", "grammar-error"})) return first;
            return inOrder(words, {{"underline"}, {"overline"}, {"line-through"}, {"blink"}});
    }
    return std::nullopt;
}

struct WhiteSpaceWord {
    std::string_view word, collapse, wrap;
};
constexpr WhiteSpaceWord kWhiteSpace[] = {
    {"normal", "collapse", "wrap"},       {"pre", "preserve", "nowrap"},
    {"nowrap", "collapse", "nowrap"},     {"pre-wrap", "preserve", "wrap"},
    {"pre-line", "preserve-breaks", "wrap"}, {"break-spaces", "break-spaces", "wrap"},
};

std::vector<ExpandedDecl> declare(std::initializer_list<ExpandedDecl> list) { return list; }

std::vector<ExpandedDecl> expandWhiteSpace(const Words& words) {
    if (words.size() == 1)
        for (const WhiteSpaceWord& w : kWhiteSpace)
            if (words[0] == w.word)
                return declare({{"white-space-collapse", std::string(w.collapse)},
                                {"text-wrap-mode", std::string(w.wrap)},
                                {"white-space-trim", "none"}});
    std::string collapse, wrap;
    Words trim;
    for (const std::string& w : words) {
        if (textValue("white-space-collapse", w)) {
            if (!std::exchange(collapse, w).empty()) return {};
        } else if (textValue("text-wrap-mode", w)) {
            if (!std::exchange(wrap, w).empty()) return {};
        } else {
            trim.push_back(w);
        }
    }
    const Value trimmedValue = trim.empty() ? Value("none") : textValue("white-space-trim", join(trim));
    if (!trimmedValue) return {};
    return declare({{"white-space-collapse", collapse.empty() ? "collapse" : collapse},
                    {"text-wrap-mode", wrap.empty() ? "wrap" : wrap},
                    {"white-space-trim", *trimmedValue}});
}

std::vector<ExpandedDecl> expandTextWrap(const Words& words) {
    std::string mode, style;
    for (const std::string& w : words) {
        if (textValue("text-wrap-mode", w)) {
            if (!std::exchange(mode, w).empty()) return {};
        } else if (!textValue("text-wrap-style", w) || !std::exchange(style, w).empty()) {
            return {};
        }
    }
    return declare({{"text-wrap-mode", mode.empty() ? "wrap" : mode}, {"text-wrap-style", style.empty() ? "auto" : style}});
}

std::vector<ExpandedDecl> expandTextSpacing(const Words& words) {
    std::string trim;
    Words autospace;
    size_t normals = 0;
    if (words.size() == 1 && words[0] == "none")
        return declare({{"text-spacing-trim", "space-all"}, {"text-autospace", "no-autospace"}});
    if (words.size() == 1 && words[0] == "auto")
        return declare({{"text-spacing-trim", "auto"}, {"text-autospace", "auto"}});
    for (const std::string& w : words) {
        if (w == "auto") return {};
        if (w == "normal") {
            ++normals;
        } else if (textValue("text-spacing-trim", w)) {
            if (!std::exchange(trim, w).empty()) return {};
        } else {
            autospace.push_back(w);
        }
    }
    const Value space = autospace.empty() ? Value("normal") : textValue("text-autospace", join(autospace));
    // `normal` is of whichever of the two is not said.
    if (!space || normals > size_t{trim.empty()} + size_t{autospace.empty()}) return {};
    return declare({{"text-spacing-trim", trim.empty() ? "normal" : trim}, {"text-autospace", *space}});
}

std::vector<ExpandedDecl> expandTextBox(const Words& words) {
    if (words.size() == 1 && words[0] == "normal") return declare({{"text-box-trim", "none"}, {"text-box-edge", "auto"}});
    std::string trim;
    Words edge;
    for (size_t i = 0; i < words.size(); ++i) {
        if (textValue("text-box-trim", words[i])) {
            // The edge's two words stand together.
            if (!trim.empty() || (i == 1 && words.size() == 3)) return {};
            trim = words[i];
        } else {
            edge.push_back(words[i]);
        }
    }
    const Value e = edge.empty() ? Value("auto") : textValue("text-box-edge", join(edge));
    if (!e) return {};
    return declare({{"text-box-trim", trim.empty() ? "trim-both" : trim}, {"text-box-edge", *e}});
}

}  // namespace

bool isTextProperty(std::string_view property) {
    return oneWord().count(property) != 0 || kinds().count(property) != 0 || isTextShorthand(property);
}

std::optional<std::string> textValue(std::string_view property, std::string_view value) {
    const Words words = wordsOf(value);
    if (words.empty()) return std::nullopt;
    if (words.size() == 1 && isWide(words[0])) return words[0];
    if (const auto it = oneWord().find(property); it != oneWord().end()) {
        if (words.size() != 1 || std::find(it->second.begin(), it->second.end(), words[0]) == it->second.end())
            return std::nullopt;
        if (words[0] == "sideways-right") return "sideways";
        return words[0];
    }
    if (const auto it = kinds().find(property); it != kinds().end()) return valueOfKind(it->second, words);
    if (!isTextShorthand(property)) return std::nullopt;
    const auto parts = expandTextShorthand(property, value);
    if (parts.empty()) return std::nullopt;
    return textShorthandValue(property, [&](std::string_view longhand) {
        for (const ExpandedDecl& d : parts)
            if (d.property == longhand) return d.value;
        return std::string();
    });
}

const std::vector<std::string_view>& textShorthandLonghands(std::string_view property) {
    static const std::vector<std::string_view> whiteSpace = {"white-space-collapse", "text-wrap-mode", "white-space-trim"},
                                               wrap = {"text-wrap-mode", "text-wrap-style"},
                                               spacing = {"text-spacing-trim", "text-autospace"},
                                               box = {"text-box-trim", "text-box-edge"}, none = {};
    if (property == "white-space") return whiteSpace;
    if (property == "text-wrap") return wrap;
    if (property == "text-spacing") return spacing;
    if (property == "text-box") return box;
    return none;
}

bool isTextShorthand(std::string_view property) { return !textShorthandLonghands(property).empty(); }

std::vector<ExpandedDecl> expandTextShorthand(std::string_view property, std::string_view value) {
    const Words words = wordsOf(value);
    if (words.empty() || !isTextShorthand(property)) return {};
    if ((words.size() == 1 && isWide(words[0])) || hasValueFunctions(value)) {
        std::vector<ExpandedDecl> out;
        for (const std::string_view longhand : textShorthandLonghands(property))
            out.push_back({std::string(longhand), words.size() == 1 ? words[0] : std::string(trimmed(value))});
        return out;
    }
    if (property == "white-space") return expandWhiteSpace(words);
    if (property == "text-wrap") return expandTextWrap(words);
    if (property == "text-spacing") return expandTextSpacing(words);
    return expandTextBox(words);
}

std::string_view layoutWhiteSpace(std::string_view collapse, std::string_view wrapMode) {
    for (const WhiteSpaceWord& w : kWhiteSpace)
        if (w.collapse == collapse && w.wrap == wrapMode) return w.word;
    if (collapse == "preserve-breaks") return "pre-line";
    return wrapMode == "nowrap" ? "pre" : "pre-wrap";
}

std::string textShorthandValue(std::string_view property,
                               const std::function<std::string(std::string_view longhand)>& get) {
    Words v;
    for (const std::string_view longhand : textShorthandLonghands(property)) {
        v.push_back(get(longhand));
        if (v.back().empty()) return {};
    }
    if (v.empty()) return {};
    const auto wide = std::find_if(v.begin(), v.end(), [](const std::string& s) { return isWide(s); });
    if (wide != v.end())
        return std::all_of(v.begin(), v.end(), [&](const std::string& s) { return s == *wide; }) ? *wide : std::string();
    if (property == "white-space") {
        if (v[2] == "none") {
            for (const WhiteSpaceWord& w : kWhiteSpace)
                if (w.collapse == v[0] && w.wrap == v[1]) return std::string(w.word);
            return v[1] == "wrap" ? v[0] : v[0] + " " + v[1];
        }
        return join({v[0] == "collapse" ? "" : v[0], v[1] == "wrap" ? "" : v[1], v[2]});
    }
    if (property == "text-wrap") {
        if (v[1] == "auto") return v[0];
        return v[0] == "wrap" ? v[1] : join(v);
    }
    if (property == "text-spacing") {
        if (v[0] == "auto" || v[1] == "auto") return v[0] == v[1] ? "auto" : "";
        if (v[0] == "space-all" && v[1] == "no-autospace") return "none";
        if (v[1] == "normal") return v[0];
        return v[0] == "normal" ? v[1] : join(v);
    }
    if (v[0] == "none" && v[1] == "auto") return "normal";
    if (v[1] == "auto") return v[0];
    return v[0] == "trim-both" ? v[1] : join(v);
}

}  // namespace htmlayout::css
