// Token elements: identifiers, numbers, text and operators, and mspace. A
// token's text is placed as an ordinary text run, so it is painted, selected
// and highlighted as text; a grown operator is glyphs of the font by id.
// Heights are those of the marks, not of the font.

#include "layout/formatting_context.h"
#include "layout/math/math_build.h"
#include "layout/math/math_chars.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace htmlayout::layout::math {

namespace {

bool isSpace(char32_t c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }
bool isInvisible(char32_t c) { return (c >= 0x2061 && c <= 0x2064) || c == 0x200B; }

// The mathvariant in effect on a token: its own, or that of the nearest
// element around it that has one, up to the <math>.
std::string_view variantAttribute(const LayoutNode* node) {
    for (const LayoutNode* n = node; n && tagOf(n) != Tag::Other; n = n->parent()) {
        const std::string_view v = n->attribute("mathvariant");
        if (!v.empty()) return v;
        if (tagOf(n) == Tag::Math) break;
    }
    return {};
}

bool isIdentifier(char32_t c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= 0x0391 && c <= 0x03F5) || c == 0x0131 ||
           c == 0x0237 || c == 0x2202;
}

}  // namespace

void Builder::measureRun(MathBox& b, const Face& f, MathBox::Run& run, const std::u32string& text) {
    run.text.clear();
    for (char32_t c : text) appendUtf8(run.text, c);
    run.x = b.contentWidth;
    if (run.text.empty()) return;
    run.width = metrics_.measureWidth(run.text, f.family, f.size, f.weight);
    b.contentWidth += run.width;

    bool marked = false;
    float ascent = 0, descent = 0;
    const auto reach = [&](float up, float down) {
        ascent = marked ? std::max(ascent, up) : up;
        descent = marked ? std::max(descent, down) : down;
        marked = true;
    };
    for (char32_t c : text) {
        if (isSpace(c) || c == 0x00A0) continue;
        const uint32_t glyph = f.glyph(c);
        if (glyph) {
            const GlyphInk ink = f.font->ink(glyph);
            if (ink.right > ink.left) reach(ink.ascent, ink.descent);
        } else if (f.font) {
            // Drawn in some other font.
            const float up = metrics_.ascent(f.family, f.size, f.weight);
            reach(std::min(up, 0.8f * f.size), 0.2f * f.size);
        } else {
            reach(0.7f * f.size, 0.2f * f.size);
        }
    }
    if (!marked) return;
    const bool first = b.contentAscent == 0 && b.contentDescent == 0;
    b.contentAscent = first ? ascent : std::max(b.contentAscent, ascent);
    b.contentDescent = first ? descent : std::max(b.contentDescent, descent);
}

void Builder::foreign(MathBox& b) {
    LayoutNode* n = b.node;
    b.foreign = true;
    const float fs = fontSizeOf(n);
    const Edges m = resolveEdges(n, kMarginProps, 0, fs), p = resolveEdges(n, kPaddingProps, 0, fs);
    const Edges r = resolveBorders(n, 0, fs);
    const float edges = m.left + m.right + p.left + p.right + r.left + r.right;
    layoutNode(n, std::ceil(computeMaxContentWidth(n, metrics_) + edges), metrics_);
    const LayoutBox& box = n->box;
    b.margin = box.margin;
    b.padding = box.padding;
    b.border = box.border;
    b.contentWidth = box.contentRect.width;
    const float height = box.contentRect.height;
    b.contentAscent = hasBaseline(box.baselineOffset) ? std::min(box.baselineOffset, height) : height;
    b.contentDescent = height - b.contentAscent;
    b.width = box.fullWidth() + b.margin.left + b.margin.right;
    b.ascent = b.contentAscent + b.margin.top + b.border.top + b.padding.top;
    b.descent = b.contentDescent + b.margin.bottom + b.border.bottom + b.padding.bottom;
}

void Builder::token(MathBox& b, const Face& f) {
    const FontFeatureScope features(metrics_, fontFeaturesOf(b.node));

    // The text of every piece with its white space collapsed; what leads and
    // trails the token goes.
    struct Piece {
        LayoutNode* node = nullptr;
        std::u32string text;
        int sourceLength = 0;
    };
    std::vector<Piece> pieces;
    bool spaced = true;   // a space here would lead, or follow another
    size_t characters = 0;
    for (LayoutNode* child : b.node->children()) {
        Piece piece{child, {}, 0};
        if (child->isTextNode()) {
            const std::string_view source = child->textContent();
            piece.sourceLength = static_cast<int>(source.size());
            for (const char32_t c : decodeUtf8(source)) {
                if (!isSpace(c)) piece.text += c;
                else if (!spaced) piece.text += U' ';
                spaced = isSpace(c);
            }
            characters += piece.text.size();
        } else {
            if (styleVal(child, Prop::Display) == "none") continue;
            const std::string& position = styleVal(child, Prop::Position);
            if (position == "absolute" || position == "fixed") continue;
            spaced = false;
            characters += 2;
        }
        pieces.push_back(std::move(piece));
    }
    for (size_t i = pieces.size(); i-- > 0;) {
        if (!pieces[i].node->isTextNode()) break;
        std::u32string& text = pieces[i].text;
        if (text.empty()) continue;
        if (text.back() == U' ') {
            text.pop_back();
            --characters;
        }
        if (!text.empty()) break;
    }

    std::string_view variant = variantAttribute(b.node);
    if (variant.empty() && characters == 1 && styleVal(b.node, Prop::TextTransform) == "math-auto") variant = "italic";
    char32_t sole = 0;
    for (Piece& piece : pieces) {
        if (!piece.node->isTextNode()) {
            auto child = std::make_unique<MathBox>();
            child->node = piece.node;
            foreign(*child);
            child->x = b.contentWidth;
            b.contentWidth += child->width;
            b.contentAscent = std::max(b.contentAscent, child->ascent);
            b.contentDescent = std::max(b.contentDescent, child->descent);
            b.children.push_back(std::move(child));
            continue;
        }
        for (char32_t& c : piece.text) {
            const char32_t mapped = mathVariant(c, variant);
            // A face that is not for mathematics keeps the letters it has.
            if (mapped != c && f.font && !f.font->hasMath() && !f.font->glyph(mapped)) continue;
            c = mapped;
            if (b.node != dotless_) continue;
            const char32_t bare = c == 'i' ? 0x0131 : c == 'j' ? 0x0237 : c == 0x1D456 ? 0x1D6A4 : c == 0x1D457 ? 0x1D6A5 : c;
            if (bare != c && f.font && f.font->glyph(bare)) c = bare;
        }
        if (characters == 1 && !piece.text.empty()) sole = piece.text.front();
        MathBox::Run run;
        run.node = piece.node;
        run.sourceLength = piece.sourceLength;
        measureRun(b, f, run, piece.text);
        b.runs.push_back(std::move(run));
    }
    if (sole && f.font) {
        if (const uint32_t glyph = f.glyph(sole)) {
            b.glyph = glyph;
            b.glyphFont = f.font;
            b.italic = f.font->italicCorrection(glyph);
            const float accent = f.font->topAccent(glyph);
            if (accent == accent) b.accent = accent;
            else if (isIdentifier(sole)) b.accent = (b.contentWidth + b.italic) / 2;
        }
    }
}

void Builder::operatorToken(MathBox& b, const Face& f, const Stretch& stretch) {
    const FontFeatureScope features(metrics_, fontFeaturesOf(b.node));
    LayoutNode* textNode = nullptr;
    std::u32string text;
    for (LayoutNode* child : b.node->children()) {
        if (!child->isTextNode()) continue;
        if (!textNode) textNode = child;
        for (const char32_t c : decodeUtf8(child->textContent()))
            if (!isSpace(c) && !isInvisible(c)) text += c == '-' ? char32_t(0x2212) : c;
            else if (isSpace(c) && !text.empty() && text.back() != U' ') text += U' ';
    }
    while (!text.empty() && text.back() == U' ') text.pop_back();
    if (!textNode || text.empty()) return;
    // "->" and "--" are written with hyphens.
    if (text.size() > 1)
        for (char32_t& c : text)
            if (c == 0x2212) c = U'-';

    const std::string_view variant = b.node->attribute("mathvariant");
    const bool rtl = rightToLeft(b.node);
    for (char32_t& c : text) {
        c = mathVariant(c, variant);
        if (rtl) c = mirrored(c);
    }

    Grown grown;
    bool isGrown = false;
    const bool one = text.size() == 1;
    const char32_t c = one ? text.front() : 0;
    if (one) {
        const Operator op = operatorOf(b.node);
        const float axis = f.constant(Constant::AxisHeight);
        float middle = axis;   // of the grown glyph, above the baseline
        // minsize and maxsize, a percentage being of the size it has ungrown.
        const uint32_t base = f.glyph(c);
        const GlyphInk ink = base ? f.font->ink(base) : GlyphInk{};
        const float natural = ink.ascent + ink.descent;
        const float least = std::max(0.0f, mathLength(b.node->attribute("minsize"), natural, f.size, 0));
        const float most = std::max(least, mathLength(b.node->attribute("maxsize"), natural, f.size,
                                                      std::numeric_limits<float>::infinity()));
        if (stretch.axis == Stretch::Axis::Vertical && op.grows(Stretch::Axis::Vertical)) {
            float ascent = stretch.ascent, descent = stretch.descent;
            if (op.entry.symmetric) {
                const float half = std::max(ascent - axis, descent + axis);
                ascent = half + axis;
                descent = half - axis;
            }
            // Held to its limits it keeps its proportions about the axis.
            const float asked = ascent + descent, size = std::clamp(asked, least, most);
            if (size != asked) {
                ascent = axis + (asked > 0 ? std::max(0.0f, ascent - axis) * size / asked : size / 2);
                descent = size - ascent;
            }
            isGrown = grow(f, c, true, size, grown);
            middle = (ascent - descent) / 2;
        } else if (stretch.axis == Stretch::Axis::Horizontal && op.grows(Stretch::Axis::Horizontal)) {
            isGrown = grow(f, c, false, stretch.width, grown);
            middle = (grown.ascent - grown.descent) / 2;
        } else if (op.entry.largeop && displayStyle(b.node)) {
            isGrown = growOperator(f, c, grown);
        } else if (stretch.axis == Stretch::Axis::None && op.entry.stretchy) {
            // \big( and its like: a size of its own, with nothing to fit.
            if (least > 0 && op.grows(Stretch::Axis::Vertical)) isGrown = grow(f, c, true, least, grown);
        }
        if (isGrown) {
            const float down = (grown.ascent - grown.descent) / 2 - middle;
            for (MathPaint::Glyph& g : grown.glyphs) g.y += down;
            b.paint.font = f.font;
            b.paint.glyphs = std::move(grown.glyphs);
            b.contentWidth = grown.width;
            b.contentAscent = grown.ascent - down;
            b.contentDescent = grown.descent + down;
            b.italic = grown.italic;
            b.accent = grown.accent;
        }
    }

    MathBox::Run run;
    run.node = textNode;
    run.sourceLength = static_cast<int>(textNode->textContent().size());
    if (isGrown) {
        run.width = b.contentWidth;
    } else {
        measureRun(b, f, run, text);
        if (const uint32_t glyph = one ? f.glyph(c) : 0) {
            b.glyph = glyph;
            b.glyphFont = f.font;
            b.italic = f.font->italicCorrection(glyph);
            const GlyphInk ink = f.font->ink(glyph);
            b.accent = f.font->topAccent(glyph);
            // The middle of the mark, where the font does not say.
            if (b.accent != b.accent) b.accent = (ink.left + ink.right) / 2;
        }
    }
    b.runs.push_back(std::move(run));
}

void Builder::space(MathBox& b, const Face& f) {
    // A negative width draws what follows back over what is before it.
    b.contentWidth = mathLength(b.node->attribute("width"), 0, f.size, 0);
    b.contentAscent = mathLength(b.node->attribute("height"), 0, f.size, 0);
    b.contentDescent = mathLength(b.node->attribute("depth"), 0, f.size, 0);
}

}  // namespace htmlayout::layout::math
