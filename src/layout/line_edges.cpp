#include "layout/line_edges.h"
#include "layout/formatting_context.h"
#include "layout/style_cache.h"
#include "layout/style_util.h"
#include "layout/text.h"
#include "layout/text_breaks.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>

namespace htmlayout::layout {

namespace {

bool outOfFlow(const LayoutNode* n) {
    const std::string& pos = styleVal(n, Prop::Position);
    if (pos == "absolute" || pos == "fixed") return true;
    const std::string& f = styleVal(n, Prop::Float);
    return f == "left" || f == "right";
}

bool holdsLines(const LayoutNode* n) {
    const std::string& d = styleVal(n, Prop::Display);
    return d == "block" || d == "list-item" || d == "flow-root" || d == "inline-block" || d == "table-cell" ||
           d == "table-caption";
}

bool isInlineLevel(const std::string& d) { return d.starts_with("inline"); }

bool isFullOpen(uint32_t c) {
    switch (c) {
        case 0x3008: case 0x300A: case 0x300C: case 0x300E: case 0x3010: case 0x3014: case 0x3016: case 0x3018:
        case 0x301A: case 0x301D: case 0xFF08: case 0xFF3B: case 0xFF5B: case 0xFF5F:
            return true;
        default: return false;
    }
}

bool isFullClose(uint32_t c) {
    switch (c) {
        case 0x3001: case 0x3002: case 0x3009: case 0x300B: case 0x300D: case 0x300F: case 0x3011: case 0x3015:
        case 0x3017: case 0x3019: case 0x301B: case 0x301E: case 0x301F: case 0xFF09: case 0xFF0C: case 0xFF0E:
        case 0xFF3D: case 0xFF5D: case 0xFF60:
            return true;
        default: return false;
    }
}

bool isFullPunctuation(uint32_t c) { return isFullOpen(c) || isFullClose(c) || c == 0x3000 || c == 0x30FB; }

// Kana and ideographs.
bool isEastAsian(uint32_t c) {
    return (c >= 0x3005 && c <= 0x3007) || (c >= 0x3041 && c <= 0x30FF && c != 0x30FB) || (c >= 0x31F0 && c <= 0x31FF) ||
           (c >= 0x3400 && c <= 0x4DBF) || (c >= 0x4E00 && c <= 0x9FFF) || (c >= 0xF900 && c <= 0xFAFF) ||
           (c >= 0x20000 && c <= 0x3FFFF);
}

bool asksForSpacing(const RunFont& font) {
    return font.family && font.weight && font.features.find("cjk=") != std::string_view::npos;
}

float widthOf(const std::string& text, const RunFont& font, TextMetrics& metrics) {
    return metrics.measureWidth(text, *font.family, font.fontSize, *font.weight);
}

// Two of them beside each other lose the half between them: that much.
float emptyHalf(const std::string& mark, const RunFont& font, TextMetrics& metrics) {
    if (!asksForSpacing(font)) return 0.0f;
    FontFeatureScope features(metrics, font.features);
    return std::max(0.0f, 2.0f * widthOf(mark, font, metrics) - widthOf(mark + mark, font, metrics));
}

RunFont fontOf(const LayoutNode* box) {
    RunFont f;
    f.fontSize = resolveLength(styleVal(box, Prop::FontSize), 16.0f, 16.0f);
    if (f.fontSize <= 0) f.fontSize = 16.0f;
    f.family = &styleVal(box, Prop::FontFamily);
    f.weight = &styleVal(box, Prop::FontWeight);
    f.features = fontFeaturesOf(box);
    return f;
}

void addSpaces(const LayoutNode* box, const LayoutNode*& before, float& sum, TextMetrics& metrics) {
    for (const LayoutNode* c : box->children()) {
        if (c->isTextNode()) {
            const std::string_view text = c->textContent();
            if (text.empty()) continue;
            if (before) sum += std::max(0.0f, spaceBetweenRuns(before->textContent(), text, fontOf(box), metrics));
            before = c;
            continue;
        }
        const std::string& d = styleVal(c, Prop::Display);
        if (d == "none" || outOfFlow(c)) continue;
        if (d == "inline" && !c->children().empty()) addSpaces(c, before, sum, metrics);
        else before = nullptr;
    }
}

} // namespace

TextIndent textIndentOf(const LayoutNode* block) {
    TextIndent out;
    std::string value = styleVal(block, Prop::TextIndent);
    const auto word = [&](std::string_view w) {
        if (!value.ends_with(w)) return false;
        value.resize(value.size() - w.size());
        return true;
    };
    out.eachLine = word(" each-line");
    out.hanging = word(" hanging");
    if (!value.empty()) out.length = std::move(value);
    return out;
}

IntrinsicIndent intrinsicIndentOf(const LayoutNode* block, float fontSize) {
    const std::string& value = styleVal(block, Prop::TextIndent);
    if (value.empty() || value == "0" || value == "0px" || !holdsLines(block)) return {};
    for (const LayoutNode* c : block->children()) {
        if (c->isTextNode()) continue;
        const std::string& d = styleVal(c, Prop::Display);
        if (d != "none" && !outOfFlow(c) && !isInlineLevel(d)) return {};
    }
    const TextIndent indent = textIndentOf(block);
    const float length = resolveLength(indent.length, 0.0f, fontSize);
    return {indent.indents(true, false) ? length : 0.0f, indent.indents(false, false) ? length : 0.0f};
}

std::string lineAlignment(const LayoutNode* block, bool last) {
    const bool rtl = styleVal(block, Prop::Direction) == "rtl";
    std::string align = styleVal(block, Prop::TextAlign);
    const std::string& own = styleVal(block, Prop::TextAlignLast);
    if (align == "justify-all") align = "justify";
    else if (last && !own.empty() && own != "auto") align = own;
    else if (last && align == "justify") align = "start";
    if (align.empty() || align == "start") return rtl ? "right" : "left";
    if (align == "end") return rtl ? "left" : "right";
    return align;
}

float spaceBetweenRuns(std::string_view before, std::string_view after, const RunFont& font, TextMetrics& metrics) {
    if (before.empty() || after.empty() || !asksForSpacing(font)) return 0.0f;
    size_t from = 0, to = 0;
    const uint32_t a = codePointBefore(before, before.size(), from), b = nextCodePoint(after, to);
    if (a <= ' ' || b <= ' ' || isCombiningMark(b)) return 0.0f;
    if (isEastAsian(a) == isEastAsian(b) && !(isFullPunctuation(a) && isFullPunctuation(b))) return 0.0f;
    const std::string left(before.substr(from)), right(after.substr(0, to));
    FontFeatureScope features(metrics, font.features);
    const float more =
        widthOf(left + right, font, metrics) - widthOf(left, font, metrics) - widthOf(right, font, metrics);
    return std::fabs(more) > 0.01f ? more : 0.0f;
}

float emptyHalfAtStart(std::string_view text, const RunFont& font, TextMetrics& metrics) {
    size_t to = 0;
    if (text.empty() || !isFullOpen(nextCodePoint(text, to))) return 0.0f;
    return emptyHalf(std::string(text.substr(0, to)), font, metrics);
}

float emptyHalfAtEnd(std::string_view text, const RunFont& font, TextMetrics& metrics) {
    size_t from = 0;
    if (text.empty() || !isFullClose(codePointBefore(text, text.size(), from))) return 0.0f;
    return emptyHalf(std::string(text.substr(from)), font, metrics);
}

EdgeTrim edgeTrimOf(const LayoutNode* block) {
    const std::string& v = styleVal(block, Prop::TextSpacingTrim);
    EdgeTrim t;
    if (v == "space-all") return t;
    const bool both = v == "trim-both" || v == "trim-all";
    t.firstStart = both || v == "trim-start";
    t.start = t.firstStart || v == "space-first";
    t.end = both;
    t.endToFit = !both;
    return t;
}

float spacesInMaxContent(const LayoutNode* block, TextMetrics& metrics) {
    const auto& children = block->children();
    if (children.size() < 2 || !holdsLines(block)) return 0.0f;
    const LayoutNode* before = nullptr;
    float sum = 0;
    addSpaces(block, before, sum, metrics);
    return sum;
}

} // namespace htmlayout::layout
