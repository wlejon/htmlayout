#pragma once
// What mathematical layout asks of a font: the OpenType MATH table of one face
// at one size, in px, and the marks of its glyphs. A consumer answers through
// TextMetrics::mathFont(); without one, or with a face that has no MATH table,
// the constants fall back to what MathML Core gives (fallbackConstant).

#include "layout/box.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace htmlayout::layout::math {

// The constants layout reads, by their OpenType names. The percentages are
// plain numbers (70 for 70%); the rest are px.
enum class Constant : uint8_t {
    DisplayOperatorMinHeight,
    AxisHeight,
    AccentBaseHeight,
    FlattenedAccentBaseHeight,
    SubscriptShiftDown,
    SubscriptTopMax,
    SubscriptBaselineDropMin,
    SuperscriptShiftUp,
    SuperscriptShiftUpCramped,
    SuperscriptBottomMin,
    SuperscriptBaselineDropMax,
    SubSuperscriptGapMin,
    SuperscriptBottomMaxWithSubscript,
    SpaceAfterScript,
    UpperLimitGapMin,
    UpperLimitBaselineRiseMin,
    LowerLimitGapMin,
    LowerLimitBaselineDropMin,
    StackTopShiftUp,
    StackTopDisplayStyleShiftUp,
    StackBottomShiftDown,
    StackBottomDisplayStyleShiftDown,
    StackGapMin,
    StackDisplayStyleGapMin,
    StretchStackTopShiftUp,
    StretchStackBottomShiftDown,
    StretchStackGapAboveMin,
    StretchStackGapBelowMin,
    FractionNumeratorShiftUp,
    FractionNumeratorDisplayStyleShiftUp,
    FractionDenominatorShiftDown,
    FractionDenominatorDisplayStyleShiftDown,
    FractionNumeratorGapMin,
    FractionNumDisplayStyleGapMin,
    FractionRuleThickness,
    FractionDenominatorGapMin,
    FractionDenomDisplayStyleGapMin,
    OverbarVerticalGap,
    OverbarExtraAscender,
    UnderbarVerticalGap,
    UnderbarExtraDescender,
    RadicalVerticalGap,
    RadicalDisplayStyleVerticalGap,
    RadicalRuleThickness,
    RadicalExtraAscender,
    RadicalKernBeforeDegree,
    RadicalKernAfterDegree,
    RadicalDegreeBottomRaisePercent,
};

// The value of a constant in a font without a MATH table.
float fallbackConstant(Constant c, float em, float xHeight, float ruleThickness);

// Where a glyph leaves a mark, about its origin. `ascent` is up and `descent`
// down, and either may be negative: a minus sign's descent is.
struct GlyphInk {
    float advance = 0;
    float left = 0, right = 0;
    float ascent = 0, descent = 0;
};

enum class Corner : uint8_t { TopRight, TopLeft, BottomRight, BottomLeft };

// A larger form of a glyph and its size along the direction it grows in.
struct Variant {
    uint32_t glyph = 0;
    float size = 0;
};

// The pieces a glyph of any size is put together from, bottom to top or left
// to right.
struct AssemblyPart {
    uint32_t glyph = 0;
    float start = 0, end = 0;   // connectors, along which it may overlap
    float size = 0;
    bool extender = false;      // may be repeated, or left out
};
struct Assembly {
    std::vector<AssemblyPart> parts;
    float minOverlap = 0;
    float italic = 0;
};

class MathFont {
public:
    virtual ~MathFont() = default;

    // Whether the face has a MATH table.
    virtual bool hasMath() const = 0;
    virtual float constant(Constant c) const = 0;
    // The glyph of a character; 0 when the face has none.
    virtual uint32_t glyph(char32_t c) const = 0;
    // The glyph an OpenType feature ("ssty", "flac") at `value` puts in place
    // of that one, or that one.
    virtual uint32_t alternate(char32_t c, const char* feature, uint32_t value) const {
        (void)feature;
        (void)value;
        return glyph(c);
    }
    virtual GlyphInk ink(uint32_t glyph) const = 0;
    virtual float italicCorrection(uint32_t glyph) const = 0;
    // Where an accent is centred over the glyph, from its origin.
    virtual float topAccent(uint32_t glyph) const = 0;
    // The kern of a script at that corner, `height` above the glyph's baseline.
    virtual float kern(uint32_t glyph, Corner corner, float height) const = 0;
    // The larger forms, smallest first.
    virtual std::vector<Variant> variants(uint32_t glyph, bool vertical) const = 0;
    virtual Assembly assembly(uint32_t glyph, bool vertical) const = 0;
};

// The marks of a mathematical box that are not text: glyphs by id (a stretched
// fence, a large operator, a radical), rules and lines. In px about the
// origin of the box's content area, y down; painted in its `color`.
struct MathPaint {
    struct Glyph {
        uint32_t id = 0;
        float x = 0, y = 0;     // the glyph's origin
        float sx = 1, sy = 1;   // scaled about it; sx < 0 is mirrored
    };
    struct Line {
        float x1 = 0, y1 = 0, x2 = 0, y2 = 0, thickness = 1;
    };
    struct Ellipse {
        float cx = 0, cy = 0, rx = 0, ry = 0, thickness = 1;
    };
    std::shared_ptr<const MathFont> font;   // of the glyphs
    std::vector<Glyph> glyphs;
    std::vector<Rect> rules;
    std::vector<Line> lines;
    std::vector<Ellipse> ellipses;

    bool empty() const { return glyphs.empty() && rules.empty() && lines.empty() && ellipses.empty(); }
};

}  // namespace htmlayout::layout::math
