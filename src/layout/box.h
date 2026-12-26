#pragma once
#include "layout/float_rect.h"
#include "layout/margin_strut.h"
#include "css/cascade.h"
#include "layout/flow_memo.h"
#include "layout/layout_stats.h"
#include "layout/style_props.h"
#include <array>
#include <functional>
#include <string>
#include <string_view>
#include <vector>
#include <span>
#include <initializer_list>
#include <limits>
#include <memory>
#include <cstdint>
#include <utility>
#include <algorithm>

namespace htmlayout::layout {

// A positioned rectangle
struct Rect {
    float x = 0, y = 0, width = 0, height = 0;
};

// Edge values (margin, padding, border)
struct Edges {
    float top = 0, right = 0, bottom = 0, left = 0;
};

// Geometry of one placed text run within a TextNode's layout box. Populated
// by inline layout for each run returned by breakTextIntoRuns. Coordinates
// are in the same space as LayoutBox.contentRect (relative to the containing
// block's border box for block children; absolute after layoutTree converts).
//
// srcStart/srcEnd are byte offsets into the original (uncollapsed) source
// text of the TextNode, so callers can map DOM Range endpoints to runs for
// caret placement and selection rendering. The displayed `text` is the
// post-processing string the renderer draws and may be shorter than
// (srcEnd - srcStart) when whitespace was collapsed.
struct PlacedTextRun {
    int   srcStart  = 0;
    int   srcEnd    = 0;
    float x         = 0;
    float y         = 0;
    float width     = 0;
    float height    = 0;
    std::string text; // rendered substring (for prefix-width lookups)
    uint8_t part = 0;     // 1: ::first-letter's text, 2: ::first-line's
    int generated = 0;    // trailing bytes of `text` with no source (a hyphen)
    float fontSize = 0;   // the size a part run was measured at; 0: its element's
};

struct AnchorPlacement;   // layout/anchor.h
struct AnchorState;
struct FlowPlace;         // layout/flow_axes.cpp
struct GridUsed;          // layout/grid_used.h
namespace math {          // layout/math/math_font.h
class MathFont;
struct MathPaint;
}

// The output of layout: a positioned box with resolved geometry
// A baseline can be above the box's top (contents that reach out of it), so no
// ordinary number says that there is none.
inline constexpr float kNoBaseline = std::numeric_limits<float>::lowest();
inline bool hasBaseline(float offset) { return offset > kNoBaseline; }

struct LayoutBox {
    Rect contentRect;       // content area position and size
    Edges margin;
    Edges padding;
    Edges border;

    // The margins inside this box that adjoin its own top and bottom one, and
    // collapse with them (block layout's; none elsewhere). `margin` stays the
    // box's own. Through: nothing holds top and bottom apart, and all of them
    // are in marginsAtTop.
    MarginStrut marginsAtTop, marginsAtBottom;
    bool marginsThrough = false;

    // How far down its flow reaches, margins and all, before min/max-height
    // clamping: layout's part of naturalHeight.
    float flowExtent = 0;

    // How far this box's content reaches to the right of its content box's left
    // edge and down from its top, never less than contentRect's size.
    // Scrollable overflow in CSS Overflow 3 terms: every descendant box that is
    // not clipped by a scroll container below this one, and the absolutely
    // positioned boxes whose containing block is this box or lies inside it
    // (fixed boxes still looking for the viewport are left out); in a scroll
    // container the in-flow children's margin boxes too. Independent of this
    // box's own scroll offset. What is not such a flow counts only past the end
    // padding, so that scrollWidth = naturalWidth + horizontal padding and
    // scrollHeight = naturalHeight + vertical padding. Computed by the
    // post-order hit-bounds pass at the end of layoutTree(), so it covers every
    // layout mode (block, flex, grid, table) and the absolute pass.
    float naturalWidth = 0, naturalHeight = 0;

    // The same to the left of the content box and above it, for a box that
    // scrolls that way (scrollsBack in subtree_bounds.h), whose content past
    // the other edge is out of reach; 0 for any other. They add to scrollWidth
    // and scrollHeight, and scrollLeft and scrollTop go down to minus them.
    float naturalLeft = 0, naturalTop = 0;

    // Pure flow height of the content (line-box stack / block-children
    // extent), BEFORE any explicit height / min-max override — unlike
    // flowExtent, which folds contentRect.height in. Table cells center
    // their content against this (a height:120px cell with one 20px line
    // must report 20 here, not 120). Negative = not computed (non-block
    // layout paths).
    float flowHeight = -1.0f;

    // A table's captions stand above and below what its border and background
    // go around, inside its box: how high they are.
    float captionsAbove = 0.0f, captionsBelow = 0.0f;

    // Whether text content was truncated: by overflow (text-overflow: ellipsis,
    // on inline boxes), or — on a block container — by line-clamp cutting
    // lines off after the clamp point.
    bool textTruncated = false;

    // The content height -webkit-line-clamp cut this box from, 0 when it cut
    // nothing. Browsers count it in scrollHeight, by which a page finds that
    // its text was cut; it cannot be scrolled to.
    float unclampedHeight = 0;

    // This box lies after a line-clamp container's clamp point (see
    // `line-clamp` / `-webkit-line-clamp` in block.cpp): it keeps its laid-out
    // geometry but is not rendered and not hit-testable, and a consumer
    // painting the tree should skip it together with its subtree. Text inside
    // needs no flag — clamping edits the placed runs directly (lines after the
    // clamp point lose their runs, the last kept line carries the ellipsis), so
    // a consumer that paints textRuns already gets the clamped text.
    bool clampHidden = false;

    // The line boxes this block container placed for its own inline content
    // (anonymous or not), in content coordinates: top/height of each line box
    // and the inline extent available to it (left edge + width, narrowed by
    // floats and text-indent). Line-clamp counts lines through these. Empty
    // for non-block layout paths.
    struct LineBoxRecord {
        float top = 0, height = 0, left = 0, width = 0;
    };
    std::vector<LineBoxRecord> lineBoxes;

    // The boxes of this block's ::first-letter (1) and ::first-line (2), in
    // content coordinates like the line boxes.
    struct PartBox {
        uint8_t part = 0;
        Rect contentRect;
        Edges margin, padding, border;
    };
    std::vector<PartBox> partBoxes;

    // The border box of a block divided over columns, in each of them, about
    // the top left of its whole border box. Empty for a box in one piece.
    std::vector<Rect> fragments;

    // Needs re-layout. Set by markDirty()/markSubtreeDirty() when the node's
    // style, content or structure changed; cleared by layoutNode() once the
    // node has been laid out. A node whose flag is clear holds geometry that
    // is still valid for the inputs recorded in LayoutNode's cached* fields,
    // and layoutNode() skips it (and its whole subtree) outright.
    //
    // Text nodes are never passed to layoutNode() — their parent's inline
    // layout owns their boxes — so their flag stays set, which is what makes
    // a dirty parent always re-measure its text.
    bool dirty = true;

    // Placed text runs — filled for text nodes during inline layout. Empty
    // for every other kind of node. Cleared on each relayout.
    std::vector<PlacedTextRun> textRuns;
    // How those runs go, a FlowMode (flow_axes.h): 0 left to right; 1 and 2
    // down, turned a quarter right; 3 up, turned left. A turned run's width and
    // height are those of the upright rectangle it fills.
    uint8_t textFlow = 0;

    // Floats established by descendants that this block does NOT contain
    // (it is not a block-formatting-context root, so per CSS2 §9.4.1 the
    // floats belong to the nearest BFC ancestor and keep intruding into
    // following content). The parent adopts them into its own float list.
    std::vector<FloatRect> escapedFloats;

    // Distance from the top of contentRect to the box's text baseline, set
    // by inline layout when the box has inline-level content. Inline boxes
    // record their first-line baseline (the parent line box aligns an inline
    // child by its first line); blocks and inline-blocks record their last
    // in-flow line's baseline (CSS2 §10.8.1: the baseline of an inline-block
    // is the baseline of its last line box). kNoBaseline means there is none —
    // per spec the parent then synthesizes one from the bottom margin edge.
    float baselineOffset = kNoBaseline;
    // The first in-flow line's baseline, measured the same way: what flex and
    // grid baseline alignment use (css-align-3 §9.1). Set by block inline
    // layout; kNoBaseline when the box has no line of its own.
    float firstBaselineOffset = kNoBaseline;

    // Content extents of a non-replaced inline element, measured from its
    // first-line baseline (positive above/below). The element's own box is
    // only its font strip (Chromium's fragment geometry — see layoutInline),
    // so taller content (inline-block children, wrapped lines) overflows it;
    // parent line boxes size against these extents instead of the box height.
    // Deliberately EXCLUDES the element's own first-line text: that is
    // covered by the element's leaded (line-height) contribution, which with
    // a negative half-leading is smaller than the glyphs (CSS2 §10.8.1).
    // Negative means "not an inline / not computed" — parents fall back to
    // box-height-based sizing.
    float inlineExtentAbove = -1.0f;
    float inlineExtentBelow = -1.0f;

    // Subtree hit-test bounds: the union of this node's border box and all
    // descendant boxes (each descendant's own transform + clipping folded in),
    // in the SAME space as contentRect (relative to the parent's content
    // origin). hitTest() rejects an entire subtree in O(1) when the point lies
    // outside this rect — the browser "visual-overflow rect" trick that turns
    // hit testing from O(element count) into O(tree depth). Computed by the
    // post-order pass at the end of layoutTree(). width < 0 is the sentinel for
    // "not computed" — hitTest then skips pruning and walks the whole tree.
    // The pass reuses a subtree's bounds when it did not lay that subtree out,
    // so a change that moves where a box is hit without moving its box (a
    // transform) resets width to < 0 on the box and each ancestor, and the
    // next layoutTree() recomputes just that chain.
    Rect hitBounds{0, 0, -1, -1};

    // Scrollable overflow: hitBounds without the fixed-position boxes that
    // reach this node unabsorbed. Those sit against the viewport, not in the
    // document, so they must not stretch what the root scroller can scroll
    // to. Same space and sentinel as hitBounds; computed by the same pass.
    Rect scrollBounds{0, 0, -1, -1};

    // An absolute or fixed box's margin corner in its containing block, and that
    // block's size. width < 0 for every other box.
    Rect placed{0, 0, -1, -1};

    // Set on an absolute or fixed box an anchor holds: how far from here it
    // paints, and whether it is hidden. Shared by every copy of the box, so
    // followAnchor() on the node moves the consumer's copy too.
    std::shared_ptr<AnchorPlacement> anchor;

    // The marks of a MathML box that are not text (stretched operators,
    // radicals, fraction bars), about the origin of its content area.
    std::shared_ptr<const math::MathPaint> math;

    // A grid container's tracks and lines as laid out; null for every other box.
    std::shared_ptr<const GridUsed> grid;

    // Full box dimensions including padding + border
    float fullWidth() const { return contentRect.width + padding.left + padding.right + border.left + border.right; }
    float fullHeight() const { return contentRect.height + padding.top + padding.bottom + border.top + border.bottom; }

    // Outer box including margin
    Rect marginBox() const {
        return {
            contentRect.x - padding.left - border.left - margin.left,
            contentRect.y - padding.top - border.top - margin.top,
            fullWidth() + margin.left + margin.right,
            fullHeight() + margin.top + margin.bottom
        };
    }
};

// Abstract interface for a node in the layout tree.
// Consumers implement this to bridge their DOM.
struct LayoutNode {
    LayoutNode() = default;

    virtual ~LayoutNode() = default;

    // Move-only. The style cache below is a unique_ptr, which makes copying a node
    // ill-formed anyway — but declaring that deliberately is the honest version:
    // layout identifies nodes by address (parents cache pointers to children, the
    // reuse machinery keys on the node's own recorded inputs), so a copied node was
    // never a second node, only a way to lose track of the first.
    LayoutNode(LayoutNode&&) = default;
    LayoutNode& operator=(LayoutNode&&) = default;
    LayoutNode(const LayoutNode&) = delete;
    LayoutNode& operator=(const LayoutNode&) = delete;

    // Identity
    virtual std::string_view tagName() const = 0;
    virtual bool isTextNode() const = 0;
    virtual std::string_view textContent() const = 0;

    // Tree
    virtual LayoutNode* parent() const = 0;
    virtual std::span<LayoutNode* const> children() const = 0;

    // Computed style (from the CSS cascade)
    virtual const css::ComputedStyle& computedStyle() const = 0;

    // The style of this element's ::first-letter (1) or ::first-line (2), null
    // when no rule gives it one. Asked only once notePartStyles() was called
    // (text_parts.h). `partKey` is what the last layout found in effect here.
    virtual const css::ComputedStyle* partStyle(int part) const { (void)part; return nullptr; }
    uintptr_t partKey = 0;

    // HTML attribute lookup for layout-affecting presentational attributes
    // (colspan, rowspan, width, height, align on table cells, etc.).
    // Default returns empty; consumers override to bridge to their DOM.
    virtual std::string_view attribute(std::string_view name) const { (void)name; return {}; }

    // Replaced element intrinsic size (e.g. <input>, <textarea>, <select>).
    // Returns true if this node has an intrinsic size, false otherwise.
    virtual bool intrinsicSize(float& w, float& h, float maxWidth) const { return false; }

    // True when intrinsicSize() reports a *fixed intrinsic aspect ratio* — i.e.
    // replaced media (<img>, <canvas>, <video>, <svg>) whose width and height
    // scale together. Form controls (<input>, <textarea>, <select>) report an
    // intrinsic size but NOT a locked ratio, so they return false. Layout uses
    // this to preserve the ratio when one axis is constrained away from its
    // intrinsic value (CSS2 §10.4) — e.g. max-width shrinking a canvas's width
    // must shrink its height to match. Default false.
    virtual bool hasIntrinsicRatio() const { return false; }

    // Scroll offsets in px. Used by hit testing to map the test point into
    // the child coordinate space when an element scrolls its content. Default
    // is 0 (no scrolling). Consumers that expose scrolling containers should
    // override these.
    virtual float scrollLeftPx() const { return 0.0f; }
    virtual float scrollTopPx()  const { return 0.0f; }

    // A position: sticky box's scroll-time clamp: how far from where layout
    // put it the host paints it now (layout leaves a sticky box in flow; its
    // offsets are thresholds against the scrollport, which the host owns).
    // Hit testing adds it. Default 0.
    virtual void stickyOffsetPx(float& dx, float& dy) const { dx = 0.0f; dy = 0.0f; }

    // ---- Anchor positioning (layout/anchor.h) ----
    // The anchor of a box whose position-anchor is `auto`: an open popover's
    // invoker, a pseudo-element's element. Null for none.
    virtual LayoutNode* implicitAnchor() const { return nullptr; }
    // The @position-try rule of that name in the node's document, or null.
    virtual const css::PositionTryRule* positionTryRule(std::string_view name) const { (void)name; return nullptr; }
    // Painted over the document, clear of its ancestors' scrolling and clips
    // (an open popover, a modal dialog)?
    virtual bool paintsInTopLayer() const { return false; }
    // Asked of the root: the viewport's own scroll offset.
    virtual void viewportScrollPx(float& x, float& y) const { x = 0.0f; y = 0.0f; }

    // The transform a box with an offset-path (Motion Path 1) takes from it, as
    // a transform list applied between `scale` and `transform` about the
    // transform-origin, for a border box of this size. The host owns path
    // geometry; asked only of a node whose offset-path is not none.
    virtual std::string offsetTransform(float borderBoxW, float borderBoxH) const {
        (void)borderBoxW;
        (void)borderBoxH;
        return {};
    }

    // Generated content boxes for ::before / ::after. Consumers return a
    // synthesized LayoutNode for each pseudo-element whose `content` resolves
    // to a non-empty string, otherwise null. The pseudo is treated as an
    // anonymous inline child prepended (before) or appended (after) to the
    // element's child sequence by getLayoutChildren().
    virtual LayoutNode* pseudoBefore() const { return nullptr; }
    virtual LayoutNode* pseudoAfter()  const { return nullptr; }

    // Output: layout writes the positioned box here
    LayoutBox box;

    // Available height from containing block (for percentage height resolution).
    // Set by the parent before layout; 0 means percentage heights resolve to auto.
    float availableHeight = 0;

    // Flexed used content width, set (>= 0) by a flex container before laying
    // out a row-direction item whose main size was grown/shrunk away from its
    // style width. Block, flex and grid layout use it in place of the resolved
    // style width so the item's CHILDREN see the flexed size, not the
    // specified one (and a percentage width is not resolved a second time).
    // -1 means "no override". The flex container resets it after layout.
    float overrideContentWidth = -1.0f;
    // And its content height, where that is not what its own height says: a
    // column's item that has flexed, or one stretched to nothing. kHeightAsAuto
    // where its own height is the parent's to add (a table's cell).
    float overrideContentHeight = -1.0f;
    static constexpr float kHeightAsAuto = -2.0f;

    // The floats of the blocks around this one that reach into it, about its
    // border box's top left: its lines keep clear of them. An input of its
    // layout as the available width is (setFloatsBeside, block_floats.cpp).
    std::vector<FloatRect> floatsBeside;

    // The containing block's width, which percentages of margin and padding
    // are of, where the parent lays this box out at another: a flex item's
    // available width is its flexed size. Set by setEdgeBasis for the pass
    // named; edgeBasis reads it.
    float edgeBasisWidth = std::numeric_limits<float>::quiet_NaN();
    uint32_t edgeBasisPass = 0;

    // Viewport height, propagated from root to all descendants.
    // Used as fallback for absolute elements whose containing block has no definite height.
    float viewportHeight = 0;

    // ---- Static position (CSS 2.1 §10.3.7 / §10.6.4) ----
    //
    // Where this out-of-flow box *would* have started had it been `static`:
    // the margin edge of its hypothetical in-flow box, in its DOM parent's
    // content-area coordinates. An absolute or fixed box whose offsets on an
    // axis are both `auto` is placed there — not at its containing block's
    // origin, which is the mistake that puts every `position:fixed` dropdown
    // with no `left` in the top-left corner of the window instead of under the
    // menu that owns it.
    //
    // Written by the in-flow pass at the point it skips the box (block.cpp),
    // read by layoutAbsoluteElements(). `staticPosPass` is the layout pass that
    // wrote it: a box whose parent's flow did not run this pass has no fresh
    // static position, and the previous one is used rather than nothing.
    float staticPosX = 0.0f;
    float staticPosY = 0.0f;
    uint32_t staticPosPass = 0;

    // ---- Incremental layout ----
    //
    // The inputs of the pass that produced `box`. Everything layout learns
    // about a node from outside it arrives through these three values (plus
    // the two document-globals below), so a clean node re-entered with the
    // same inputs would recompute exactly the box it already has — layoutNode()
    // returns immediately and its entire subtree is skipped. The node's own
    // position is written by its parent *after* layoutNode() returns, so a
    // reused box needs no repositioning of its own; contentRect.x/y being
    // stale on entry is expected.
    //
    // NaN never compares equal, so a node that has never been laid out (or was
    // reset) always runs.
    float cachedAvailWidth    = std::numeric_limits<float>::quiet_NaN();
    float cachedAvailHeight   = std::numeric_limits<float>::quiet_NaN();
    float cachedOverrideWidth = std::numeric_limits<float>::quiet_NaN();
    float cachedOverrideHeight = std::numeric_limits<float>::quiet_NaN();
    // The content size the box held when this pass last laid the node out —
    // the height a flex or grid parent writes in before the final layout is an
    // input to it (a nested `flex: 1` distributes that space), so a re-visit
    // is the same question only if it comes in with the same preset. See
    // layoutNode(): a same-pass re-visit with every input equal is skipped.
    float visitPresetW = std::numeric_limits<float>::quiet_NaN();
    float visitPresetH = std::numeric_limits<float>::quiet_NaN();

    // The kind of formatting context that last laid out this node's children,
    // 0 for none yet. What one kind writes into a child's box (a column's
    // share of its height) another does not, though it may ask with the same
    // inputs: when it changes, the children's boxes are not reused.
    uint8_t childContext = 0;

    // The pass in which layoutNode() last cleared this box. Layout is allowed
    // to call layoutNode() on the same node more than once per pass — a flex or
    // grid container measures an item, resolves its tracks, writes the used size
    // straight into the item's box, and lays it out again to distribute that
    // size — so the box is cleared on the *first* call of each pass and left
    // alone on the rest, which is what lets those writes survive as inputs.
    uint32_t lastLayoutPass = 0;

    // Whether line-clamp cut this block the last time it was laid out. It
    // outlives the box (cleared each pass), so a block that stops clamping
    // can still undo the flags it left on descendants whose boxes are reused.
    bool lineClamped = false;

    // Whether text-overflow: ellipsis truncated one of this block's lines the
    // last time it was laid out — same reason as lineClamped: the truncation
    // edits descendants' boxes, which must be laid out afresh next time.
    bool textOverflowed = false;

    // How far right (content coordinates) the lines text-overflow truncated
    // reached before the cut, or 0. The ellipsis is a paint effect: the text
    // it hides is still this box's scrollable overflow (CSSOM scrollWidth,
    // css-overflow-3 §2.2), so computeSubtreeHitBounds folds it into
    // naturalWidth after the cut runs have stopped reaching that far.
    float textOverflowReach = 0.0f;

    // The box position box.hitBounds was last derived against. A pass that skips
    // this subtree (nothing in it laid out) compares it to the current position
    // to see how far the parent has moved the box, and translates the cached
    // bounds by that much instead of re-deriving them. See computeSubtreeHitBounds.
    float hitBoundsOriginX = 0.0f;
    float hitBoundsOriginY = 0.0f;
    // Where hitBounds and scrollBounds begin (x, y of each) in this box's own
    // content space.
    std::array<float, 4> hitBoundsLocal{};
    // Its transform leaves the plane, so where it is seen also depends on its
    // parent's perspective: the bounds are worked out in every pass, and
    // hitTest() does not prune by them.
    bool hitBounds3D = false;

    // Out-of-flow descendants that this node's own `overflow` does NOT clip,
    // because their containing block is above it: absolutely positioned boxes
    // when nothing between them and here is positioned, and fixed ones always
    // (barring a transform). Both are unioned into hitBounds so the O(1)
    // subtree prune cannot reject a point that lands on one — a submenu hanging
    // outside its scrolling menu panel is the everyday case. Kept separate
    // because they keep travelling up: an ancestor absorbs them only when it is
    // the containing block they were looking for. Width < 0 means "none".
    Rect escapeAbsBounds{0.0f, 0.0f, -1.0f, -1.0f};
    Rect escapeFixedBounds{0.0f, 0.0f, -1.0f, -1.0f};

    // Cached intrinsic (content-based) widths — the result of
    // computeMin/MaxContentWidth over this subtree. Those walks are recursive
    // over every descendant, so without a cache one dirty flex/grid/shrink-to-fit
    // ancestor re-measures its entire subtree per pass. Intrinsic widths depend
    // only on subtree content and style, and any change to either arrives via
    // markDirty()/markSubtreeDirty() on a node inside the subtree — whose
    // walk-to-root passes through here — so those are the invalidation points.
    // -1 = not computed (intrinsic widths are never negative).
    float cachedMinContentW = -1.0f;
    float cachedMaxContentW = -1.0f;
    // The content height a percentage gave the node when they were cached
    // (percentContentHeight): a width that follows from it follows the
    // ancestors' heights, whose changes dirty nothing down here.
    float cachedAtPercentH = -1.0f;
    // With it, where a <br> or a kept newline ends a line inside: how wide its
    // first and its last line are. What stands before and after an inline box
    // shares those lines, not its widest one. -1 = all on one line.
    float maxContentFirstLineW = -1.0f, maxContentLastLineW = -1.0f;
    // The width of a box whose lines run across its parent's: its block size.
    float crossContentW = -1.0f;
    // The box as its flow laid it out, where that is not left to right and
    // down: `box` is given back to the next pass from here (flow_axes.h).
    std::shared_ptr<FlowPlace> flowPlace;
    bool flowsSeen = false;   // on a root: some box in it has been in a vertical writing mode

    // Flex measure cache. A flex container computes an auto-basis item's
    // hypothetical size by laying it out once before the real layout — for a
    // column container that measure is the item's laid-out height at the
    // container's inner width. Cache that scalar (keyed by the width it was
    // measured at) so a clean item doesn't re-lay its whole subtree just to
    // re-derive it. Invalidated by the markDirty()/markSubtreeDirty() walks,
    // like the intrinsic widths above.
    float measuredAtW = std::numeric_limits<float>::quiet_NaN();
    float measuredOuterMain = -1.0f;

    // The flex item cross size this node reported when it was last actually
    // laid out by its flex container (outer: content + padding + border +
    // margin). The box itself can't provide it later: align stretch writes
    // the stretched size back into the box, so re-deriving the cross size
    // from a reused box would feed the previous line height back into the
    // next line calculation and lines could never shrink. Recomputed on
    // every real (non-reused) item layout.
    float flexNaturalCross = -1.0f;

    // What this node contributed to its grid container's row sizing, and the
    // content height it had, when it was last actually laid out at its resolved
    // column width. Same reason flexNaturalCross exists: align-stretch writes
    // the stretched height straight into the box, so a reused box reports last
    // pass's stretched height as this pass's contribution and rows could only
    // ever ratchet upward. Recomputed on every real (non-reused) item layout.
    // NaN = never recorded, which a box reused on its first pass as a grid item
    // can be (a container restyled to display:grid dirties itself, not its
    // children) — negative margins make -1 an unsafe sentinel here.
    float gridNaturalOuterH = std::numeric_limits<float>::quiet_NaN();
    float gridNaturalContentH = std::numeric_limits<float>::quiet_NaN();
    float gridNaturalContentW = std::numeric_limits<float>::quiet_NaN();

    // What out-of-flow boxes this subtree contains. Lets
    // layoutAbsoluteElements() skip whole clean branches. 0: none. 2: absolute
    // ones, each against a containing block in here, so that nothing outside
    // reaches them. 3: absolute ones still looking for a block above. 1: any
    // other (fixed, anchored, on an offset-path, against a transformed box),
    // placed again every pass. Invalidated (-1) by the markDirty()/
    // markSubtreeDirty() walks, as the caches above are.
    int8_t subtreeHasPositioned = -1;

    // A long run of block children, remembered (layout/long_flow.h), and this
    // node's index in its parent's. The caller's children() decide.
    std::unique_ptr<FlowMemo> flowMemo;
    uint32_t flowIndex = 0xFFFFFFFFu;

    // The last pass that derived this box and those of its children again, and
    // the last that wrote boxes below it without going to each (cleared a
    // hidden subtree, cut lines). A consumer copying the boxes out need only
    // descend where one of them is currentLayoutPass().
    uint32_t changedPass = 0;
    uint32_t clearedPass = 0;

    // Kept from pass to pass by a box an anchor holds; null for every other.
    std::shared_ptr<AnchorState> anchorState;

    // This node's style, projected into a flat array indexed by Prop, and the pass
    // that projected it. Valid only within that pass — a consumer may rewrite a
    // ComputedStyle between passes without marking anything dirty, so nothing here
    // is trusted once the pass ends. See style_cache.h, which owns all of this;
    // the storage lives on the node only because that is where the style does.
    // Mutable: reading a style is conceptually const, and filling the cache is how
    // a read is served.
    mutable std::unique_ptr<NodeStyleCache> styleCache;
    mutable uint32_t styleCachePass = 0;
    mutable uint32_t styleLivePass = 0;
    mutable uint8_t  styleLiveReads = 0;

    // Root node only: the document-global inputs that any node's lengths may
    // resolve against — the viewport (vw/vh/vmin/vmax) and the root font-size
    // (rem). A subtree that is otherwise untouched still has to re-layout when
    // either changes, and has no local signal to notice it, so layoutTree()
    // compares these on the root and dirties the whole tree when they move.
    float cachedViewportW    = std::numeric_limits<float>::quiet_NaN();
    float cachedViewportH    = std::numeric_limits<float>::quiet_NaN();
    float cachedRootFontSize = std::numeric_limits<float>::quiet_NaN();
};

// Text measurement callback — consumers provide this (e.g. via Skia)
struct TextMetrics {
    virtual ~TextMetrics() = default;

    // Instrumentation: bumped by the consumer's implementation on every
    // measurement it serves. Layout never reads or resets it; the consumer does,
    // around a pass it wants to attribute. Shaping text is the most expensive
    // thing layout asks anyone to do, so this is the number that explains a pass
    // whose cost the node counts alone do not.
    uint64_t measureCalls = 0;

    // The OpenType features in effect for the width and caret queries that
    // follow: font-variant-numeric + font-feature-settings in the canonical
    // form of css::resolveFontFeatures ("tnum=1,zero=1"), empty for none.
    //
    // Context rather than a parameter of every query, because it is constant
    // over everything layout measures for one box's text and the queries'
    // signatures are what every consumer (and every test double) implements.
    // Layout sets it with FontFeatureScope around measuring a box's text, from
    // fontFeaturesOf(box); a consumer that shapes with features reads it, and
    // one that does not can ignore it. A tabular run has to measure tabular,
    // or text aligned by its measured width drifts from the glyphs painted.
    // The view must stay valid while it is set (fontFeaturesOf's views are
    // interned for the life of the process). Vertical metrics never depend on
    // it.
    std::string_view fontFeatures;

    virtual float measureWidth(std::string_view text,
                                std::string_view fontFamily,
                                float fontSize,
                                std::string_view fontWeight) = 0;
    virtual float lineHeight(std::string_view fontFamily,
                              float fontSize,
                              std::string_view fontWeight) = 0;
    // Distance from the top of the font's natural line box (ascent+descent
    // (+leading)) to the alphabetic baseline. Used for CSS2 §10.8 baseline
    // alignment of line-box contents. The default approximates the ascent as
    // 80% of the natural line height — close to the ascent share of common
    // UI fonts — so consumers that only implement the two pure virtuals keep
    // working; override to supply exact metrics from the font backend.
    virtual float ascent(std::string_view fontFamily,
                         float fontSize,
                         std::string_view fontWeight) {
        return 0.8f * lineHeight(fontFamily, fontSize, fontWeight);
    }
    // x-height of the font (height of a lowercase 'x' above the baseline).
    // vertical-align: middle centers a box on baseline + xHeight/2 (CSS2
    // §10.8). The default approximates 1ex = 0.5em — the CSS fallback
    // ratio — so consumers that only implement the pure virtuals keep
    // working; override to supply the real metric from the font backend.
    virtual float xHeight(std::string_view fontFamily,
                          float fontSize,
                          std::string_view fontWeight) {
        (void)fontFamily; (void)fontWeight;
        return 0.5f * fontSize;
    }
    // Height of a capital above the baseline: what `initial-letter` sizes by.
    virtual float capHeight(std::string_view, float fontSize, std::string_view) {
        return 0.7f * fontSize;
    }
    // Natural height of a text run's rect: round(ascent) + round(descent),
    // WITHOUT the font's line gap. Chromium reports inline/text-run rects
    // at this height (17 for 16px Arial) while line-height:normal — what
    // lineHeight() returns — additionally includes round(lineGap) (18).
    // The default returns lineHeight() so existing TextMetrics
    // implementations keep their current behavior; override to supply the
    // exact metric from the font backend.
    virtual float naturalHeight(std::string_view fontFamily,
                                float fontSize,
                                std::string_view fontWeight) {
        return lineHeight(fontFamily, fontSize, fontWeight);
    }
    // The face as MathML layout asks about it: glyphs, and the OpenType MATH
    // table. Null leaves MathML to widths and the specification's fallbacks.
    virtual std::shared_ptr<const math::MathFont> mathFont(std::string_view, float, std::string_view) {
        return nullptr;
    }

    // -----------------------------------------------------------------------
    // Caret geometry.
    //
    // Everything above answers "how wide is this text". Caret and selection
    // need the inverse and the interior: where inside a run does byte N sit,
    // which byte does x name, and which bytes are welded together into one
    // indivisible unit.
    //
    // Width-only measurement cannot answer those correctly. It forces the
    // caller to assume width(text[0..N)) is the caret x at N, which is a
    // prefix sum of per-character advances — true for no font that kerns, and
    // false by construction wherever two characters ligate into one glyph or a
    // letter's form depends on its neighbour. A consumer with a real shaper
    // knows the answer exactly and should say so; the defaults below reproduce
    // the historical prefix-measurement behaviour so a consumer that
    // implements only the pure virtuals keeps working unchanged.
    // -----------------------------------------------------------------------

    // One caret position: an x offset from the run origin plus which side of
    // the character it names.
    struct CaretX {
        float x = 0.0f;
        bool  isLeadingEdge = true;
    };

    // One byte offset, up to two visual positions. A single logical offset has
    // two x positions where the text changes direction — the trailing edge of
    // the run before it and the leading edge of the run after. Nothing fills
    // `secondary` yet; callers must already handle it being filled, so that
    // adding bidi changes this function's implementations and not its callers.
    struct CaretXPair {
        CaretX primary;
        CaretX secondary;
        bool   hasSecondary = false;
    };

    // The byte extent of one indivisible unit of text. A caret may sit at
    // either end but never inside, which is what keeps arrow keys from landing
    // in the middle of a ligature or an Indic syllable.
    struct ClusterSpan {
        int byteStart = 0;
        int byteEnd   = 0;
    };

    // True when this consumer answers the three queries below from a shaper's
    // cluster map rather than from the prefix-measurement defaults. Layout
    // uses it only for diagnostics; correctness must not depend on it.
    virtual bool clusterAware() const { return false; }

    // x of a caret sitting at `byteOffset` bytes into `text`. Offsets inside a
    // cluster resolve to that cluster's leading edge.
    virtual CaretXPair caretXAtOffset(std::string_view text, int byteOffset,
                                      std::string_view fontFamily,
                                      float fontSize,
                                      std::string_view fontWeight) {
        const int n = static_cast<int>(text.size());
        int off = byteOffset < 0 ? 0 : (byteOffset > n ? n : byteOffset);
        off = snapUtf8Back(text, off);
        CaretXPair out;
        out.primary.x = off == 0 ? 0.0f
            : measureWidth(text.substr(0, static_cast<size_t>(off)),
                           fontFamily, fontSize, fontWeight);
        out.primary.isLeadingEdge = (off < n);
        return out;
    }

    // Byte offset nearest to `x` within `text`, snapped to a cluster boundary.
    virtual int offsetAtCaretX(std::string_view text, float x,
                               std::string_view fontFamily,
                               float fontSize,
                               std::string_view fontWeight) {
        const int n = static_cast<int>(text.size());
        if (n == 0 || x <= 0.0f) return 0;
        // Candidate caret sites are the UTF-8 character boundaries; prefix
        // widths over them are monotonic, so binary-search rather than
        // measuring every one.
        std::vector<int> bounds;
        bounds.reserve(static_cast<size_t>(n) + 1);
        for (int i = 0; i <= n; ++i) {
            if (i == n || isUtf8Lead(text, i)) bounds.push_back(i);
        }
        auto widthAt = [&](int bi) {
            const int b = bounds[static_cast<size_t>(bi)];
            return b == 0 ? 0.0f
                 : measureWidth(text.substr(0, static_cast<size_t>(b)),
                                fontFamily, fontSize, fontWeight);
        };
        int lo = 0, hi = static_cast<int>(bounds.size()) - 1;
        if (x >= widthAt(hi)) return bounds[static_cast<size_t>(hi)];
        while (hi - lo > 1) {
            const int mid = (lo + hi) / 2;
            if (widthAt(mid) <= x) lo = mid; else hi = mid;
        }
        const float wl = widthAt(lo);
        const float wh = widthAt(hi);
        return (x - wl <= wh - x) ? bounds[static_cast<size_t>(lo)]
                                  : bounds[static_cast<size_t>(hi)];
    }

    // One horizontal band of a selection: an x offset from the run origin and
    // a width.
    struct SelBox {
        float x = 0.0f;
        float width = 0.0f;
        // Direction of the run this band came from. Two touching bands are
        // still two bands when they differ: a selection spanning left-to-right
        // into right-to-left text is reported as one rect per direction run,
        // even though they meet at a shared edge.
        bool  rtl = false;
    };

    // The visual extent(s) of the bytes in [startByte, endByte).
    //
    // A logical range is ONE band only while the text runs in one direction.
    // Cross a direction boundary and it becomes several disjoint bands, which
    // is why this returns a list: "abc <hebrew> def" selected over just the
    // Hebrew is one band, but selected from the middle of "abc" to the middle
    // of the Hebrew is two, and no pair of caret positions describes that.
    //
    // Deriving the band from the caret x at each endpoint — the obvious thing,
    // and what callers did before this existed — is wrong in exactly the case
    // that matters: for a wholly right-to-left range both endpoints resolve to
    // the same leading edge and the band collapses to zero width.
    //
    // The default keeps that single-band behaviour for consumers with no
    // shaper, where text is unidirectional and the two agree.
    virtual std::vector<SelBox> selectionBoxes(std::string_view text,
                                               int startByte, int endByte,
                                               std::string_view fontFamily,
                                               float fontSize,
                                               std::string_view fontWeight) {
        std::vector<SelBox> out;
        if (endByte <= startByte) return out;
        const float x1 = caretXAtOffset(text, startByte, fontFamily, fontSize,
                                        fontWeight).primary.x;
        const float x2 = caretXAtOffset(text, endByte, fontFamily, fontSize,
                                        fontWeight).primary.x;
        out.push_back({std::min(x1, x2), std::abs(x2 - x1)});
        return out;
    }

    // How much horizontal advance the bytes in [startByte, endByte) contribute
    // when `text` is shaped as one string.
    //
    // This is NOT the distance between the two endpoints' caret positions. In
    // right-to-left text the caret x decreases with byte offset, and at a
    // direction boundary both endpoints can resolve to the same edge — so the
    // difference is negative, zero, or (worse) plausible but wrong. Summing the
    // advances of the clusters the range covers has none of those problems: it
    // is a length, not a position, so direction never enters, and the parts sum
    // to the whole by construction.
    //
    // Line breaking wants exactly this: the width a word costs *with* its
    // neighbours' kerning, which measuring the word alone cannot give.
    //
    // The default falls back to prefix measurement, which reproduces the
    // isolated-word sum for consumers with no shaper.
    virtual float advanceBetween(std::string_view text,
                                 int startByte, int endByte,
                                 std::string_view fontFamily,
                                 float fontSize,
                                 std::string_view fontWeight) {
        if (endByte <= startByte) return 0.0f;
        return measureWidth(text.substr(static_cast<size_t>(startByte),
                                        static_cast<size_t>(endByte - startByte)),
                            fontFamily, fontSize, fontWeight);
    }

    // The indivisible unit containing `byteOffset`. Without a shaper the best
    // available answer is the UTF-8 character, which is what caret movement
    // stepped over before clusters existed.
    virtual ClusterSpan clusterRangeAt(std::string_view text, int byteOffset,
                                       std::string_view fontFamily,
                                       float fontSize,
                                       std::string_view fontWeight) {
        (void)fontFamily; (void)fontSize; (void)fontWeight;
        const int n = static_cast<int>(text.size());
        if (byteOffset < 0) byteOffset = 0;
        if (byteOffset >= n) return {n, n};
        const int s = snapUtf8Back(text, byteOffset);
        int e = s + 1;
        while (e < n && !isUtf8Lead(text, e)) ++e;
        return {s, e};
    }

    // -----------------------------------------------------------------------
    // Bidi (UAX #9).
    //
    // Layout has to reorder a line's runs into visual order, and to do that it
    // needs each run's resolved embedding level. Resolving levels needs the
    // Unicode bidi character classes, which layout has no business carrying —
    // so the consumer with a Unicode implementation answers, and layout does
    // the reordering.
    //
    // The split is deliberate: level resolution needs a Unicode database,
    // reordering does not. Rule L2 is a dozen lines of reversal, so it has a
    // real implementation here rather than a stub, and a consumer that
    // implements nothing at all still reorders `direction: rtl` boxes exactly
    // as it did before bidi existed.
    // -----------------------------------------------------------------------

    // True when bidiLevels() below answers from a real Unicode implementation.
    // Layout uses it to skip building the line's text when the answer would be
    // uniform anyway.
    virtual bool bidiAware() const { return false; }

    // Resolved embedding level of every BYTE of `text` (each byte of a
    // multi-byte character carries its character's level, so a byte offset can
    // be looked up directly). The default puts everything at the base level —
    // which is what an engine with no bidi implementation displays.
    virtual void bidiLevels(std::string_view text, bool rtlBase,
                            std::vector<uint8_t>& out) {
        out.assign(text.size(), rtlBase ? 1 : 0);
    }

    // Rule L2: from the highest level down to the lowest odd level, reverse
    // every maximal run at that level or above. `levels` are a line's items in
    // logical order; the result maps visual slot -> logical index.
    static std::vector<int> reorderVisual(const std::vector<uint8_t>& levels) {
        std::vector<int> order(levels.size());
        for (size_t i = 0; i < levels.size(); ++i) order[i] = static_cast<int>(i);
        if (levels.empty()) return order;

        std::vector<uint8_t> lv = levels;
        int maxLevel = 0;
        int minOdd = 0xFF;
        for (uint8_t l : lv) {
            if (l > maxLevel) maxLevel = l;
            if ((l & 1) && l < minOdd) minOdd = l;
        }
        if (minOdd == 0xFF) return order;   // nothing right-to-left

        for (int L = maxLevel; L >= minOdd; --L) {
            size_t j = 0;
            while (j < lv.size()) {
                if (lv[j] >= L) {
                    size_t k = j;
                    while (k < lv.size() && lv[k] >= L) ++k;
                    std::reverse(order.begin() + static_cast<long>(j),
                                 order.begin() + static_cast<long>(k));
                    std::reverse(lv.begin() + static_cast<long>(j),
                                 lv.begin() + static_cast<long>(k));
                    j = k;
                } else {
                    ++j;
                }
            }
        }
        return order;
    }

protected:
    static bool isUtf8Lead(std::string_view s, int i) {
        if (i < 0 || i >= static_cast<int>(s.size())) return true;
        return (static_cast<unsigned char>(s[static_cast<size_t>(i)]) & 0xC0) != 0x80;
    }
    static int snapUtf8Back(std::string_view s, int i) {
        while (i > 0 && !isUtf8Lead(s, i)) --i;
        return i;
    }
};

// Sets TextMetrics::fontFeatures for its lifetime and restores what was there,
// so a nested box's text measures with its own features and its parent's
// measurements after it see the parent's again.
class FontFeatureScope {
public:
    FontFeatureScope(TextMetrics& m, std::string_view features)
        : m_(m), prev_(m.fontFeatures) { m_.fontFeatures = features; }
    ~FontFeatureScope() { m_.fontFeatures = prev_; }
    FontFeatureScope(const FontFeatureScope&) = delete;
    FontFeatureScope& operator=(const FontFeatureScope&) = delete;
private:
    TextMetrics& m_;
    std::string_view prev_;
};

// The resolved OpenType features of a box's text (font-variant-numeric,
// font-feature-settings and font-kerning, css::internFontFeatures): empty for none, and the
// view lives for the process.
std::string_view fontFeaturesOf(const LayoutNode* node);

// Viewport dimensions for layout
struct Viewport {
    float width = 0;
    float height = 0;
};

// Perform layout on a tree, computing LayoutBox for every node.
// viewportWidth is the available width for the root element.
//
// Layout is incremental: only nodes marked dirty (see markDirty /
// markSubtreeDirty), nodes whose available space changed, and their ancestors
// are recomputed — every other subtree keeps the geometry it already has. A
// caller that marks nothing therefore gets no work done, so a consumer must
// mark what it changed, or markSubtreeDirty(root) for an unconditional pass.
void layoutTree(LayoutNode* root, float viewportWidth, TextMetrics& metrics);

// Layout with explicit viewport dimensions for proper vw/vh resolution.
void layoutTree(LayoutNode* root, const Viewport& viewport, TextMetrics& metrics);

// Apply overflow clipping to a laid-out tree.
// Children of nodes with overflow:hidden/scroll/auto are clipped to the parent's
// content+padding box. Call after layoutTree().
void applyOverflowClipping(LayoutNode* root);

// Hit test: find the deepest LayoutNode at a given point.
// Returns null if the point is outside the root's box.
//
// The point is in document space: the viewport's own scroll offset
// (viewportScrollX/Y, the root scroller's) is already added in. A fixed box
// whose containing block is the viewport does not move with that scroll, nor
// with any scrolling ancestor, so it is tested where it paints: its
// ancestors' content origins summed, plus the viewport scroll.
//
// With `accept`, the topmost box there it says yes to, whatever pointer-events
// says: what is seen at the point, rather than what the pointer is over.
using HitFilter = std::function<bool(const LayoutNode*)>;
LayoutNode* hitTest(LayoutNode* root, float x, float y,
                    float viewportScrollX = 0.0f, float viewportScrollY = 0.0f, const HitFilter& accept = {});

// Hit test one subtree on its own, as if nothing else were painted: `node` is
// placed where layout put it (its ancestors' content origins summed, with no
// ancestor scroll offset, transform or overflow clip applied). This is the
// query for a box that paints outside its ancestors' stacking and clipping —
// the top layer (a modal dialog, fullscreen, a popover). Null when the point
// misses the subtree.
LayoutNode* hitTestSubtree(LayoutNode* node, float x, float y);

// Get children for layout, flattening any 'display: contents' nodes into the parent's sequence.
std::vector<LayoutNode*> getLayoutChildren(LayoutNode* node);

// A `display: none` element generates no boxes, and neither does anything
// inside it. Layout skips the subtree, so every descendant's box would keep
// what the last visible layout gave it (a button inside a panel that was just
// hidden still reporting its old rect); this empties the node's box and the
// boxes below it. Subtrees already cleared are not walked again, so a hidden
// panel costs one visit per pass, not one per descendant.
void clearHiddenBox(LayoutNode* node);

// Mark a node as needing re-layout, and every ancestor up to the root with it
// (a changed child can resize its parent, which can resize *its* parent, so the
// whole chain has to be recomputed for the change to reach the page).
void markDirty(LayoutNode* node);

// Mark a node and everything below it as needing re-layout — the unconditional
// pass. Consumers use this when a change is not attributable to individual
// nodes: a fresh layout tree, a new stylesheet, a resize of something the
// layout tree can't see.
void markSubtreeDirty(LayoutNode* node);

// Where a node is hit moved while its box did not (a transform): the next pass
// derives its hit bounds, and its ancestors', again.
void markHitBoundsDirty(LayoutNode* node);

// Monotonic counter, bumped once per layoutTree() call. See LayoutNode::lastLayoutPass.
uint32_t currentLayoutPass();

// Deprecated: layoutTree() is itself incremental now. Kept as an alias.
void layoutTreeIncremental(LayoutNode* root, float viewportWidth, TextMetrics& metrics);

// Style invalidation: given a set of changed property names,
// determine if a node needs re-layout or just re-paint.
// Returns true if any layout-affecting property changed.
bool needsRelayout(std::initializer_list<std::string_view> changedProperties);

} // namespace htmlayout::layout
