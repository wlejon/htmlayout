#pragma once
#include "layout/box.h"
#include "layout/style_cache.h"

namespace htmlayout::layout {

// Determines which layout algorithm to use for a node based on
// its computed display property, then dispatches to the right one.
//
// Incremental: a node whose subtree is clean and whose available space is
// unchanged since the last pass is returned untouched, cached geometry and all.
void layoutNode(LayoutNode* node, float availableWidth, TextMetrics& metrics);

// True if `node` has to be laid out at this width — in which case it has been
// claimed for this pass and its box cleared, ready to be written. False if its
// cached subtree is still valid, in which case the caller must lay out nothing
// and must not touch the box.
//
// Only callers that write into a node's box *before* laying it out need this;
// everyone else just calls layoutNode(), which does the same thing internally.
// The absolute pass is the one such caller: it pre-writes a stretched height so
// a top+bottom-pinned flex or grid container sizes its children against a
// definite cross axis, and layoutNode() clearing the box would throw that away.
bool beginLayoutNode(LayoutNode* node, float availableWidth);

// Claim `node` for this pass as part of its parent's flow: its box (and its
// text children's) is cleared and the parent writes it — never layoutNode().
// For an inline element flattened into its block's line boxes, whose geometry
// is wherever those lines fall; it holds no subtree of its own to reuse, so it
// is claimed afresh on every visit.
void claimForParentFlow(LayoutNode* node);

// Sentinel values for intrinsic sizing keywords. Valid CSS sizing values are
// non-negative, so these specific negative values cannot collide with real lengths.
constexpr float SIZING_MIN_CONTENT = -10.0f;
constexpr float SIZING_MAX_CONTENT = -20.0f;
constexpr float SIZING_FIT_CONTENT = -30.0f;
constexpr float SIZING_CALC_SIZE = -40.0f;

// Check if a CSS value is an intrinsic sizing keyword, or a calc-size(), which
// is worked out from one. `stretch` is one too: the size there is room for.
bool isIntrinsicSizingKeyword(const std::string& value);
bool isCalcSize(const std::string& value);
bool isStretchKeyword(const std::string& value);

// calc-size(<basis>, <sum>) as a content size, `content` being the basis's and
// `edges` the padding and border, which `size` includes under border-box.
float resolveCalcSize(const std::string& value, float content, float edges, bool borderBox, float reference,
                      float fontSize);

// The same for a calc-size() height, over the height the box took as auto.
void applyCalcSizeHeight(LayoutNode* node, float fontSize);

// Holds the box's height to a max-height and a min-height that are calc-size(),
// `content` being the height of what is in it.
void applyCalcSizeLimits(LayoutNode* node, float content, float fontSize);

// Compute min-content width: the narrowest an element can be without overflow.
// Each word goes on its own line.
float computeMinContentWidth(LayoutNode* node, TextMetrics& metrics);

// The content height of a node whose height is a percentage of one that is
// known from the styles alone: a length on its parent, or a percentage of such
// again. Negative for any other, a height that is no percentage included.
float percentContentHeight(const LayoutNode* node);
// The content height a node's own height property gives it, a percentage being
// of `of`; negative where it gives none.
float setContentHeight(const LayoutNode* node, float of, float fontSize);

// Compute max-content width: the width if the content never wraps.
float computeMaxContentWidth(LayoutNode* node, TextMetrics& metrics);

// The content width of a box whose `width` is an intrinsic sizing keyword:
// its min-content or max-content width, or (fit-content) the latter held to
// `available`, the content width there is room for.
float intrinsicKeywordWidth(LayoutNode* node, const std::string& keyword,
                            float available, TextMetrics& metrics);

// A content width held by the box's max-width and then its min-width, which
// wins (CSS2 §10.4). Percentages are of `available`, the containing block's
// width; the box's margin, padding and border are resolved.
float holdWidth(LayoutNode* node, float width, float available, float fontSize, TextMetrics& metrics);
// The auto margins of a block-level box, flex and grid containers among them,
// whose width is known: they share what the box leaves of `availableWidth`
// (CSS 2.1 §10.3.3), and at both sides centre it. Floats and inline-level boxes
// have none.
void shareInlineMargins(LayoutNode* node, float availableWidth);

// Set the viewport used to resolve vw/vh/vmin/vmax units. Called once per layout
// pass by layoutTree() so the workhorse length resolver (which has no node/context
// in hand) can size viewport-relative units against the real viewport rather than
// the local percentage reference. A dimension of 0 means "unknown" — viewport units
// then fall back to the percentage reference, preserving pre-viewport behavior.
void setLayoutViewport(float width, float height);

// Set the root element (<html>) font-size in px, used to resolve rem units.
// Called once per layout pass by layoutTree() so the per-site resolver — which
// has no node in hand — can size rem against the document root rather than a
// hardcoded 16px. A non-positive value falls back to 16 (the initial font-size).
void setRootFontSize(float px);

// Set the font-metric context (in px) used to resolve ch and ex units for the
// element currently being laid out: chPx is the advance width of "0", exPx the
// x-height, both in the element's own font at its own size. Layout calls this
// right before resolving that element's lengths. Passing 0 for either restores
// the 0.5em fallback for that unit.
void setLengthFontContext(float chPx, float exPx);

// Resolve CSS length values (px, em, rem, %, vw, vh, vmin, vmax, ch, pt, auto) to pixels.
// Supports calc() expressions.
float resolveLength(const std::string& value, float referenceSize, float fontSize);

// The font size a node's lengths and text are measured at. A size of zero is a
// size: its text takes no room and its em is nothing. Only what is missing (a
// text node has no style of its own), negative or unreadable is `fallback`.
float usedFontSize(const LayoutNode* node, float fallback = 16.0f);

// The columns of a multi-column container `contentWidth` wide. With both a
// count and a width the count is a maximum; a normal gap is 1em.
struct ColumnGeometry { int count = 1; float width = 0, gap = 0; };
ColumnGeometry columnGeometry(const std::string& count, const std::string& width, const std::string& gap,
                              float contentWidth, float fontSize);

// Viewport-aware length resolution: uses separate viewport width/height for vw/vh units.
float resolveLength(const std::string& value, float referenceSize, float fontSize,
                    float viewportWidth, float viewportHeight);

// Resolve line-height value. "normal" resolves to ~1.2 * fontSize
// rather than 0. A unitless number (e.g. "1.5") is a multiplier of fontSize.
float resolveLineHeight(const std::string& value, float fontSize);

// Preferred overload: "normal" resolves to the font's intrinsic line height
// (ascent + descent + leading) via TextMetrics, matching browser behavior.
// Falls back to 1.2 * fontSize if metrics returns <= 0.
float resolveLineHeight(const std::string& value, float fontSize,
                        const std::string& fontFamily,
                        const std::string& fontWeight,
                        TextMetrics& metrics);

// The four sides of one edge property, named up front instead of spelled out per
// call. The old signature took a `prefix` and pasted "-top"/"-right"/... onto it,
// which built four std::strings every call — and "border-bottom-width" is 19
// characters, past the small-string limit, so resolving one box's borders meant
// four mallocs. resolveEdges alone runs ~18,000 times in a cold pass.
struct EdgeProps {
    Prop top, right, bottom, left;
};
inline constexpr EdgeProps kMarginProps{Prop::MarginTop, Prop::MarginRight,
                                        Prop::MarginBottom, Prop::MarginLeft};
inline constexpr EdgeProps kPaddingProps{Prop::PaddingTop, Prop::PaddingRight,
                                         Prop::PaddingBottom, Prop::PaddingLeft};

// Parse edges (margin, padding) from computed style.
Edges resolveEdges(const LayoutNode* node, const EdgeProps& props,
                   float referenceWidth, float fontSize);

// Border widths, which are only applied where border-*-style is not `none`. The
// same loop was written out five times — once each in block, flex, grid, inline
// and table layout — and each copy pasted together the same eight property names.
Edges resolveBorders(const LayoutNode* node, float referenceWidth, float fontSize);

// The width that percentages of the node's own margin and padding are of: the
// one its parent named in this pass (setEdgeBasis, before every layout of the
// node), else the available width it is laid out at. Naming another than the
// last layout had lays a node with such percentages out again.
float edgeBasis(const LayoutNode* node, float availableWidth);
void setEdgeBasis(LayoutNode* node, float width);

// Whether `value`, a height property of `node`, holds a percentage of a height
// that is not known: its containing block's follows from its contents. Such a
// height is auto, a minimum 0 and a maximum none.
// `stretch` is of that height too.
bool isIndefiniteHeight(const LayoutNode* node, const std::string& value);

// A height property of `node` as the size box-sizing says it is of; negative
// where it sets none: auto, none, a content keyword, or indefinite as above.
// The node's margin, padding and border are resolved.
float resolveHeight(const LayoutNode* node, const std::string& value, float fontSize);

// How far position: relative moves a box whose containing block is `width` wide
// and `height` high (negative: it follows from the contents, and a percentage
// of it is auto). `fontSize` is the parent's.
struct RelativeShift { float x = 0, y = 0; };
RelativeShift relativeShift(const LayoutNode* node, float width, float height, float fontSize);
// Moves an inline-level box that its line has just placed, or a float, by those
// offsets, if it is relatively positioned.
void moveOnLine(LayoutNode* node, float width, float fontSize);

// Move everything inside `node` down by dy: its child boxes (descendant block
// boxes are relative to their parent, so the children carry them) and the
// placed text runs of every text descendant, which are stored on the
// TextNode in the formatting root's content space. A table cell's
// vertical-align and a button's centred content.
void shiftContentY(LayoutNode* node, float dy);

// The height a box is laid out at, as its height property would say it: the one
// its container decided on, else its own; negative where its contents say.
float usedHeight(const LayoutNode* node, float fontSize);

// Whether a block's align-content places its contents, which makes it a
// formatting context of its own (CSS Box Alignment §5.1.1).
bool alignsBlockContent(const LayoutNode* node);

// A <button>'s content sits in an anonymous box centred in the block
// dimension when the button is taller than it (HTML §15.5 button layout; a
// flex or grid button lays out its own items and is left alone): called with
// the content's flowed height once the button's content box height is final.
// Any other block's go where its align-content says.
void placeBlockContent(LayoutNode* node, float flowHeight);
// The same for one that a flex or grid container gives another height than the
// one it has just been laid out at (nothing is done if that is its height).
void placeBlockContentAt(LayoutNode* node, float height);

// Post-layout pass: position all absolute/fixed elements against their
// correct containing blocks. Called automatically by layoutTree().
void layoutAbsoluteElements(LayoutNode* root, const Viewport& viewport, TextMetrics& metrics);

} // namespace htmlayout::layout
