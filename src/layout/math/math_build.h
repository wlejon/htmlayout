#pragma once
// The two passes of mathematical layout, private to layout/math. A Builder
// first measures the subtree into MathBoxes, touching no LayoutBox of it, and
// then places them; the intrinsic width is the first pass alone.

#include "layout/box.h"
#include "layout/math/math_font.h"
#include "layout/math/math_operators.h"

#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace htmlayout::layout::math {

enum class Tag : uint8_t {
    Other, Math, Mrow, Mi, Mn, Mo, Mtext, Ms, Mspace, Mfrac, Msqrt, Mroot, Msub, Msup, Msubsup, Munder, Mover,
    Munderover, Mmultiscripts, Mprescripts, None, Mtable, Mtr, Mtd, Mstyle, Mpadded, Mphantom, Merror, Semantics,
    Maction, Menclose, Annotation,
};
Tag tagOf(const LayoutNode* node);

// An element's font for mathematics.
struct Face {
    std::shared_ptr<const MathFont> font;   // null when the consumer has none to ask
    std::string_view family, weight;
    float size = 16;
    float xHeight = 8;
    uint32_t script = 0;   // the letterform of scripts it is asked for (ssty)
    float constant(Constant c) const;
    // The glyph the text of a token has for `c`; 0 for none.
    uint32_t glyph(char32_t c) const {
        return !font ? 0 : script ? font->alternate(c, "ssty", script) : font->glyph(c);
    }
};

// A size an operator is to grow to.
struct Stretch {
    enum class Axis : uint8_t { None, Vertical, Horizontal };
    Axis axis = Axis::None;
    float ascent = 0, descent = 0;   // vertical
    float width = 0;                 // horizontal
};

// The operator at the core of an element, an <mo> or one it embellishes.
struct Operator {
    LayoutNode* core = nullptr;   // null when there is none
    char32_t character = 0;       // 0 for more than one
    OperatorEntry entry;
    float lspace = 0, rspace = 0;   // px
    bool grows(Stretch::Axis axis) const {
        return core && entry.stretchy && character &&
               (axis == Stretch::Axis::Horizontal) == stretchesHorizontally(character);
    }
};

// An element measured. Its place is its margin edge and its baseline, from the
// left of its parent's content and its parent's baseline, y down.
struct MathBox {
    struct Run {
        LayoutNode* node = nullptr;
        std::string text;
        float x = 0, width = 0;
        int sourceLength = 0;
    };

    LayoutNode* node = nullptr;
    float x = 0, y = 0;
    float width = 0, ascent = 0, descent = 0;   // of the margin box
    float contentWidth = 0, contentAscent = 0, contentDescent = 0;
    Edges margin, padding, border;
    float italic = 0;                           // the slant past its right edge
    float accent = std::numeric_limits<float>::quiet_NaN();   // where an accent sits, from x
    uint32_t glyph = 0;                         // when it is one glyph, for kerning
    std::shared_ptr<const MathFont> glyphFont;
    MathPaint paint;                            // about its content's left and baseline
    std::vector<Run> runs;
    std::vector<std::unique_ptr<MathBox>> children;
    bool foreign = false;                       // laid out by its own formatting context
    bool mirrors = false;                       // a right-to-left direction reverses its insides

    float accentX() const { return accent == accent ? accent : width / 2; }
};
using MathBoxPtr = std::unique_ptr<MathBox>;

// A glyph grown to a size: what paints it, about its origin.
struct Grown {
    std::vector<MathPaint::Glyph> glyphs;
    float width = 0, ascent = 0, descent = 0;
    float italic = 0;
    float accent = std::numeric_limits<float>::quiet_NaN();
};

class Builder {
public:
    // `root` is the element the layout is of, whose own size is layoutMath's.
    Builder(TextMetrics& metrics, const LayoutNode* root) : metrics_(metrics), root_(root) {}

    // Measures `node`, its operator grown to `stretch`.
    MathBoxPtr element(LayoutNode* node, const Stretch& stretch = {});
    // Writes the boxes of everything inside `b` whose own node is laid out.
    void fill(MathBox& b);

private:
    using Nodes = std::vector<LayoutNode*>;

    Face face(const LayoutNode* node);
    void size(MathBox& b, Tag tag);
    void close(MathBox& b);
    void place(MathBox& b, float parentAscent);

    // math_tokens.cpp
    void token(MathBox& b, const Face& f);
    void operatorToken(MathBox& b, const Face& f, const Stretch& stretch);
    void space(MathBox& b, const Face& f);
    void foreign(MathBox& b);
    void measureRun(MathBox& b, const Face& f, MathBox::Run& run, const std::u32string& text);

    // math_operator_use.cpp
    LayoutNode* coreOperator(LayoutNode* node);
    bool spaceLike(LayoutNode* node);
    Operator operatorOf(LayoutNode* node);

    // math_build.cpp
    void row(MathBox& b, const Nodes& kids, const Stretch& stretch);
    void padded(MathBox& b, const Face& f, const Nodes& kids, const Stretch& stretch);
    void enclosed(MathBox& b, const Face& f, const Nodes& kids);

    // math_scripts.cpp
    void fraction(MathBox& b, const Face& f, const Nodes& kids);
    void radical(MathBox& b, const Face& f, const Nodes& kids, bool indexed);
    void scripts(MathBox& b, const Face& f, const Nodes& kids, Tag tag, const Stretch& stretch);
    void limits(MathBox& b, const Face& f, const Nodes& kids, Tag tag, const Stretch& stretch);

    // math_table.cpp
    void table(MathBox& b, const Face& f);

    TextMetrics& metrics_;
    const LayoutNode* root_;
    const LayoutNode* dotless_ = nullptr;   // a token an accent takes the dot of
};

// Whether mathematical layout is what the element's `display` asks for, and not
// one of CSS's own, which any element of MathML can be given instead.
bool laidOutAsMath(const LayoutNode* node);
// The element children in the flow.
std::vector<LayoutNode*> inFlow(const LayoutNode* node);
// Whether math-style is normal: display style.
bool displayStyle(const LayoutNode* node);
bool rightToLeft(const LayoutNode* node);
float fontSizeOf(const LayoutNode* node);

// A MathML length ("2em", "150%"), a percentage being of `reference`.
// `otherwise` for one that is absent or is no length, as a bare number other
// than 0 is.
float mathLength(std::string_view value, float reference, float fontSize, float otherwise);
// An attribute's true or false, in any case.
bool flag(std::string_view value, bool otherwise);
bool equalsNoCase(std::string_view a, std::string_view b);
// The words of an attribute, and its n-th, the last one going on for ever.
std::vector<std::string_view> words(std::string_view value);
std::string_view nth(const std::vector<std::string_view>& list, size_t n);

// Moves everything inside a box by (dx, dy).
void shiftInside(MathBox& b, float dx, float dy);
// Takes `inner`'s children and marks into `b`, moved by (dx, dy).
void absorb(MathBox& b, MathBox&& inner, float dx, float dy);
// The ascent and descent of a box's content, from its children.
void extentOfChildren(MathBox& b);

// The glyph of `c` grown to `target` px in height or in width. False when its
// ordinary form is large enough, or there is no font to grow it with.
bool grow(const Face& f, char32_t c, bool vertical, float target, Grown& out);
// A large operator's display form. False when there is none larger.
bool growOperator(const Face& f, char32_t c, Grown& out);

}  // namespace htmlayout::layout::math
