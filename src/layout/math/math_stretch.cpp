// Growing a glyph: the font's larger forms, the pieces it is assembled from,
// and scaling for a font that has neither.

#include "layout/math/math_build.h"

#include <algorithm>
#include <cmath>

namespace htmlayout::layout::math {

namespace {

float sizeOf(const GlyphInk& ink, bool vertical) {
    return vertical ? ink.ascent + ink.descent : std::max(ink.advance, ink.right - ink.left);
}

// Marks with a shape of their own, which no stretching keeps: the widest form
// that fits is taken instead.
bool shaped(char32_t c) {
    return c == '^' || c == '~' || c == 0x02C6 || c == 0x02C7 || c == 0x02DC || c == 0x02F7 || c == 0x0302;
}

void single(const Face& f, uint32_t glyph, float sx, float sy, Grown& out) {
    const GlyphInk ink = f.font->ink(glyph);
    // A combining mark has no advance and lies left of its origin.
    const float x = ink.advance > 0 ? 0 : -ink.left;
    out.glyphs.clear();
    out.glyphs.push_back({glyph, x * sx, 0, sx, sy});
    out.width = (ink.advance > 0 ? ink.advance : ink.right - ink.left) * sx;
    out.ascent = ink.ascent * sy;
    out.descent = ink.descent * sy;
    out.italic = f.font->italicCorrection(glyph) * sx;
    const float accent = f.font->topAccent(glyph);
    if (accent == accent) out.accent = (x + accent) * sx;
}

bool assemble(const Face& f, const Assembly& a, bool vertical, float target, Grown& out) {
    float fixed = 0, repeated = 0;
    int fixedCount = 0, repeatedCount = 0;
    for (const AssemblyPart& p : a.parts) {
        (p.extender ? repeated : fixed) += p.size;
        ++(p.extender ? repeatedCount : fixedCount);
    }
    if (fixedCount + repeatedCount == 0) return false;

    // How often each extender is used, with every joint overlapping as little
    // as it may.
    int times = fixedCount > 0 ? 0 : 1;
    const auto reach = [&](int n) {
        const int count = fixedCount + repeatedCount * n;
        return fixed + repeated * static_cast<float>(n) - a.minOverlap * static_cast<float>(std::max(0, count - 1));
    };
    const float step = repeated - a.minOverlap * static_cast<float>(repeatedCount);
    if (step > 0.01f && reach(times) < target)
        times += static_cast<int>(std::ceil(std::min((target - reach(times)) / step, 1000.0f)));

    std::vector<const AssemblyPart*> parts;
    for (const AssemblyPart& p : a.parts)
        for (int i = 0; i < (p.extender ? times : 1); ++i) parts.push_back(&p);
    if (parts.empty()) return false;

    // What is too long is taken up by the joints.
    const size_t joints = parts.size() - 1;
    float excess = std::max(0.0f, reach(times) - target);
    std::vector<float> overlap(joints, a.minOverlap);
    for (size_t i = 0; i < joints; ++i) {
        const float room = std::max(0.0f, std::min(parts[i]->end, parts[i + 1]->start) - a.minOverlap);
        const float take = std::min(room, excess / static_cast<float>(joints - i));
        overlap[i] += take;
        excess -= take;
    }

    out.glyphs.clear();
    float pen = 0;
    for (size_t i = 0; i < parts.size(); ++i) {
        const GlyphInk ink = f.font->ink(parts[i]->glyph);
        if (vertical) {
            out.glyphs.push_back({parts[i]->glyph, 0, -(pen + ink.descent), 1, 1});
            out.width = std::max(out.width, ink.advance);
        } else {
            out.glyphs.push_back({parts[i]->glyph, pen, 0, 1, 1});
            out.ascent = i == 0 ? ink.ascent : std::max(out.ascent, ink.ascent);
            out.descent = i == 0 ? ink.descent : std::max(out.descent, ink.descent);
        }
        pen += parts[i]->size - (i < joints ? overlap[i] : 0);
    }
    if (vertical) {
        out.ascent = pen;
        out.descent = 0;
    } else {
        out.width = pen;
    }
    out.italic = a.italic;
    return true;
}

}  // namespace

bool grow(const Face& f, char32_t c, bool vertical, float target, Grown& out) {
    const uint32_t base = f.font ? f.font->glyph(c) : 0;
    if (!base) return false;
    const float natural = sizeOf(f.font->ink(base), vertical);
    if (natural <= 0 || natural >= target) return false;

    const std::vector<Variant> variants = f.font->variants(base, vertical);
    if (!vertical && shaped(c)) {
        const Variant* fits = nullptr;
        for (const Variant& v : variants)
            if (v.size > natural && v.size <= target) fits = &v;
        if (!fits) return false;
        single(f, fits->glyph, 1, 1, out);
        return true;
    }
    for (const Variant& v : variants) {
        if (v.size < target) continue;
        single(f, v.glyph, 1, 1, out);
        return true;
    }
    if (assemble(f, f.font->assembly(base, vertical), vertical, target, out)) return true;

    const uint32_t largest = variants.empty() ? base : variants.back().glyph;
    const float size = std::max(sizeOf(f.font->ink(largest), vertical), 0.01f);
    const float scale = std::max(1.0f, target / size);
    single(f, largest, vertical ? 1 : scale, vertical ? scale : 1, out);
    return true;
}

bool growOperator(const Face& f, char32_t c, Grown& out) {
    const uint32_t base = f.font ? f.font->glyph(c) : 0;
    if (!base) return false;
    const float target = f.constant(Constant::DisplayOperatorMinHeight);
    const float natural = sizeOf(f.font->ink(base), true);
    if (natural <= 0) return false;
    const std::vector<Variant> variants = f.font->variants(base, true);
    if (variants.empty()) {
        if (natural >= target) return false;
        const float scale = target / natural;
        single(f, base, scale, scale, out);
        return true;
    }
    uint32_t pick = variants.back().glyph;
    for (const Variant& v : variants) {
        if (v.size < target) continue;
        pick = v.glyph;
        break;
    }
    if (pick == base) return false;
    single(f, pick, 1, 1, out);
    return true;
}

}  // namespace htmlayout::layout::math
