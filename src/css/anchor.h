#pragma once
// The values of CSS Anchor Positioning 1, read and rewritten: anchor() and
// anchor-size() inside a length, position-area, self-alignment as a physical
// side, and the options of position-try-fallbacks applied to a box's position
// style. Where the boxes are is layout's business (layout/anchor_place.cpp).
//
// The axes here are the page's, x and y. Which of them is the inline one, and at
// which end each starts, is told by the FlowSides of the containing block, or of
// the box itself where a value names its own.
#include "css/cascade.h"
#include "css/logical.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace htmlayout::css {

// ---- Small readers ----

// `s` split at `sep` outside parentheses, each part trimmed; empty parts are
// left out. ' ' splits at any run of white space.
std::vector<std::string> splitTopLevel(std::string_view s, char sep);
// Does a comma list of dashed names (`anchor-name`, `anchor-scope`) hold `name`?
bool dashedListHas(std::string_view list, std::string_view name);
std::string lowerAscii(std::string_view s);

// ---- anchor() and anchor-size() ----

struct AnchorCall {
    bool size = false;   // anchor-size()
    std::string name;    // "--x", or empty: the default anchor
    std::string arg;     // the side, percentage or dimension, lower case; may be empty for a size
};

// Could `value` hold either function (or the keyword anchor-center)?
inline bool mentionsAnchor(std::string_view value) { return value.find("anchor") != std::string_view::npos; }

// `value` with every anchor function replaced by what `resolve` answers for
// it, in px, or, where it answers nothing (returns false), by the function's
// fallback. False when one has neither: the declaration is then invalid at
// computed-value time.
using AnchorResolver = std::function<bool(const AnchorCall&, float&)>;
bool substituteAnchors(std::string_view value, const AnchorResolver& resolve, std::string& out);

// The calls in `value`, those in fallbacks too.
void collectAnchorCalls(std::string_view value, std::vector<AnchorCall>& out);

// ---- Self-alignment ----

enum class SelfAlign : uint8_t { Normal, Stretch, Lo, Center, Hi, AnchorCenter };

struct SelfAlignment {
    SelfAlign at = SelfAlign::Normal;
    bool safe = false, unsafe_ = false;  // the overflow-position keyword
};

// Whether a flow starts at the high end (right, bottom) of the x or y axis.
bool startsHigh(const FlowSides& flow, bool xAxis);

// `justify-self` or `align-self`, as the low (left, top) or high side of the
// axis it is of: the containing block's inline axis for justify-self, which is
// y in a vertical one.
SelfAlignment parseSelfAlignment(std::string_view value, bool justify, const FlowSides& block, const FlowSides& self);

// ---- position-area ----

// The cells of the 3x3 grid round the anchor, inclusive on each axis:
// 0 before it, 1 across it, 2 after it, physically.
struct PositionArea {
    bool set = false;
    int8_t x0 = 0, x1 = 2, y0 = 0, y1 = 2;
};
// Unset for `none`; false (and unset) for what is no position-area.
bool parsePositionArea(std::string_view value, const FlowSides& block, const FlowSides& self, PositionArea& out);

// The alignment `normal` is on an axis whose cells are [c0, c1]: against the
// anchor from a side cell, centred in the middle one, centred on the anchor
// when all three are taken.
SelfAlign areaAlignment(int c0, int c1);

// ---- Position options ----

enum PosProp : uint8_t {
    PosTop, PosRight, PosBottom, PosLeft,
    PosMarginTop, PosMarginRight, PosMarginBottom, PosMarginLeft,
    PosWidth, PosHeight, PosMinWidth, PosMinHeight, PosMaxWidth, PosMaxHeight,
    PosPropCount
};
extern const std::array<std::string_view, PosPropCount> kPosPropNames;

// What an option may change of a box: its insets, margins, sizes, alignment,
// area and anchor.
struct PositionStyle {
    std::array<std::string, PosPropCount> v;
    SelfAlignment alignX, alignY;
    PositionArea area;
    std::string anchor;  // position-anchor
};

enum class TryTactic : uint8_t { FlipBlock, FlipInline, FlipStart, FlipX, FlipY };

struct TryOption {
    std::string rule;                // the @position-try rule's name, or empty
    std::vector<TryTactic> tactics;  // in the order written
    std::string area;                // a position-area on its own, or empty
};

// position-try-fallbacks: empty for `none`. An option that cannot be read is left out.
std::vector<TryOption> parseTryFallbacks(std::string_view value);

// `s` with the rule's declarations over it. `style` is the box's computed
// style, whose custom properties the rule's var()s read.
void applyTryRule(PositionStyle& s, const PositionTryRule& rule, const ComputedStyle& style, const FlowSides& block);

// `s` mirrored: along one axis of the containing block or the page, or across
// the diagonal through the containing block's start corner.
void applyTryTactic(PositionStyle& s, TryTactic tactic, const FlowSides& block);

}  // namespace htmlayout::css
