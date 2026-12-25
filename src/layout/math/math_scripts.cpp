// Fractions, radicals, scripts and limits, set by the constants of the font's
// MATH table.

#include "layout/math/math_build.h"

#include "layout/style_cache.h"

#include <algorithm>
#include <cmath>

namespace htmlayout::layout::math {

// ---- Fractions ----

void Builder::fraction(MathBox& b, const Face& f, const Nodes& kids) {
    MathBoxPtr num = element(kids[0]), den = element(kids[1]);
    const bool display = displayStyle(b.node);
    const float font = f.constant(Constant::FractionRuleThickness);
    const std::string_view given = b.node->attribute("linethickness");
    const float rule = std::max(0.0f, mathLength(given, font, f.size, font));

    float up, down;
    if (rule > 0) {
        const float axis = f.constant(Constant::AxisHeight);
        const float above = f.constant(display ? Constant::FractionNumDisplayStyleGapMin : Constant::FractionNumeratorGapMin);
        const float below = f.constant(display ? Constant::FractionDenomDisplayStyleGapMin : Constant::FractionDenominatorGapMin);
        up = std::max(f.constant(display ? Constant::FractionNumeratorDisplayStyleShiftUp : Constant::FractionNumeratorShiftUp),
                      axis + rule / 2 + above + num->descent);
        down = std::max(f.constant(display ? Constant::FractionDenominatorDisplayStyleShiftDown
                                           : Constant::FractionDenominatorShiftDown),
                        den->ascent + below + rule / 2 - axis);
    } else {
        up = f.constant(display ? Constant::StackTopDisplayStyleShiftUp : Constant::StackTopShiftUp);
        down = f.constant(display ? Constant::StackBottomDisplayStyleShiftDown : Constant::StackBottomShiftDown);
        const float gap = up - num->descent + down - den->ascent;
        const float least = f.constant(display ? Constant::StackDisplayStyleGapMin : Constant::StackGapMin);
        if (gap < least) {
            up += (least - gap) / 2;
            down += (least - gap) / 2;
        }
    }
    const float width = std::max(num->width, den->width);
    const auto aligned = [&](const char* attribute, float own) {
        const std::string_view a = b.node->attribute(attribute);
        return equalsNoCase(a, "left") ? 0.0f : equalsNoCase(a, "right") ? width - own : (width - own) / 2;
    };
    num->x = aligned("numalign", num->width);
    den->x = aligned("denomalign", den->width);
    num->y = -up;
    den->y = down;
    b.contentWidth = width;
    b.children.push_back(std::move(num));
    b.children.push_back(std::move(den));
    extentOfChildren(b);
    if (rule > 0) b.paint.rules.push_back({0, -f.constant(Constant::AxisHeight) - rule / 2, width, rule});
}

// ---- Radicals ----

void Builder::radical(MathBox& b, const Face& f, const Nodes& kids, bool indexed) {
    MathBox inside;
    inside.node = b.node;
    MathBoxPtr index;
    if (indexed) {
        row(inside, {kids[0]}, {});
        index = element(kids[1]);
    } else {
        row(inside, kids, {});
    }
    const float rule = std::max(f.constant(Constant::RadicalRuleThickness), 0.01f);
    float gap = f.constant(displayStyle(b.node) ? Constant::RadicalDisplayStyleVerticalGap : Constant::RadicalVerticalGap);
    // Nothing inside is a line of the font's height.
    if (kids.empty()) inside.contentAscent = f.xHeight;
    const float target = inside.contentAscent + inside.contentDescent + gap + rule;

    // The sign: a glyph as tall as what it covers, or two strokes.
    Grown sign;
    const uint32_t base = f.font ? f.font->glyph(0x221A) : 0;
    if (base && !grow(f, 0x221A, true, target, sign)) {
        const GlyphInk ink = f.font->ink(base);
        sign.glyphs.push_back({base, 0, 0, 1, 1});
        sign.width = ink.advance;
        sign.ascent = ink.ascent;
        sign.descent = ink.descent;
    }
    if (!base) {
        sign.width = 0.6f * f.size;
        sign.ascent = target;
    }
    const float height = sign.ascent + sign.descent;
    // A sign taller than it need be is centred on what it covers.
    if (height > target) gap += (height - target) / 2;
    const float top = -(inside.contentAscent + gap + rule);
    const float bottom = top + height;

    float x = 0, raised = 0;
    if (index) {
        const float before = std::max(0.0f, f.constant(Constant::RadicalKernBeforeDegree));
        const float after = std::max(f.constant(Constant::RadicalKernAfterDegree), -(before + index->width));
        raised = bottom - f.constant(Constant::RadicalDegreeBottomRaisePercent) / 100 * height;
        index->x = before;
        index->y = raised - index->descent;
        x = before + index->width + after;
    }
    if (base) {
        b.paint.font = f.font;
        for (const MathPaint::Glyph& g : sign.glyphs)
            b.paint.glyphs.push_back({g.id, x + g.x, top + sign.ascent + g.y, g.sx, g.sy});
    } else {
        const float w = sign.width;
        b.paint.lines.push_back({x, bottom - height * 0.45f, x + w * 0.2f, bottom - height * 0.5f, rule});
        b.paint.lines.push_back({x + w * 0.2f, bottom - height * 0.5f, x + w * 0.45f, bottom, rule * 1.5f});
        b.paint.lines.push_back({x + w * 0.45f, bottom, x + w, top + rule / 2, rule});
    }
    x += sign.width;
    b.paint.rules.push_back({x, top, inside.contentWidth, rule});
    b.contentWidth = x + inside.contentWidth;
    b.contentAscent = -top + f.constant(Constant::RadicalExtraAscender);
    b.contentDescent = std::max(inside.contentDescent, bottom);
    absorb(b, std::move(inside), x, 0);
    if (index) {
        b.contentAscent = std::max(b.contentAscent, index->ascent - index->y);
        b.contentDescent = std::max(b.contentDescent, index->descent + index->y);
        b.children.push_back(std::move(index));
    }
}

// ---- Scripts ----

namespace {

struct ScriptPair {
    MathBoxPtr sub, sup;
};

// The font's kerning of a script against its base (OpenType's cut-ins): what
// keeps them clear of each other at both the heights where their marks meet.
float scriptKern(const MathBox& base, const MathBox& script, float shift, bool over) {
    if (!base.glyph || !base.glyphFont || !script.glyph || !script.glyphFont) return 0;
    const Corner outer = over ? Corner::TopRight : Corner::BottomRight;
    const Corner inner = over ? Corner::BottomLeft : Corner::TopLeft;
    const auto at = [&](float height) {   // above the base's baseline
        const float own = over ? height - shift : height + shift;
        return base.glyphFont->kern(base.glyph, outer, height) + script.glyphFont->kern(script.glyph, inner, own);
    };
    return over ? std::max(at(shift - script.descent), at(base.ascent))
                : std::max(at(script.ascent - shift), at(-base.descent));
}

}  // namespace

void Builder::scripts(MathBox& b, const Face& f, const Nodes& kids, Tag tag, const Stretch& stretch) {
    MathBoxPtr base = element(kids[0], stretch);
    std::vector<ScriptPair> after, before;
    const auto script = [&](size_t i) { return tagOf(kids[i]) == Tag::None ? nullptr : element(kids[i]); };
    switch (tag) {
    case Tag::Msub: case Tag::Munder:
        after.push_back({script(1), nullptr});
        break;
    case Tag::Msup: case Tag::Mover:
        after.push_back({nullptr, script(1)});
        break;
    case Tag::Msubsup: case Tag::Munderover: {
        MathBoxPtr sub = script(1);
        after.push_back({std::move(sub), script(2)});
        break;
    }
    default: {
        std::vector<ScriptPair>* into = &after;
        for (size_t i = 1; i < kids.size();) {
            if (tagOf(kids[i]) == Tag::Mprescripts) {
                into = &before;
                ++i;
                continue;
            }
            const bool paired = i + 1 < kids.size() && tagOf(kids[i + 1]) != Tag::Mprescripts;
            MathBoxPtr sub = script(i);
            into->push_back({std::move(sub), paired ? script(i + 1) : nullptr});
            i += paired ? 2 : 1;
        }
    }
    }

    // One shift down and one up for all of them.
    const bool cramped = styleVal(b.node, Prop::MathShift) == "compact";
    float down = 0, up = 0;
    bool subs = false, sups = false;
    for (const auto* side : {&after, &before}) {
        for (const ScriptPair& p : *side) {
            if (p.sub) {
                down = std::max({subs ? down : 0.0f, f.constant(Constant::SubscriptShiftDown),
                                 base->descent + f.constant(Constant::SubscriptBaselineDropMin),
                                 p.sub->ascent - f.constant(Constant::SubscriptTopMax)});
                subs = true;
            }
            if (p.sup) {
                up = std::max({sups ? up : 0.0f,
                               f.constant(cramped ? Constant::SuperscriptShiftUpCramped : Constant::SuperscriptShiftUp),
                               base->ascent - f.constant(Constant::SuperscriptBaselineDropMax),
                               p.sup->descent + f.constant(Constant::SuperscriptBottomMin)});
                sups = true;
            }
        }
    }
    for (const auto* side : {&after, &before}) {
        for (const ScriptPair& p : *side) {
            if (!p.sub || !p.sup) continue;
            const float gap = (up - p.sup->descent) + (down - p.sub->ascent);
            float lack = f.constant(Constant::SubSuperscriptGapMin) - gap;
            if (lack <= 0) continue;
            // First the superscript rises, as far as its bottom may.
            const float rise = std::clamp(
                f.constant(Constant::SuperscriptBottomMaxWithSubscript) - (up - p.sup->descent), 0.0f, lack);
            up += rise;
            down += lack - rise;
        }
    }

    const float space = f.constant(Constant::SpaceAfterScript);
    const Operator op = operatorOf(kids[0]);
    const bool large = op.core && op.entry.largeop && displayStyle(op.core);
    float x = 0;
    for (ScriptPair& p : before) {
        const float width = std::max(p.sub ? p.sub->width : 0.0f, p.sup ? p.sup->width : 0.0f);
        x += space;
        for (MathBoxPtr* s : {&p.sub, &p.sup}) {
            if (!*s) continue;
            (*s)->x = x + width - (*s)->width;
            (*s)->y = s == &p.sub ? down : -up;
        }
        x += width;
    }
    base->x = x;
    x += base->width;
    bool first = true;
    for (ScriptPair& p : after) {
        // A slanted base is met further right by what is above it. A large
        // operator's width holds its slant already, so what is below moves in.
        const float slant = first ? base->italic : 0;
        float width = 0;
        if (p.sub) {
            const float kern = first ? scriptKern(*base, *p.sub, down, false) : 0;
            p.sub->x = x + kern - (large ? slant : 0);
            p.sub->y = down;
            width = std::max(width, p.sub->x + p.sub->width - x);
        }
        if (p.sup) {
            const float kern = first ? scriptKern(*base, *p.sup, up, true) : 0;
            p.sup->x = x + kern + (large ? 0 : slant);
            p.sup->y = -up;
            width = std::max(width, p.sup->x + p.sup->width - x);
        }
        x += width + space;
        first = false;
    }
    b.contentWidth = x;
    b.children.push_back(std::move(base));
    for (auto* side : {&after, &before})
        for (ScriptPair& p : *side) {
            if (p.sub) b.children.push_back(std::move(p.sub));
            if (p.sup) b.children.push_back(std::move(p.sup));
        }
    extentOfChildren(b);
}

// ---- Limits ----

namespace {

// The token that is all there is in an element, or null.
const LayoutNode* soleToken(const LayoutNode* node) {
    for (;;) {
        const Tag tag = tagOf(node);
        if (tag == Tag::Mi) return node;
        if (tag != Tag::Mrow && tag != Tag::Mstyle) return nullptr;
        const std::vector<LayoutNode*> kids = inFlow(node);
        if (kids.size() != 1) return nullptr;
        node = kids[0];
    }
}

// The flatter form a font has of an accent, for a base taller than the
// ordinary ones are drawn for (flac).
void flatten(MathBox& accent, char32_t c, float baseAscent) {
    if (!accent.glyph || !accent.glyphFont || accent.runs.size() != 1 || tagOf(accent.node) != Tag::Mo) return;
    const std::shared_ptr<const MathFont> font = accent.glyphFont;
    if (!font->hasMath() || baseAscent <= font->constant(Constant::FlattenedAccentBaseHeight)) return;
    const uint32_t flat = font->alternate(c, "flac", 1);
    if (!flat || flat == accent.glyph || flat == font->glyph(c)) return;
    const GlyphInk ink = font->ink(flat);
    accent.ascent += ink.ascent - accent.contentAscent;
    accent.descent += ink.descent - accent.contentDescent;
    accent.contentAscent = ink.ascent;
    accent.contentDescent = ink.descent;
    accent.glyph = flat;
    accent.runs[0].text.clear();   // drawn by its glyph
    accent.paint.font = font;
    accent.paint.glyphs.push_back({flat, 0, 0, 1, 1});
}

}  // namespace

void Builder::limits(MathBox& b, const Face& f, const Nodes& kids, Tag tag, const Stretch& stretch) {
    const Operator op = operatorOf(kids[0]);
    if (op.core && op.entry.movablelimits && !displayStyle(op.core)) {
        scripts(b, f, kids, tag, stretch);
        return;
    }
    LayoutNode* underNode = tag == Tag::Mover ? nullptr : kids[1];
    LayoutNode* overNode = tag == Tag::Munder ? nullptr : kids[tag == Tag::Mover ? 1 : 2];

    // What does not stretch along the line says how wide what does is to be.
    struct Part {
        LayoutNode* node;
        Operator op;
        MathBoxPtr box;
        bool wide = false;
    };
    Part parts[3];
    parts[0].node = kids[0];
    parts[1].node = underNode;
    parts[2].node = overNode;
    // An i or a j gives its dot up to an accent.
    const LayoutNode* const outer = dotless_;
    if (const char32_t mark = overNode ? operatorOf(overNode).character : 0;
        mark && mark != 0x203E && !(mark >= 0x2322 && mark <= 0x23E1) &&
        flag(b.node->attribute("accent"), isAccentOperator(mark)))
        dotless_ = soleToken(kids[0]);
    float target = 0;
    bool fixed = false;
    for (Part& p : parts) {
        if (!p.node) continue;
        p.op = operatorOf(p.node);
        p.wide = p.op.grows(Stretch::Axis::Horizontal);
        if (p.wide) continue;
        p.box = element(p.node, p.node == kids[0] ? stretch : Stretch{});
        target = std::max(target, p.box->width);
        fixed = true;
    }
    if (stretch.axis == Stretch::Axis::Horizontal) target = std::max(target, stretch.width);
    if (!fixed)
        for (Part& p : parts)
            if (p.node) target = std::max(target, element(p.node)->width);
    for (Part& p : parts)
        if (p.node && p.wide) {
            Stretch along;
            along.axis = Stretch::Axis::Horizontal;
            along.width = target;
            p.box = element(p.node, along);
        }
    dotless_ = outer;

    MathBoxPtr base = std::move(parts[0].box), under = std::move(parts[1].box), over = std::move(parts[2].box);
    const bool large = op.core && op.entry.largeop;
    const bool arrow = parts[0].wide;
    const auto isAccent = [&](const char* attribute, const Part& p) {
        return flag(b.node->attribute(attribute), p.op.character && isAccentOperator(p.op.character));
    };
    // Marks that hug their base keep this much clear of it.
    const float close = 0.06f * f.size;
    float above = 0, below = 0;   // space the font wants past them
    // Centres, from the left of the base.
    const float slant = large ? base->italic / 2 : 0;
    const float middle = base->width / 2;
    float left = 0, right = base->width;

    if (under) {
        const bool accent = isAccent("accentunder", parts[1]);
        if (accent) {
            under->y = base->descent + close + under->ascent;
        } else if (large) {
            under->y = base->descent + std::max(f.constant(Constant::LowerLimitGapMin) + under->ascent,
                                                f.constant(Constant::LowerLimitBaselineDropMin));
        } else if (arrow) {
            under->y = std::max(f.constant(Constant::StretchStackBottomShiftDown),
                                base->descent + f.constant(Constant::StretchStackGapBelowMin) + under->ascent);
        } else {
            under->y = base->descent + f.constant(Constant::UnderbarVerticalGap) + under->ascent;
            below = f.constant(Constant::UnderbarExtraDescender);
        }
        under->x = middle - slant - under->width / 2;
    }
    if (over) {
        const bool accent = isAccent("accent", parts[2]);
        if (accent) {
            flatten(*over, parts[2].op.character, base->ascent);
            // Drawn for a base of the accent base height, which a lower base
            // counts as; a mark that lies lower in its font is lifted clear.
            const float height = f.constant(Constant::AccentBaseHeight);
            over->y = -std::max(base->ascent - height, std::max(base->ascent, height) + close + over->descent);
        } else if (large) {
            over->y = -(base->ascent + std::max(f.constant(Constant::UpperLimitGapMin) + over->descent,
                                                f.constant(Constant::UpperLimitBaselineRiseMin)));
        } else if (arrow) {
            over->y = -std::max(f.constant(Constant::StretchStackTopShiftUp),
                                base->ascent + f.constant(Constant::StretchStackGapAboveMin) + over->descent);
        } else {
            over->y = -(base->ascent + f.constant(Constant::OverbarVerticalGap) + over->descent);
            above = f.constant(Constant::OverbarExtraAscender);
        }
        // A mark stretched over a row covers it from end to end.
        const bool covers = parts[2].wide && !base->glyph;
        over->x = accent && !covers ? base->accentX() - over->accentX() : middle + slant - over->width / 2;
    }
    b.italic = base->italic;
    for (MathBox* s : {under.get(), over.get()}) {
        if (!s) continue;
        left = std::min(left, s->x);
        right = std::max(right, s->x + s->width);
    }
    base->x = -left;
    if (under) under->x -= left;
    if (over) over->x -= left;
    b.contentWidth = right - left;
    b.accent = base->x + base->accentX();
    b.children.push_back(std::move(base));
    if (under) b.children.push_back(std::move(under));
    if (over) b.children.push_back(std::move(over));
    extentOfChildren(b);
    b.contentAscent += above;
    b.contentDescent += below;
}

}  // namespace htmlayout::layout::math
