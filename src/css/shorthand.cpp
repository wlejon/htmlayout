#include "css/font_variants.h"
#include "css/length.h"
#include "css/properties.h"
#include "css/shorthand_internal.h"
#include "css/text_values.h"
#include "css/units.h"
#include "css/value_functions.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <stdexcept>
#include <string_view>

namespace htmlayout::css {

namespace {

// Safe integer parsing that returns a default on failure.
int safeStoi(const std::string& s, int defaultVal = 0) {
    try {
        return std::stoi(s);
    } catch (...) {
        return defaultVal;
    }
}

// Split a CSS value string into whitespace-separated parts,
// respecting quoted strings and parenthesized groups.
std::vector<std::string> splitValue(const std::string& value) {
    std::vector<std::string> parts;
    std::string current;
    int parenDepth = 0;
    bool inQuote = false;
    char quoteChar = 0;

    for (size_t i = 0; i < value.size(); i++) {
        char c = value[i];
        if (inQuote) {
            current += c;
            if (c == quoteChar) inQuote = false;
            continue;
        }
        if (c == '"' || c == '\'') {
            inQuote = true;
            quoteChar = c;
            current += c;
            continue;
        }
        if (c == '(') { parenDepth++; current += c; continue; }
        if (c == ')') { parenDepth--; current += c; continue; }
        if (parenDepth > 0) { current += c; continue; }
        if (std::isspace(static_cast<unsigned char>(c))) {
            if (!current.empty()) {
                parts.push_back(current);
                current.clear();
            }
            continue;
        }
        current += c;
    }
    if (!current.empty()) parts.push_back(current);
    return parts;
}

// Resolve 1-4 values into top/right/bottom/left per CSS box model.
struct BoxValues {
    std::string top, right, bottom, left;
};

BoxValues resolveBoxValues(const std::vector<std::string>& parts) {
    BoxValues bv;
    switch (parts.size()) {
        case 1:
            bv.top = bv.right = bv.bottom = bv.left = parts[0];
            break;
        case 2:
            bv.top = bv.bottom = parts[0];
            bv.right = bv.left = parts[1];
            break;
        case 3:
            bv.top = parts[0];
            bv.right = bv.left = parts[1];
            bv.bottom = parts[2];
            break;
        default:
            bv.top = parts[0];
            bv.right = parts[1];
            bv.bottom = parts[2];
            bv.left = parts.size() > 3 ? parts[3] : parts[2];
            break;
    }
    return bv;
}

// Expand 1-4 value box shorthand using a prefix (e.g. "margin", "padding")
// or a prefix+suffix pattern (e.g. "border-" + side + "-width").
void expandBoxShorthand(const std::string& prefix,
                        const std::vector<std::string>& parts,
                        std::vector<ExpandedDecl>& out) {
    auto bv = resolveBoxValues(parts);
    out.push_back({prefix + "-top", bv.top});
    out.push_back({prefix + "-right", bv.right});
    out.push_back({prefix + "-bottom", bv.bottom});
    out.push_back({prefix + "-left", bv.left});
}

// Expand 1-4 value shorthand for border sub-properties like border-width,
// border-style, border-color where longhand names are "border-{side}-{suffix}".
void expandBorderBoxShorthand(const std::string& suffix,
                              const std::vector<std::string>& parts,
                              std::vector<ExpandedDecl>& out) {
    auto bv = resolveBoxValues(parts);
    out.push_back({"border-top-" + suffix, bv.top});
    out.push_back({"border-right-" + suffix, bv.right});
    out.push_back({"border-bottom-" + suffix, bv.bottom});
    out.push_back({"border-left-" + suffix, bv.left});
}

std::string asciiLower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool isWideKeyword(const std::string& v) {
    return v == "inherit" || v == "initial" || v == "unset" || v == "revert" || v == "revert-layer" || v == "revert-rule";
}

// The first of `c` in `v` that stands in no parentheses and no string.
size_t findOutside(const std::string& v, char c) {
    int depth = 0;
    char quote = 0;
    for (size_t i = 0; i < v.size(); ++i) {
        if (quote) {
            if (v[i] == quote) quote = 0;
        } else if (v[i] == '"' || v[i] == '\'') {
            quote = v[i];
        } else if (v[i] == '(') {
            ++depth;
        } else if (v[i] == ')') {
            --depth;
        } else if (v[i] == c && depth == 0) {
            return i;
        }
    }
    return std::string::npos;
}

// The value of a place-* property that starts at parts[i]: one word, or two
// (`first baseline`, `safe center`, `legacy left`). Leaves i after it.
std::string takeAlignment(const std::vector<std::string>& parts, size_t& i) {
    std::string out = parts[i++];
    if (i >= parts.size()) return out;
    const std::string first = asciiLower(out), next = asciiLower(parts[i]);
    const auto side = [](const std::string& s) { return s == "left" || s == "right" || s == "center"; };
    if (first == "first" || first == "last" || first == "safe" || first == "unsafe" ||
        (first == "legacy" && side(next)) ||
        (next == "legacy" && side(first) && !(i + 1 < parts.size() && side(asciiLower(parts[i + 1])))))
        out += " " + parts[i++];
    return out;
}

bool isBorderStyle(const std::string& value) {
    const std::string v = asciiLower(value);
    return v == "none" || v == "hidden" || v == "dotted" || v == "dashed" ||
           v == "solid" || v == "double" || v == "groove" || v == "ridge" ||
           v == "inset" || v == "outset";
}

bool isBorderWidth(const std::string& value) {
    const std::string v = asciiLower(value);
    if (v == "thin" || v == "medium" || v == "thick" || isLengthMathFunction(v)) return true;
    if (v.empty()) return false;
    size_t i = 0;
    if (v[i] == '-' || v[i] == '+') i++;
    bool hasDigit = false;
    while (i < v.size() && (std::isdigit(static_cast<unsigned char>(v[i])) || v[i] == '.')) {
        hasDigit = true;
        i++;
    }
    if (!hasDigit) return false;
    if (v[i] == 'e' && i + 1 < v.size() &&
        (std::isdigit(static_cast<unsigned char>(v[i + 1])) || ((v[i + 1] == '-' || v[i + 1] == '+') && i + 2 < v.size()))) {
        for (i += 2; i < v.size() && std::isdigit(static_cast<unsigned char>(v[i]));) ++i;
    }
    const std::string unit = v.substr(i);
    return unit.empty() || unit == "%" || isLengthUnitName(unit);
}

enum class BorderPart { Width, Style, Color };

BorderPart classifyBorderToken(const std::string& v) {
    if (isBorderStyle(v)) return BorderPart::Style;
    if (isBorderWidth(v)) return BorderPart::Width;
    return BorderPart::Color;
}

// Parse "width style color" tokens into their classified parts.
struct BorderComponents {
    std::string width = "medium";
    std::string style = "none";
    std::string color = "currentcolor";
};

BorderComponents parseBorderTokens(const std::vector<std::string>& parts) {
    BorderComponents bc;
    for (auto& p : parts) {
        switch (classifyBorderToken(p)) {
            case BorderPart::Width: bc.width = p; break;
            case BorderPart::Style: bc.style = asciiLower(p); break;
            case BorderPart::Color: bc.color = p; break;
        }
    }
    return bc;
}

void expandBorder(const std::vector<std::string>& parts,
                  std::vector<ExpandedDecl>& out) {
    auto bc = parseBorderTokens(parts);
    const char* sides[] = {"top", "right", "bottom", "left"};
    for (auto side : sides) {
        out.push_back({std::string("border-") + side + "-width", bc.width});
        out.push_back({std::string("border-") + side + "-style", bc.style});
        out.push_back({std::string("border-") + side + "-color", bc.color});
    }
    // Per spec the `border` shorthand also resets border-image. Resetting the
    // source alone is what disables border-image painting (the remaining
    // longhands are inert without a source), and it keeps the expansion of
    // this very common shorthand small.
    out.push_back({"border-image-source", "none"});
}

// border-image shorthand:
//   <source> || <slice> [/ <width>]? [/ <outset>]? || <repeat>
// e.g. `url(x.png) 30 fill / 20px / 5 round space`. Token classes are
// unambiguous (url()/gradient()/none = source, the four tiling keywords =
// repeat, `fill` belongs to slice), so source and repeat may appear anywhere;
// the numeric groups are assigned slice -> width -> outset in slash order.
// Always emits all five longhands (shorthand semantics reset the rest).
void expandBorderImage(const std::string& value,
                       std::vector<ExpandedDecl>& out) {
    // Tokenize: whitespace-separated at paren/quote depth 0; '/' is its own
    // token at depth 0 (slashes inside url(...) paths stay put).
    std::vector<std::string> toks;
    {
        std::string t;
        int depth = 0;
        bool inQ = false;
        char qc = 0;
        for (char c : value) {
            if (inQ) { t += c; if (c == qc) inQ = false; continue; }
            if (c == '"' || c == '\'') { inQ = true; qc = c; t += c; continue; }
            if (c == '(') { ++depth; t += c; continue; }
            if (c == ')') { --depth; t += c; continue; }
            if (depth == 0 && std::isspace(static_cast<unsigned char>(c))) {
                if (!t.empty()) { toks.push_back(t); t.clear(); }
                continue;
            }
            if (depth == 0 && c == '/') {
                if (!t.empty()) { toks.push_back(t); t.clear(); }
                toks.push_back("/");
                continue;
            }
            t += c;
        }
        if (!t.empty()) toks.push_back(t);
    }

    std::string source = "none";
    std::vector<std::string> slice, width, outset, repeat;
    bool fill = false;
    int slot = 0;  // 0 = slice, 1 = width, 2 = outset
    for (auto& t : toks) {
        std::string lower = t;
        for (auto& ch : lower)
            ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        if (t == "/") { if (slot < 2) ++slot; continue; }
        if (lower == "none") { source = "none"; continue; }
        if (lower.compare(0, 4, "url(") == 0 ||
            lower.compare(0, 6, "image(") == 0 ||
            lower.find("-gradient(") != std::string::npos ||
            lower.compare(0, 16, "linear-gradient(") == 0 ||
            lower.compare(0, 16, "radial-gradient(") == 0 ||
            lower.compare(0, 15, "conic-gradient(") == 0) {
            source = t;
            continue;
        }
        if (lower == "stretch" || lower == "repeat" || lower == "round" ||
            lower == "space") {
            if (repeat.size() < 2) repeat.push_back(lower);
            continue;
        }
        if (lower == "fill") { fill = true; continue; }
        if (slot == 0) slice.push_back(t);
        else if (slot == 1) width.push_back(t);
        else outset.push_back(t);
    }

    auto join = [](const std::vector<std::string>& v) {
        std::string s;
        for (size_t i = 0; i < v.size(); ++i) {
            if (i) s += " ";
            s += v[i];
        }
        return s;
    };
    std::string sliceVal = slice.empty() ? "100%" : join(slice);
    if (fill) sliceVal += " fill";
    out.push_back({"border-image-source", source});
    out.push_back({"border-image-slice", sliceVal});
    out.push_back({"border-image-width", width.empty() ? "1" : join(width)});
    out.push_back({"border-image-outset", outset.empty() ? "0" : join(outset)});
    out.push_back({"border-image-repeat", repeat.empty() ? "stretch" : join(repeat)});
}

void expandBorderSide(const std::string& side,
                      const std::vector<std::string>& parts,
                      std::vector<ExpandedDecl>& out) {
    auto bc = parseBorderTokens(parts);
    out.push_back({"border-" + side + "-width", bc.width});
    out.push_back({"border-" + side + "-style", bc.style});
    out.push_back({"border-" + side + "-color", bc.color});
}

bool isFontWeight(const std::string& v) {
    if (v == "normal" || v == "bold" || v == "bolder" || v == "lighter") return true;
    if (v.empty() || v.size() > 4) return false;
    for (char c : v) if (!std::isdigit(static_cast<unsigned char>(c))) return false;
    const int n = safeStoi(v);
    return n >= 1 && n <= 1000;
}

bool isFontStyle(const std::string& v) {
    return v == "italic" || v == "oblique";
}

bool isAngle(const std::string& v) {
    if (v.empty() || (!std::isdigit(static_cast<unsigned char>(v[0])) && v[0] != '.' && v[0] != '-' && v[0] != '+' && v.back() != ')'))
        return false;
    for (const char* unit : {"deg", "rad", "turn"})   // (rad: grad too)
        if (v.find(unit) != std::string::npos) return true;
    return false;
}

// line-clamp (CSS Overflow 4):
//   none | auto | [ <integer [1,∞]> || <'block-ellipsis'> ] -webkit-legacy?
// into max-lines / block-ellipsis / continue. An invalid value expands to
// nothing, so the declaration is dropped.
void expandLineClamp(const std::vector<std::string>& parts, std::vector<ExpandedDecl>& out) {
    auto emit = [&](std::string maxLines, std::string ellipsis, std::string cont) {
        out.push_back({"max-lines", std::move(maxLines)});
        out.push_back({"block-ellipsis", std::move(ellipsis)});
        out.push_back({"continue", std::move(cont)});
    };
    if (parts.size() == 1) {
        std::string v = asciiLower(parts[0]);
        if (v == "inherit" || v == "initial" || v == "unset" || v == "revert" ||
            v == "revert-layer") {
            emit(v, v, v);
            return;
        }
        if (v == "none") { emit("none", "no-ellipsis", "auto"); return; }
        if (v == "auto") { emit("none", "auto", "collapse"); return; }
    }
    std::string count, ellipsis;
    bool legacy = false;
    for (size_t i = 0; i < parts.size(); i++) {
        const std::string& p = parts[i];
        std::string lower = asciiLower(p);
        if (legacy) return;  // -webkit-legacy comes last
        if (lower == "-webkit-legacy") {
            if (i == 0) return;  // needs something to modify
            legacy = true;
            continue;
        }
        bool digits = !p.empty() && std::all_of(p.begin(), p.end(), [](char c) {
            return c >= '0' && c <= '9';
        });
        if (digits || (p.size() > 1 && p[0] == '+' &&
                       std::all_of(p.begin() + 1, p.end(), [](char c) {
                           return c >= '0' && c <= '9';
                       }))) {
            if (!count.empty()) return;
            std::string d = p[0] == '+' ? p.substr(1) : p;
            size_t nz = d.find_first_not_of('0');
            if (nz == std::string::npos) return;  // 0 is out of range
            count = d.substr(nz);
            continue;
        }
        bool isString = p.size() >= 2 && (p[0] == '"' || p[0] == '\'') && p.back() == p[0];
        if (isString || lower == "auto" || lower == "no-ellipsis") {
            if (!ellipsis.empty()) return;
            ellipsis = isString ? p : lower;
            continue;
        }
        return;
    }
    if (count.empty() && ellipsis.empty()) return;
    emit(count.empty() ? "none" : count, ellipsis.empty() ? "auto" : ellipsis,
         legacy ? "-webkit-legacy" : "collapse");
}

std::vector<ExpandedDecl> expandValue(const std::string& property, const std::string& value);

} // anonymous namespace

std::vector<ExpandedDecl> expandShorthand(const std::string& property,
                                           const std::string& value) {
    if (!isShorthandProperty(property))
        return {{property, value}};
    if (const std::string_view now = aliasedProperty(property); !now.empty()) return expandShorthand(std::string(now), value);
    std::vector<ExpandedDecl> out = expandValue(property, value);
    // A CSS-wide keyword sets every longhand to itself (CSS Cascade 4 §7.3).
    if (value.size() <= 12)
        if (std::string kw = asciiLower(value); isWideKeyword(kw))
            for (ExpandedDecl& d : out) d.value = kw;
    return out;
}

namespace {

std::vector<ExpandedDecl> expandValue(const std::string& property, const std::string& value) {
    if (isPaintShorthand(property)) return expandPaintShorthand(property, value);
    if (property == "all") return expandAllShorthand(value);
    if (property == "position-try") return expandPositionTryShorthand(value);

    if (isTextShorthand(property)) return expandTextShorthand(property, value);

    auto parts = splitValue(value);
    if (parts.empty()) return {{property, value}};

    if (property == "line-clamp") {
        std::vector<ExpandedDecl> out;
        expandLineClamp(parts, out);
        return out;
    }

    if (property == "margin") {
        std::vector<ExpandedDecl> out;
        expandBoxShorthand("margin", parts, out);
        return out;
    }
    if (property == "padding") {
        std::vector<ExpandedDecl> out;
        expandBoxShorthand("padding", parts, out);
        return out;
    }

    if (property == "scroll-padding" || property == "scroll-margin") {
        std::vector<ExpandedDecl> out;
        expandBoxShorthand(property, parts, out);
        return out;
    }
    if (property == "inset") {
        auto bv = resolveBoxValues(parts);
        return {{"top", bv.top}, {"right", bv.right}, {"bottom", bv.bottom}, {"left", bv.left}};
    }

    if (property == "border-width") {
        std::vector<ExpandedDecl> out;
        expandBorderBoxShorthand("width", parts, out);
        return out;
    }
    if (property == "border-style") {
        std::vector<ExpandedDecl> out;
        expandBorderBoxShorthand("style", parts, out);
        return out;
    }
    if (property == "border-color") {
        std::vector<ExpandedDecl> out;
        expandBorderBoxShorthand("color", parts, out);
        return out;
    }

    if (property == "border") {
        std::vector<ExpandedDecl> out;
        expandBorder(parts, out);
        return out;
    }

    if (property == "border-image") {
        std::vector<ExpandedDecl> out;
        expandBorderImage(value, out);
        return out;
    }
    // mask-border: border-image's syntax, and a mode.
    if (property == "mask-border") {
        std::string mode = "alpha", rest;
        for (const auto& p : parts) {
            if (p == "alpha" || p == "luminance") mode = p;
            else rest += (rest.empty() ? "" : " ") + p;
        }
        std::vector<ExpandedDecl> out;
        expandBorderImage(rest, out);
        for (auto& d : out) d.property.replace(0, 12, "mask-border");  // of "border-image-…"
        out.push_back({"mask-border-mode", mode});
        return out;
    }

    if (property == "border-top" || property == "border-right" ||
        property == "border-bottom" || property == "border-left") {
        std::vector<ExpandedDecl> out;
        std::string side = property.substr(7); // after "border-"
        expandBorderSide(side, parts, out);
        return out;
    }

    if (isFlexShorthand(property)) return expandFlexShorthand(property, value);

    if (property == "gap") {
        std::vector<ExpandedDecl> out;
        out.push_back({"row-gap", parts[0]});
        out.push_back({"column-gap", parts.size() > 1 ? parts[1] : parts[0]});
        return out;
    }

    if (property == "-webkit-text-stroke") {
        std::string width = "0", color = "currentcolor";
        for (const auto& p : parts) (isBorderWidth(p) ? width : color) = p;
        return {{"-webkit-text-stroke-width", width}, {"-webkit-text-stroke-color", color}};
    }

    if (property == "font-variant" || property == "font-synthesis") {
        const bool variant = property == "font-variant";
        std::vector<ExpandedDecl> out;
        const bool later = hasValueFunctions(value);  // var() and the like: each longhand is to wait for it
        const std::string kw = later ? value : parts.size() == 1 ? asciiLower(parts[0]) : std::string();
        const bool wide = later || kw == "inherit" || kw == "initial" || kw == "unset" || kw == "revert" || kw == "revert-layer";
        // For a keyword that sets every longhand, those of any valid value.
        const std::string_view from = !wide ? std::string_view(value) : variant ? "normal" : "none";
        for (auto& [name, v] : variant ? expandFontVariant(from) : expandFontSynthesis(from))
            out.push_back({std::move(name), wide ? kw : std::move(v)});
        return out;
    }

    if (property == "font") {
        std::vector<ExpandedDecl> out;
        // A CSS-wide keyword sets every longhand to itself (CSS Cascade 4
        // §7.3) — `button { font: inherit }` inherits family, size, weight,
        // style and line-height alike.
        if (parts.size() == 1) {
            std::string kw = asciiLower(parts[0]);
            if (kw == "inherit" || kw == "initial" || kw == "unset" || kw == "revert" ||
                kw == "revert-layer") {
                for (const char* p : {"font-style", "font-weight", "font-size", "line-height",
                                      "font-family", "font-stretch", "font-variant-caps",
                                      "font-variant-numeric", "font-kerning", "font-variant-ligatures",
                                      "font-variant-east-asian", "font-variant-position",
                                      "font-variant-alternates", "font-variation-settings",
                                      "font-optical-sizing", "font-size-adjust", "font-palette"})
                    out.push_back({p, kw});
                return out;
            }
        }
        std::string fontStyle = "normal", fontWeight = "normal", fontVariant = "normal",
                    fontStretch = "normal", fontSize = "16px", lineHeight = "normal", fontFamily;

        // [ style || variant || weight || stretch ]? size [ / line-height ]? family
        // (CSS Fonts 4 §2.8): the leading keywords come in any order, and
        // `normal` stands for whichever of them is not otherwise given.
        size_t i = 0;
        for (; i + 1 < parts.size(); ++i) {
            const std::string kw = asciiLower(parts[i]);
            if (kw == "normal") continue;
            if (isFontStyle(kw)) {
                fontStyle = kw;
                // oblique <angle>
                if (kw == "oblique" && i + 2 < parts.size() && isAngle(asciiLower(parts[i + 1])))
                    fontStyle += " " + parts[++i];
                continue;
            }
            if (kw == "small-caps") { fontVariant = kw; continue; }
            if (isFontWeight(kw)) { fontWeight = kw; continue; }
            if (kw == "ultra-condensed" || kw == "extra-condensed" || kw == "condensed" ||
                kw == "semi-condensed" || kw == "semi-expanded" || kw == "expanded" ||
                kw == "extra-expanded" || kw == "ultra-expanded") { fontStretch = kw; continue; }
            break;
        }
        if (i < parts.size()) {
            // size, then an optional line-height written `14px/1.5`,
            // `14px / 1.5`, `14px /1.5` or `14px/ 1.5`.
            const std::string sizeStr = parts[i++];
            const size_t slashPos = findOutside(sizeStr, '/');
            if (slashPos != std::string::npos) {
                fontSize = sizeStr.substr(0, slashPos);
                lineHeight = sizeStr.substr(slashPos + 1);
                if (lineHeight.empty() && i < parts.size()) lineHeight = parts[i++];
            } else {
                fontSize = sizeStr;
                if (i < parts.size() && parts[i][0] == '/') {
                    lineHeight = parts[i].substr(1);
                    ++i;
                    if (lineHeight.empty() && i < parts.size()) lineHeight = parts[i++];
                }
            }
        }
        for (; i < parts.size(); i++) {
            if (!fontFamily.empty()) fontFamily += " ";
            fontFamily += parts[i];
        }
        // The fonts of the system's own controls, each one word for them all.
        if (const std::string kw = parts.size() == 1 ? asciiLower(parts[0]) : std::string();
            kw == "caption" || kw == "icon" || kw == "menu" || kw == "message-box" || kw == "small-caption" || kw == "status-bar") {
            fontSize = "13.3333px";
            fontFamily = "system-ui";
        }
        if (fontFamily.empty()) fontFamily = "sans-serif";

        out.push_back({"font-style", fontStyle});
        out.push_back({"font-weight", fontWeight});
        out.push_back({"font-size", fontSize});
        out.push_back({"line-height", lineHeight});
        out.push_back({"font-family", fontFamily});
        out.push_back({"font-stretch", fontStretch});
        // The shorthand resets font-kerning and every font-variant-* longhand
        // (CSS Fonts 4 §2.8); font-feature-settings is not one of its subproperties.
        out.push_back({"font-variant-caps", fontVariant});
        out.push_back({"font-variant-numeric", "normal"});
        out.push_back({"font-kerning", "auto"});
        for (const char* p : {"font-variant-ligatures", "font-variant-east-asian", "font-variant-position",
                              "font-variant-alternates", "font-variation-settings", "font-palette"})
            out.push_back({p, "normal"});
        out.push_back({"font-optical-sizing", "auto"});
        out.push_back({"font-size-adjust", "none"});
        return out;
    }

    // SVG's marker: one value for the start, the middles and the end.
    if (property == "marker") return {{"marker-start", value}, {"marker-mid", value}, {"marker-end", value}};

    if (property == "list-style") {
        std::string type, position = "outside", image;
        bool none = false;
        for (auto& p : parts) {
            const std::string lw = asciiLower(p);
            if (lw == "inside" || lw == "outside") position = lw;
            else if (lw == "none") none = true;
            else if (p[0] != '"' && p[0] != '\'' && lw.back() == ')' && lw.rfind("symbols(", 0) != 0) image = p;
            else type = p;
        }
        // `none` is whichever of the two is not given, or both.
        if (type.empty()) type = none ? "none" : "disc";
        if (image.empty()) image = "none";
        return {{"list-style-type", type}, {"list-style-position", position}, {"list-style-image", image}};
    }

    if (property == "overflow") {
        // overflow shorthand: 1 value = both axes; 2 values = x y
        std::string x = parts[0];
        std::string y = parts.size() > 1 ? parts[1] : parts[0];
        return {{"overflow", x}, {"overflow-x", x}, {"overflow-y", y}};
    }

    // border-radius shorthand: 1-4 values -> individual corners
    if (property == "border-radius") {
        // Each corner has its horizontal radius, and its vertical one (after
        // the '/') where that is another.
        const size_t slash = findOutside(value, '/');
        const std::vector<std::string> across = splitValue(value.substr(0, slash));
        const std::vector<std::string> down =
            slash == std::string::npos ? std::vector<std::string>{} : splitValue(value.substr(slash + 1));
        if (across.empty()) return {};
        const BoxValues h = resolveBoxValues(across), v = resolveBoxValues(down.empty() ? across : down);
        const auto corner = [](const std::string& x, const std::string& y) { return x == y ? x : x + " " + y; };
        return {{"border-top-left-radius", corner(h.top, v.top)},
                {"border-top-right-radius", corner(h.right, v.right)},
                {"border-bottom-right-radius", corner(h.bottom, v.bottom)},
                {"border-bottom-left-radius", corner(h.left, v.left)}};
    }

    // outline shorthand
    if (property == "outline") {
        std::vector<ExpandedDecl> out;
        std::string width = "medium", style = "none", color = "currentcolor";
        for (auto& p : parts) {
            if (const std::string lw = asciiLower(p); lw == "auto" || isBorderStyle(lw)) style = lw;
            else if (isBorderWidth(p)) width = p;
            else color = p;
        }
        out.push_back({"outline-width", width});
        out.push_back({"outline-style", style});
        out.push_back({"outline-color", color});
        return out;
    }

    // text-decoration shorthand (CSS Text Decoration 4 §2.3):
    //   <'text-decoration-line'> || <'text-decoration-style'> ||
    //   <'text-decoration-color'> || <'text-decoration-thickness'>
    // Emits the shorthand itself (preserving computed["text-decoration"])
    // alongside the four longhands.
    if (property == "text-decoration") {
        std::vector<ExpandedDecl> out;
        if (parts.size() == 1) {
            std::string lw = asciiLower(parts[0]);
            if (lw == "inherit" || lw == "initial" || lw == "unset" ||
                lw == "revert" || lw == "revert-layer") {
                out.push_back({"text-decoration", lw});
                out.push_back({"text-decoration-line", lw});
                out.push_back({"text-decoration-style", lw});
                out.push_back({"text-decoration-color", lw});
                out.push_back({"text-decoration-thickness", lw});
                return out;
            }
        }
        std::string line, style = "solid", color = "currentcolor", thickness = "auto";
        for (const auto& p : parts) {
            std::string lw = asciiLower(p);
            if (lw == "none" || lw == "underline" || lw == "overline" ||
                lw == "line-through" || lw == "blink") {
                if (lw == "none") {
                    line = "none";
                } else {
                    if (!line.empty() && line != "none") line += " ";
                    else line.clear();
                    line += lw;
                }
            } else if (lw == "solid" || lw == "double" || lw == "dotted" ||
                       lw == "dashed" || lw == "wavy") {
                style = lw;
            } else if (lw == "auto" || lw == "from-font" ||
                       (!p.empty() && (std::isdigit(static_cast<unsigned char>(p[0])) ||
                                       p[0] == '.' || p[0] == '+' || p[0] == '-')) ||
                       lw.rfind("calc(", 0) == 0 || lw.rfind("min(", 0) == 0 ||
                       lw.rfind("max(", 0) == 0 || lw.rfind("clamp(", 0) == 0) {
                thickness = p;
            } else {
                color = p;
            }
        }
        if (line.empty()) line = "none";
        out.push_back({"text-decoration", value});
        out.push_back({"text-decoration-line", line});
        out.push_back({"text-decoration-style", style});
        out.push_back({"text-decoration-color", color});
        out.push_back({"text-decoration-thickness", thickness});
        return out;
    }

    // transition shorthand: the full value plus the five longhands.
    if (property == "transition") {
        return expandTransitionShorthand(value);
    }

    // animation shorthand: the full value (for getComputedStyle().animation)
    // plus the eight longhands, each a comma list with one entry per layer.
    if (property == "animation") return expandAnimationShorthand(value);
    if (property == "text-emphasis") return expandTextEmphasisShorthand(value);
    if (isMotionShorthand(property)) return expandMotionShorthand(property, value);

    // columns shorthand: column-width column-count
    if (property == "columns") {
        std::vector<ExpandedDecl> out;
        std::string width = "auto", count = "auto";
        for (auto& p : parts) {
            // Numeric-only values are column-count; values with units are column-width
            bool isNumber = true;
            for (char c : p) {
                if (!std::isdigit(static_cast<unsigned char>(c)) && c != '.') {
                    isNumber = false;
                    break;
                }
            }
            if (p == "auto") continue;
            if (isNumber) count = p;
            else width = p;
        }
        out.push_back({"column-width", width});
        out.push_back({"column-count", count});
        return out;
    }

    if (isGridShorthand(property)) return expandGridShorthand(property, value);

    // grid-template: none | <rows> / <columns> | [ <names>? "areas" <size>?
    // <names>? ]+ [ / <columns> ]? — a row with no size is auto.
    if (property == "grid-template") {
        std::string rows, areas, columns;
        std::string* into = &rows;
        bool sized = true;
        const auto add = [](std::string& to, std::string_view s) {
            if (!to.empty()) to += ' ';
            to += s;
        };
        for (size_t i = 0; i < value.size();) {
            const char c = value[i];
            if (std::isspace(static_cast<unsigned char>(c))) { ++i; continue; }
            if (c == '/') { into = &columns; ++i; continue; }
            size_t end = i + 1;
            if (c == '"' || c == '\'') {
                end = value.find(c, i + 1);
                end = end == std::string::npos ? value.size() : end + 1;
                if (!sized) add(rows, "auto");
                sized = false;
                add(areas, std::string_view(value).substr(i, end - i));
            } else {
                int depth = c == '(' || c == '[';
                while (end < value.size() && (depth > 0 || (!std::isspace(static_cast<unsigned char>(value[end])) && value[end] != '/' && value[end] != '"' && value[end] != '\''))) {
                    if (value[end] == '(' || value[end] == '[') ++depth;
                    if (value[end] == ')' || value[end] == ']') --depth;
                    ++end;
                }
                if (into == &rows && c != '[') sized = true;
                // Names after an unsized row stand past it.
                if (into == &rows && c == '[' && !sized && !areas.empty()) { add(rows, "auto"); sized = true; }
                add(*into, std::string_view(value).substr(i, end - i));
            }
            i = end;
        }
        if (!sized) add(rows, "auto");
        return {{"grid-template-rows", rows.empty() ? "none" : rows},
                {"grid-template-columns", columns.empty() ? "none" : columns},
                {"grid-template-areas", areas.empty() ? "none" : areas}};
    }

    // place-items, place-content, place-self: the align-* value, then the
    // justify-* one where it is another.
    if (property == "place-items" || property == "place-content" || property == "place-self") {
        const std::string of = property.substr(6);
        size_t i = 0;
        const std::string align = takeAlignment(parts, i);
        std::string justify = i < parts.size() ? takeAlignment(parts, i) : align;
        // Content has no baseline to stand on along its line.
        if (of == "content" && justify.ends_with("baseline")) justify = "start";
        return {{"align-" + of, align}, {"justify-" + of, justify}};
    }

    // column-rule shorthand
    if (property == "column-rule") {
        std::vector<ExpandedDecl> out;
        auto bc = parseBorderTokens(parts);
        out.push_back({"column-rule-width", bc.width});
        out.push_back({"column-rule-style", bc.style});
        out.push_back({"column-rule-color", bc.color});
        return out;
    }

    // container shorthand (CSS Containment L3): <'container-name'> [ / <'container-type'> ]?
    if (property == "container") {
        std::vector<ExpandedDecl> out;
        auto slashPos = value.find('/');
        if (slashPos != std::string::npos) {
            std::string name = value.substr(0, slashPos);
            std::string type = value.substr(slashPos + 1);
            auto trimStr = [](std::string& s) {
                size_t a = s.find_first_not_of(" \t"); size_t b = s.find_last_not_of(" \t");
                s = (a != std::string::npos) ? s.substr(a, b - a + 1) : "";
            };
            trimStr(name);
            trimStr(type);
            out.push_back({"container-name", name});
            out.push_back({"container-type", type});
        } else {
            out.push_back({"container-name", value});
            out.push_back({"container-type", "normal"});
        }
        return out;
    }

    // CSS Logical Properties L1, as they are in horizontal lines: the block axis
    // is vertical (start=top, end=bottom), and the inline sides, which depend on
    // `direction`, keep their names. expandDeclaration() (logical.h) puts either
    // on the sides an element's own flow has.

    // Logical sizing properties
    if (property == "inline-size") return {{"width", value}};
    if (property == "block-size") return {{"height", value}};
    if (property == "min-inline-size") return {{"min-width", value}};
    if (property == "min-block-size") return {{"min-height", value}};
    if (property == "max-inline-size") return {{"max-width", value}};
    if (property == "max-block-size") return {{"max-height", value}};

    // Logical margin longhands.
    if (property == "margin-inline-start") return {{"margin-inline-start", value}};
    if (property == "margin-inline-end") return {{"margin-inline-end", value}};
    if (property == "margin-block-start") return {{"margin-top", value}};
    if (property == "margin-block-end") return {{"margin-bottom", value}};

    // Logical margin shorthands
    if (property == "margin-inline") {
        return {{"margin-inline-start", parts[0]},
                {"margin-inline-end", parts.size() > 1 ? parts[1] : parts[0]}};
    }
    if (property == "margin-block") {
        return {{"margin-top", parts[0]},
                {"margin-bottom", parts.size() > 1 ? parts[1] : parts[0]}};
    }

    // Logical padding longhands
    if (property == "padding-inline-start") return {{"padding-inline-start", value}};
    if (property == "padding-inline-end") return {{"padding-inline-end", value}};
    if (property == "padding-block-start") return {{"padding-top", value}};
    if (property == "padding-block-end") return {{"padding-bottom", value}};

    // Logical padding shorthands
    if (property == "padding-inline") {
        return {{"padding-inline-start", parts[0]},
                {"padding-inline-end", parts.size() > 1 ? parts[1] : parts[0]}};
    }
    if (property == "padding-block") {
        return {{"padding-top", parts[0]},
                {"padding-bottom", parts.size() > 1 ? parts[1] : parts[0]}};
    }

    // Logical border longhands.
    if (property == "border-inline-start-width") return {{"border-inline-start-width", value}};
    if (property == "border-inline-end-width") return {{"border-inline-end-width", value}};
    if (property == "border-block-start-width") return {{"border-top-width", value}};
    if (property == "border-block-end-width") return {{"border-bottom-width", value}};
    if (property == "border-inline-start-style") return {{"border-inline-start-style", value}};
    if (property == "border-inline-end-style") return {{"border-inline-end-style", value}};
    if (property == "border-block-start-style") return {{"border-top-style", value}};
    if (property == "border-block-end-style") return {{"border-bottom-style", value}};
    if (property == "border-inline-start-color") return {{"border-inline-start-color", value}};
    if (property == "border-inline-end-color") return {{"border-inline-end-color", value}};
    if (property == "border-block-start-color") return {{"border-top-color", value}};
    if (property == "border-block-end-color") return {{"border-bottom-color", value}};

    // Logical border shorthands (border-inline-start, border-block-end, etc.)
    if (property == "border-inline-start") {
        auto bc = parseBorderTokens(parts);
        return {{"border-inline-start-width", bc.width}, {"border-inline-start-style", bc.style}, {"border-inline-start-color", bc.color}};
    }
    if (property == "border-inline-end") {
        auto bc = parseBorderTokens(parts);
        return {{"border-inline-end-width", bc.width}, {"border-inline-end-style", bc.style}, {"border-inline-end-color", bc.color}};
    }
    if (property == "border-block-start") {
        auto bc = parseBorderTokens(parts);
        return {{"border-top-width", bc.width}, {"border-top-style", bc.style}, {"border-top-color", bc.color}};
    }
    if (property == "border-block-end") {
        auto bc = parseBorderTokens(parts);
        return {{"border-bottom-width", bc.width}, {"border-bottom-style", bc.style}, {"border-bottom-color", bc.color}};
    }

    // border-inline / border-block (apply same to both sides)
    if (property == "border-inline") {
        auto bc = parseBorderTokens(parts);
        return {{"border-inline-start-width", bc.width}, {"border-inline-start-style", bc.style}, {"border-inline-start-color", bc.color},
                {"border-inline-end-width", bc.width}, {"border-inline-end-style", bc.style}, {"border-inline-end-color", bc.color}};
    }
    if (property == "border-block") {
        auto bc = parseBorderTokens(parts);
        return {{"border-top-width", bc.width}, {"border-top-style", bc.style}, {"border-top-color", bc.color},
                {"border-bottom-width", bc.width}, {"border-bottom-style", bc.style}, {"border-bottom-color", bc.color}};
    }

    // border-inline-width / border-block-width (1 or 2 values)
    if (property == "border-inline-width") {
        return {{"border-inline-start-width", parts[0]},
                {"border-inline-end-width", parts.size() > 1 ? parts[1] : parts[0]}};
    }
    if (property == "border-block-width") {
        return {{"border-top-width", parts[0]},
                {"border-bottom-width", parts.size() > 1 ? parts[1] : parts[0]}};
    }
    if (property == "border-inline-style") {
        return {{"border-inline-start-style", parts[0]},
                {"border-inline-end-style", parts.size() > 1 ? parts[1] : parts[0]}};
    }
    if (property == "border-block-style") {
        return {{"border-top-style", parts[0]},
                {"border-bottom-style", parts.size() > 1 ? parts[1] : parts[0]}};
    }
    if (property == "border-inline-color") {
        return {{"border-inline-start-color", parts[0]},
                {"border-inline-end-color", parts.size() > 1 ? parts[1] : parts[0]}};
    }
    if (property == "border-block-color") {
        return {{"border-top-color", parts[0]},
                {"border-bottom-color", parts.size() > 1 ? parts[1] : parts[0]}};
    }

    // Logical inset longhands.
    if (property == "inset-inline-start") return {{"inset-inline-start", value}};
    if (property == "inset-inline-end") return {{"inset-inline-end", value}};
    if (property == "inset-block-start") return {{"top", value}};
    if (property == "inset-block-end") return {{"bottom", value}};

    // Logical inset shorthands
    if (property == "inset-inline") {
        return {{"inset-inline-start", parts[0]}, {"inset-inline-end", parts.size() > 1 ? parts[1] : parts[0]}};
    }
    if (property == "inset-block") {
        return {{"top", parts[0]}, {"bottom", parts.size() > 1 ? parts[1] : parts[0]}};
    }

    return {{property, value}};
}

} // anonymous namespace

} // namespace htmlayout::css
