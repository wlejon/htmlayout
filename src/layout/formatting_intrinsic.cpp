#include "layout/formatting_context.h"
#include "layout/block.h"
#include "layout/containment.h"
#include "layout/flex_items.h"
#include "layout/flow_axes.h"
#include "layout/line_edges.h"
#include "layout/text.h"
#include "layout/math/math_layout.h"
#include "layout/text_breaks.h"
#include "layout/text_parts.h"
#include "layout/table.h"
#include "layout/grid.h"
#include "layout/replaced_size.h"
#include "layout/ruby.h"
#include "layout/style_util.h"
#include "layout/style_cache.h"
#include <algorithm>
#include <cctype>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace htmlayout::layout {

using layout::styleVal;

// The first comma from `at` on that no parenthesis holds.
static size_t topLevelComma(const std::string& v, size_t at) {
    int depth = 0;
    for (; at < v.size(); ++at) {
        if (v[at] == '(') ++depth;
        else if (v[at] == ')') --depth;
        else if (v[at] == ',' && depth == 0) return at;
    }
    return std::string::npos;
}

bool isIntrinsicSizingKeyword(const std::string& value) {
    return value == "min-content" || value == "max-content" || value == "fit-content" || isStretchKeyword(value) ||
           isCalcSize(value);
}

bool isStretchKeyword(const std::string& value) { return value == "stretch" || value == "-webkit-fill-available"; }

bool isCalcSize(const std::string& value) { return value.starts_with("calc-size("); }

float resolveCalcSize(const std::string& value, float content, float edges, bool borderBox, float reference,
                      float fontSize) {
    const size_t open = value.find('('), comma = topLevelComma(value, open + 1);
    if (comma == std::string::npos || value.back() != ')') return content;
    const std::string size = std::to_string(borderBox ? content + edges : content) + "px";
    const auto word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '-' || c == '_'; };
    std::string sum = "calc(";
    for (size_t i = comma + 1; i < value.size();) {
        const bool starts = value.compare(i, 4, "size") == 0 && !word(value[i - 1]) &&
                            (i + 4 >= value.size() || !word(value[i + 4]));
        if (starts) sum += size;
        else sum += value[i];
        i += starts ? 4 : 1;
    }
    const float out = resolveLength(sum, reference, fontSize);
    return std::max(0.0f, borderBox ? out - edges : out);
}

void applyCalcSizeHeight(LayoutNode* node, float fontSize) {
    const std::string& value = styleVal(node, Prop::Height);
    if (!isCalcSize(value)) return;
    LayoutBox& b = node->box;
    b.contentRect.height = resolveCalcSize(value, b.contentRect.height,
                                           b.padding.top + b.padding.bottom + b.border.top + b.border.bottom,
                                           styleVal(node, Prop::BoxSizing) == "border-box",
                                           std::max(0.0f, node->availableHeight), fontSize);
}

void applyCalcSizeLimits(LayoutNode* node, float content, float fontSize) {
    LayoutBox& b = node->box;
    for (Prop p : {Prop::MaxHeight, Prop::MinHeight}) {   // min-height wins
        const std::string& value = styleVal(node, p);
        if (!isCalcSize(value)) continue;
        const float limit = resolveCalcSize(value, content,
                                            b.padding.top + b.padding.bottom + b.border.top + b.border.bottom,
                                            styleVal(node, Prop::BoxSizing) == "border-box",
                                            std::max(0.0f, node->availableHeight), fontSize);
        b.contentRect.height = p == Prop::MaxHeight ? std::min(b.contentRect.height, limit)
                                                    : std::max(b.contentRect.height, limit);
    }
}

// The uncached walks. Callers go through the caching wrappers below — the
// recursive per-child calls inside these bodies do too, so a cold pass fills
// the cache bottom-up and later passes only descend into invalidated subtrees.
static float computeMinContentWidthImpl(LayoutNode* node, TextMetrics& metrics);
static float computeMaxContentWidthImpl(LayoutNode* node, TextMetrics& metrics);

/**
 * Does this white-space value forbid a soft wrap inside a text run?
 *
 * CSS Sizing 3 §5.1: the min-content size of a string is the width of its
 * widest word ONLY where line breaking is allowed. Under `nowrap` and `pre`
 * there is no break opportunity at a space, so min-content equals max-content.
 * `pre-wrap` and `pre-line` preserve or collapse whitespace differently but
 * both still wrap, so they keep the widest-word rule.
 */
static bool whiteSpaceForbidsWrap(const std::string& ws) {
    return ws == "nowrap" || ws == "pre";
}

/**
 * Width of one unbreakable text run, measured as a single piece — the same
 * measurement the max-content path makes for nowrap/pre, factored out so the
 * two cannot drift.
 *
 * @param collapse  fold runs of whitespace to one space and trim the tail
 *                  (true for `nowrap`, false for `pre`, which keeps them)
 */
static float measureUnbreakableRun(std::string_view text, bool collapse,
                                   const std::string& fontFamily, float fontSize,
                                   const std::string& fontWeight,
                                   float letterSpacing, float wordSpacing,
                                   const std::string& textTransform,
                                   TextMetrics& metrics,
                                   const TransformContext& context = {}) {
    std::string piece;
    if (collapse) {
        bool lastSpace = false;
        for (char c : text) {
            if (std::isspace(static_cast<unsigned char>(c))) {
                if (!lastSpace && !piece.empty()) { piece += ' '; lastSpace = true; }
            } else {
                piece += c; lastSpace = false;
            }
        }
        if (!piece.empty() && piece.back() == ' ') piece.pop_back();
    } else {
        piece.assign(text);
    }
    piece = applyTextTransform(piece, textTransform, context);
    float w = metrics.measureWidth(piece, fontFamily, fontSize, fontWeight);
    // One advance per code point, the trailing one included — what
    // breakTextIntoRuns gives the laid-out run.
    if (letterSpacing != 0 && !piece.empty())
        w += letterSpacing * static_cast<float>(letterSpacingSlots(piece));
    if (wordSpacing != 0)
        w += wordSpacing * static_cast<float>(wordSpacingSlots(piece));
    return w;
}

static bool isBr(const LayoutNode* n) { return n->tagName() == "br" || n->tagName() == "BR"; }

// Does this box's content break only where a <br> or a kept newline says so:
// `white-space: nowrap` or `pre` text and plain inline boxes of it? Then its
// min-content width is its widest line, not its widest piece: there is no break
// between `<span>name</span><span>kind</span>` in a nowrap cell any more than
// inside either of them.
static bool hasUnbreakableLines(LayoutNode* node) {
    if (!whiteSpaceForbidsWrap(styleVal(node, Prop::WhiteSpace))) return false;
    const std::string& d = styleVal(node, Prop::Display);
    if (d == "flex" || d == "inline-flex" || d == "grid" || d == "inline-grid") return false;
    for (auto* child : getLayoutChildren(node)) {
        if (child->isTextNode()) continue;
        if (styleVal(child, Prop::Display) == "none") continue;
        const std::string& pos = styleVal(child, Prop::Position);
        if (pos == "absolute" || pos == "fixed") continue;
        const std::string& fl = styleVal(child, Prop::Float);
        if (fl == "left" || fl == "right") return false;
        if (styleVal(child, Prop::Display) != "inline") return false;
        if (isBr(child)) continue;
        float iw = 0, ih = 0;
        if (child->intrinsicSize(iw, ih, 0.0f)) return false;
        if (!hasUnbreakableLines(child)) return false;
    }
    return true;
}

// Does the first (or last) text this inline subtree contributes begin (or end)
// with collapsible white space?
//
// It matters because an inline box's intrinsic width is measured with its own
// edge white space trimmed — the measurement cannot know whether that space
// will survive — so `<span>AAA</span><span> BBB</span>` measures as two boxes
// of "AAA" and "BBB" and loses the space between them, while layout keeps it
// and needs a space more room than the measurement asked for. Under a parent
// that is wider than its content nobody notices; a flex item is sized *to* its
// max-content width, so it came out one space too narrow and wrapped its own
// second half onto a second line.
//
// nullopt means this subtree contributes no text at that edge, so the walk
// should keep looking at the next sibling.
static std::optional<bool> subtreeEdgeSpace(LayoutNode* node, bool leading) {
    if (!node) return std::nullopt;
    if (node->isTextNode()) {
        std::string_view text = node->textContent();
        if (text.empty()) return std::nullopt;
        char edge = leading ? text.front() : text.back();
        return std::isspace(static_cast<unsigned char>(edge)) != 0;
    }
    const std::string& display = styleVal(node, Prop::Display);
    if (display == "none") return std::nullopt;
    const std::string& pos = styleVal(node, Prop::Position);
    if (pos == "absolute" || pos == "fixed") return std::nullopt;
    // Only a non-replaced inline box shares an inline formatting context with
    // what surrounds it. An atomic inline (inline-block and friends) or a
    // block-level child is a wall white space does not collapse across, so its
    // edge is a hard edge whatever its text says.
    if (!(display.empty() || display == "inline" || display == "contents"))
        return false;
    const std::string& ws = styleVal(node, Prop::WhiteSpace);
    if (!(ws.empty() || ws == "normal" || ws == "nowrap" || ws == "pre-line"))
        return false;                       // pre/pre-wrap: the space is kept, not collapsed

    auto children = getLayoutChildren(node);
    for (size_t i = 0; i < children.size(); ++i) {
        LayoutNode* child = children[leading ? i : children.size() - 1 - i];
        auto answer = subtreeEdgeSpace(child, leading);
        if (answer.has_value()) return answer;
    }
    return std::nullopt;
}

// The width a box with a ratio takes from a height that is a length, which
// stands for its content's on both measures (CSS Sizing 4 §5.1); negative for
// any other. Percentages count as auto: these widths outlive the height they
// would be of.
static float widthThroughRatio(LayoutNode* node) {
    const std::string& set = styleVal(node, Prop::AspectRatio);
    if (set.empty() || set == "auto") return -1.0f;
    float fs = resolveLength(styleVal(node, Prop::FontSize), 16.0f, 16.0f);
    if (fs <= 0.0f) fs = 16.0f;
    const Edges p = resolveEdges(node, kPaddingProps, 0.0f, fs), b = resolveBorders(node, 0.0f, fs);
    return ratioContentWidth(node, p.left + p.right + b.left + b.right, p.top + p.bottom + b.top + b.bottom,
                             /*percentages=*/false, fs);
}

float computeMinContentWidth(LayoutNode* node, TextMetrics& metrics) {
    if (!node) return 0.0f;
    if (crossesFlow(node)) return crossContentWidth(node, metrics);
    if (node->cachedMinContentW >= 0.0f) return node->cachedMinContentW;
    float w = containedWidth(node);
    if (w < 0.0f) {
        w = computeMinContentWidthImpl(node, metrics);
        if (partStylesInUse()) w += partIntrinsicExtra(node, w, /*wholeText=*/false, metrics);
    }
    if (const float r = widthThroughRatio(node); r >= 0.0f)
        w = hasAutomaticMinimum(node, Prop::MinWidth) ? std::max(w, r) : r;
    node->cachedMinContentW = w;
    return w;
}

float computeMaxContentWidth(LayoutNode* node, TextMetrics& metrics) {
    if (!node) return 0.0f;
    if (crossesFlow(node)) return crossContentWidth(node, metrics);
    if (node->cachedMaxContentW >= 0.0f) return node->cachedMaxContentW;
    float w = containedWidth(node);
    if (w < 0.0f) {
        w = computeMaxContentWidthImpl(node, metrics);
        if (partStylesInUse()) w += partIntrinsicExtra(node, w, /*wholeText=*/true, metrics);
        if (w > 0.0f) w += spacesInMaxContent(node, metrics);
    }
    if (widthThroughRatio(node) >= 0.0f) w = computeMinContentWidth(node, metrics);
    // A flex-basis holds an item's share of the most, not of a wrapping row's least.
    if (const std::string& wrap = styleVal(node, Prop::FlexWrap);
        wrap != "nowrap" && !wrap.empty() && styleVal(node, Prop::Display).ends_with("flex"))
        w = std::max(w, computeMinContentWidth(node, metrics));
    node->cachedMaxContentW = w;
    return w;
}

float intrinsicKeywordWidth(LayoutNode* node, const std::string& keyword,
                            float available, TextMetrics& metrics) {
    if (isCalcSize(keyword)) {
        // calc-size(<basis>, <sum of `size`>): the basis first.
        std::string basis = keyword.substr(10, topLevelComma(keyword, 10) - 10);
        while (!basis.empty() && basis.back() == ' ') basis.pop_back();
        basis.erase(0, std::min(basis.find_first_not_of(' '), basis.size()));
        float fs = resolveLength(styleVal(node, Prop::FontSize), 16.0f, 16.0f);
        const bool fills = basis == "auto" || basis == "stretch" || basis == "any";
        const float size = fills ? std::max(0.0f, available)
            : isIntrinsicSizingKeyword(basis) ? intrinsicKeywordWidth(node, basis, available, metrics)
                                              : resolveLength(basis, available, fs);
        const LayoutBox& b = node->box;
        return resolveCalcSize(keyword, size, b.padding.left + b.padding.right + b.border.left + b.border.right,
                               styleVal(node, Prop::BoxSizing) == "border-box", available, fs);
    }
    if (isStretchKeyword(keyword)) return std::max(0.0f, available);
    if (keyword == "min-content") return computeMinContentWidth(node, metrics);
    const float maxC = computeMaxContentWidth(node, metrics);
    if (keyword == "max-content") return maxC;
    return std::min(maxC, std::max(computeMinContentWidth(node, metrics),
                                   std::max(0.0f, available)));
}

void shareInlineMargins(LayoutNode* node, float availableWidth) {
    const std::string& display = styleVal(node, Prop::Display);
    if (styleVal(node, Prop::Float) != "none" || display.starts_with("inline-")) return;
    // Those of an item are its container's to share.
    if (node->overrideContentWidth >= 0.0f) return;
    LayoutBox& box = node->box;
    const float used = box.contentRect.width + box.padding.left + box.padding.right + box.border.left + box.border.right;
    const bool left = styleVal(node, Prop::MarginLeft) == "auto", right = styleVal(node, Prop::MarginRight) == "auto";
    if (left || right) {
        const float room = availableWidth - used;
        if (left && right) box.margin.left = box.margin.right = std::max(0.0f, room / 2.0f);
        else if (left) box.margin.left = std::max(0.0f, room - box.margin.right);
        else box.margin.right = std::max(0.0f, room - box.margin.left);
        return;
    }
    // Over-constrained: width and both margins are given and do not fill the
    // containing block. The margin at the end takes the slack, margin-left where
    // the containing block (not the box itself) is rtl; to the right it moves
    // nothing. A box wider than its container keeps its place.
    const std::string& position = styleVal(node, Prop::Position);
    if (!node->parent() || styleVal(node->parent(), Prop::Direction) != "rtl" ||
        styleVal(node, Prop::Width) == "auto" || position == "absolute" || position == "fixed" ||
        !(display == "block" || display == "flow-root" || display == "list-item" || display == "flex" || display == "grid"))
        return;
    box.margin.left += std::max(0.0f, availableWidth - used - box.margin.left - box.margin.right);
}

float holdWidth(LayoutNode* node, float width, float available, float fontSize, TextMetrics& metrics) {
    const LayoutBox& b = node->box;
    const float edges = b.padding.left + b.padding.right + b.border.left + b.border.right;
    const auto limit = [&](Prop p) {
        const std::string& v = styleVal(node, p);
        if (v.empty() || v == "auto" || v == "none") return -1.0f;
        if (isIntrinsicSizingKeyword(v))
            return intrinsicKeywordWidth(node, v, available - b.margin.left - b.margin.right - edges, metrics);
        const float w = resolveLength(v, available, fontSize);
        return std::max(0.0f, styleVal(node, Prop::BoxSizing) == "border-box" ? w - edges : w);
    };
    if (const std::string& set = styleVal(node, Prop::Width); set.empty() || set == "auto")
        width = ratioHeldWidth(node, width, edges, b.padding.top + b.padding.bottom + b.border.top + b.border.bottom,
                               fontSize);
    if (const float hi = limit(Prop::MaxWidth); hi >= 0) width = std::min(width, hi);
    if (const float lo = limit(Prop::MinWidth); lo >= 0) width = std::max(width, lo);
    return width;
}

// What an in-flow child adds to its container's intrinsic width (CSS Sizing 3
// §5.2): its outer size at its min-content or max-content width, or at the
// width it sets, held by its min-width and max-width.
static float widthContribution(LayoutNode* child, float parentFontSize, bool maxContent, TextMetrics& metrics) {
    float fs = resolveLength(styleVal(child, Prop::FontSize), parentFontSize, parentFontSize);
    if (fs <= 0) fs = parentFontSize;
    const float padding = resolveLength(styleVal(child, Prop::PaddingLeft), 0, fs) +
                          resolveLength(styleVal(child, Prop::PaddingRight), 0, fs);
    const Edges border = resolveBorders(child, 0, fs);
    float edges = padding + border.left + border.right;
    const std::string& display = styleVal(child, Prop::Display);
    // A collapsed table's border is within its content width (it is part of
    // computeTableIntrinsicWidths' result), not beside it.
    if ((display == "table" || display == "inline-table") && styleVal(child, Prop::BorderCollapse) == "collapse")
        edges = padding;
    const float margins = resolveLength(styleVal(child, Prop::MarginLeft), 0, fs) +
                          resolveLength(styleVal(child, Prop::MarginRight), 0, fs);
    const auto content = [&](bool max) {
        return max ? computeMaxContentWidth(child, metrics) : computeMinContentWidth(child, metrics);
    };

    // The width properties are not for inline boxes.
    float iw = 0, ih = 0;
    if (display == "inline" && !child->intrinsicSize(iw, ih, 0.0f)) return content(maxContent) + edges + margins;

    // The border box a property asks for; negative for auto, none, and a
    // percentage, which is of the very size being measured.
    const bool borderBox = styleVal(child, Prop::BoxSizing) == "border-box";
    const auto asked = [&](Prop p) {
        const std::string& v = styleVal(child, p);
        if (v == "min-content" || v == "max-content") return content(v == "max-content") + edges;
        if (v.empty() || v == "auto" || v == "none" || v.find('%') != std::string::npos || isIntrinsicSizingKeyword(v))
            return -1.0f;
        const float w = std::max(0.0f, resolveLength(v, 0, fs));
        return borderBox ? std::max(w, edges) : w + edges;
    };
    float size = asked(Prop::Width);
    if (size < 0) {
        const bool nothing = !maxContent && isCompressible(child, Prop::Width, Prop::MaxWidth);
        size = nothing ? 0.0f : content(maxContent);
        if (!nothing && preferredRatio(child)) {
            const Edges p = resolveEdges(child, kPaddingProps, 0.0f, fs);
            size = ratioHeldWidth(child, size, edges, p.top + p.bottom + border.top + border.bottom, fs, /*percentages=*/false);
        }
        size += edges;
    }
    if (const float hi = asked(Prop::MaxWidth); hi >= 0) size = std::min(size, hi);
    if (const float lo = asked(Prop::MinWidth); lo >= 0) size = std::max(size, lo);
    return size + margins;
}

// The outer width of an item that is stretched over a height its container
// sets as a length and that has its width through its ratio; negative for any
// other.
static float stretchedRatioWidth(const LayoutNode* container, const LayoutNode* item, float fontSize) {
    const std::string& height = styleVal(container, Prop::Height);
    if (height.empty() || height == "auto" || height.find('%') != std::string::npos || isIntrinsicSizingKeyword(height))
        return -1.0f;
    const std::string& width = styleVal(item, Prop::Width);
    if ((!width.empty() && width != "auto") || item->isTextNode() || item->hasIntrinsicRatio() ||
        !flexItemStretches(item, styleVal(container, Prop::AlignItems), /*isRow=*/true))
        return -1.0f;
    const PreferredRatio ratio = preferredRatio(item);
    if (!ratio) return -1.0f;
    float fs = resolveLength(styleVal(item, Prop::FontSize), fontSize, fontSize);
    if (fs <= 0) fs = fontSize;
    float room = resolveLength(height, 0.0f, fontSize);
    if (styleVal(container, Prop::BoxSizing) == "border-box") {
        const Edges p = resolveEdges(container, kPaddingProps, 0.0f, fontSize), b = resolveBorders(container, 0.0f, fontSize);
        room -= p.top + p.bottom + b.top + b.bottom;
    }
    const Edges p = resolveEdges(item, kPaddingProps, 0.0f, fs), b = resolveBorders(item, 0.0f, fs);
    const Edges m = resolveEdges(item, kMarginProps, 0.0f, fs);
    const float edgesH = p.left + p.right + b.left + b.right, edgesV = p.top + p.bottom + b.top + b.bottom;
    const float cross = clampFlexCross(item, std::max(0.0f, room - m.top - m.bottom - edgesV), /*isRow=*/true,
                                       std::max(0.0f, room), edgesV, fontSize);
    return ratio.width(cross, edgesH, edgesV) + edgesH + m.left + m.right;
}

// What an item adds to a row container's: a flex-basis is the most one that
// does not grow is (and still its contents' least), and the least of one that
// does not shrink. One stretched over a height the
// container sets has its width through its ratio.
static float flexContribution(LayoutNode* item, float parentFontSize, bool maxContent, TextMetrics& metrics) {
    float size = widthContribution(item, parentFontSize, maxContent, metrics);
    const LayoutNode* container = item->parent();
    const std::string& wrap = styleVal(container, Prop::FlexWrap);
    const bool oneLine = wrap.empty() || wrap == "nowrap";
    if (const float w = oneLine ? stretchedRatioWidth(container, item, parentFontSize) : -1.0f; w >= 0.0f)
        size = std::max(size, w);
    const std::string& basis = styleVal(item, Prop::FlexBasis);
    if (basis.empty() || basis == "auto" || basis == "content" || basis.find('%') != std::string::npos ||
        isIntrinsicSizingKeyword(basis))
        return size;
    float fs = resolveLength(styleVal(item, Prop::FontSize), parentFontSize, parentFontSize);
    if (fs <= 0) fs = parentFontSize;
    const Edges p = resolveEdges(item, kPaddingProps, 0.0f, fs), b = resolveBorders(item, 0.0f, fs);
    const float edges = p.left + p.right + b.left + b.right;
    const float margins = resolveLength(styleVal(item, Prop::MarginLeft), 0, fs) +
                          resolveLength(styleVal(item, Prop::MarginRight), 0, fs);
    const float set = std::max(0.0f, resolveLength(basis, 0.0f, fs));
    const float base = margins + (styleVal(item, Prop::BoxSizing) == "border-box" ? std::max(set, edges) : set + edges);
    if (!(resolveLength(styleVal(item, Prop::FlexGrow), 0, fs) > 0.0f)) {
        const float least = isScrollContainer(item) ? 0.0f : computeMinContentWidth(item, metrics) + edges + margins;
        size = std::min(size, std::max(base, least));
    }
    if (!(resolveLength(styleVal(item, Prop::FlexShrink), 0, fs) > 0.0f)) size = std::max(size, base);
    return size;
}

static float computeMinContentWidthImpl(LayoutNode* node, TextMetrics& metrics) {
    if (!node) return 0.0f;
    if (math::isMathRoot(node)) return math::mathContentWidth(node, metrics);

    // Replaced elements (<input>, <canvas>, <svg>, etc.) report their content
    // size via intrinsicSize() rather than having children to measure. Without
    // this, a childless <input type="button"> would report min-content 0 and
    // the flex algorithm would shrink it to padding-only width.
    //
    // But when the element has an explicit CSS width, that overrides the
    // intrinsic. Per CSS Sizing 3 §5.2.1, percentage widths contribute 0 to
    // a parent's min-content (they can't be resolved without a containing
    // block); a length contributes that length. Without this gate, a
    // <canvas width="N"> with CSS width:100% feeds N back as min-content,
    // which propagates up through ancestors and (in a flex context) makes
    // an ancestor wider than its container — and on the next frame, JS
    // resizes the canvas to the new larger rect, growing without bound.
    {
        float iw = 0, ih = 0;
        if (naturalSize(node, iw, ih, 0.0f)) {
            const std::string& wVal = styleVal(node, Prop::Width);
            if (wVal.find('%') != std::string::npos) return 0.0f;
            float fs = resolveLength(styleVal(node, Prop::FontSize), 16.0f, 16.0f);
            if (fs <= 0.0f) fs = 16.0f;
            if (wVal.empty() || wVal == "auto" || isIntrinsicSizingKeyword(wVal))
                return replacedAutoWidth(node, iw, fs);
            return resolveLength(wVal, 0.0f, fs);
        }
    }

    // Tables size by columns, not by the widest descendant: a table-row lays
    // its cells side by side, so the generic max-of-children walk below would
    // report the widest single cell instead of the column sum. Run the real
    // column algorithm (CSS2 §17.5.2.2) instead.
    {
        const std::string& d = styleVal(node, Prop::Display);
        if (d == "table" || d == "inline-table") {
            float minW = 0, maxW = 0;
            computeTableIntrinsicWidths(node, metrics, minW, maxW);
            return minW;
        }
        if (d == "grid" || d == "inline-grid") return gridIntrinsicWidth(node, metrics, false);
    }

    if (hasUnbreakableLines(node)) return computeMaxContentWidthImpl(node, metrics);

    float fontSize = resolveLength(styleVal(node, Prop::FontSize), 16.0f, 16.0f);
    if (fontSize <= 0.0f) fontSize = 16.0f;
    const std::string& fontFamily = styleVal(node, Prop::FontFamily);
    const std::string& fontWeight = styleVal(node, Prop::FontWeight);
    FontFeatureScope features(metrics, fontFeaturesOf(node));
    // letter-spacing inflates per-char width; the inline layout in text.cpp
    // adds it once per character, so intrinsic measurement must match or
    // parents grant too little width and force unwanted wraps.
    float letterSpacing = resolveLength(styleVal(node, Prop::LetterSpacing), 0, fontSize);

    float maxChildMin = 0.0f;
    float sumChildMin = 0.0f;
    int inflowCountMin = 0;
    const IntrinsicIndent indent = intrinsicIndentOf(node, fontSize);
    float lead = indent.first;   // of the line the next piece is on

    const std::string& displayMin = styleVal(node, Prop::Display);
    bool isFlexContainerMin = (displayMin == "flex" || displayMin == "inline-flex");
    const std::string& flexDirMin = styleVal(node, Prop::FlexDirection);
    const std::string& flexWrapMin = styleVal(node, Prop::FlexWrap);
    bool isHorizontalNowrapMin = isFlexContainerMin &&
        (flexDirMin.empty() || flexDirMin == "row" || flexDirMin == "row-reverse") &&
        (flexWrapMin.empty() || flexWrapMin == "nowrap");

    for (auto* child : getLayoutChildren(node)) {
        if (child->isTextNode()) {
            // Flex containers discard whitespace-only text nodes (CSS Flexbox §4)
            if (isFlexContainerMin) {
                bool ws = true;
                for (char c : child->textContent())
                    if (!std::isspace(static_cast<unsigned char>(c))) { ws = false; break; }
                if (ws) continue;
            }
            std::string_view text = child->textContent();

            // Where the containing element forbids wrapping, there is no
            // "widest word" to fall back to — the run is indivisible, so its
            // min-content size is its whole measured width. Without this a
            // `white-space: nowrap` box reports a min-content narrower than
            // the text it will actually paint, and anything sizing to
            // min-content (a shrink-to-fit table column, a flex item's
            // automatic minimum) comes out too small and the text spills.
            {
                const std::string& ws = styleVal(node, Prop::WhiteSpace);
                if (whiteSpaceForbidsWrap(ws)) {
                    float wordSpacing = resolveLength(
                        styleVal(node, Prop::WordSpacing), 0, fontSize);
                    const std::string& tt = styleVal(node, Prop::TextTransform);
                    float w;
                    if (ws == "pre") {
                        // `pre` still breaks at a newline, so the widest line wins.
                        w = 0.0f;
                        size_t start = 0;
                        for (size_t i = 0; i <= text.size(); i++) {
                            if (i == text.size() || text[i] == '\n') {
                                w = std::max(w, measureUnbreakableRun(
                                    text.substr(start, i - start), false, fontFamily,
                                    fontSize, fontWeight, letterSpacing, wordSpacing,
                                    tt, metrics, transformContextOf(child, tt)));
                                start = i + 1;
                            }
                        }
                    } else {
                        w = measureUnbreakableRun(text, true, fontFamily, fontSize,
                            fontWeight, letterSpacing, wordSpacing, tt, metrics, transformContextOf(child, tt));
                    }
                    if (w > 0) w += std::exchange(lead, indent.rest);
                    maxChildMin = std::max(maxChildMin, w);
                    sumChildMin += w;
                    ++inflowCountMin;
                    continue;
                }
            }

            // Min-content: each word on its own line, take the widest word
            std::string shown;
            if (const std::string& tt = styleVal(node, Prop::TextTransform); !tt.empty() && tt != "none") {
                shown = applyTextTransform(std::string(text), tt, {.lang = contentLanguage(child)});
                text = shown;
            }
            std::string word;
            float widestWord = 0.0f;
            // Unless a line may break inside it: then its widest piece.
            const bool mayBreak = !isFlexContainerMin &&
                (styleVal(child, Prop::Hyphens) == "auto" ||
                 std::any_of(text.begin(), text.end(), [](char ch) {
                     return static_cast<unsigned char>(ch) >= 0xC2 || ch == '-' || ch == '?' || ch == '|';
                 }));
            const BreakRules rules = mayBreak ? breakRulesOf(child) : BreakRules{};
            auto measureWord = [&](const std::string& s) {
                float w = metrics.measureWidth(s, fontFamily, fontSize, fontWeight);
                if (letterSpacing != 0) w += letterSpacing * static_cast<float>(letterSpacingSlots(s));
                return w;
            };
            for (size_t i = 0; i <= text.size(); i++) {
                char c = (i < text.size()) ? text[i] : ' ';
                if (std::isspace(static_cast<unsigned char>(c))) {
                    if (!word.empty()) {
                        // Letter-spacing on every slot incl. the trailing one,
                        // matching breakTextIntoRuns' measureWithSpacing (the
                        // width block.cpp gives each word item). A word measured
                        // narrower here than the item it becomes would let a box
                        // sized to min-content wrap its own widest word.
                        const float w = mayBreak ? widestPiece(child, word, rules, measureWord)
                                                 : measureWord(word);
                        widestWord = std::max(widestWord, w + std::exchange(lead, indent.rest));
                        word.clear();
                    }
                } else {
                    word += c;
                }
            }
            maxChildMin = std::max(maxChildMin, widestWord);
            sumChildMin += widestWord;
            ++inflowCountMin;
        } else {
            if (styleVal(child, Prop::Display) == "none") continue;
            // Out-of-flow children contribute nothing to intrinsic sizes.
            const std::string& cpos = styleVal(child, Prop::Position);
            if (cpos == "absolute" || cpos == "fixed") continue;
            const float childMin = (isHorizontalNowrapMin ? flexContribution : widthContribution)(child, fontSize, false, metrics) +
                                   std::exchange(lead, indent.rest);
            maxChildMin = std::max(maxChildMin, childMin);
            sumChildMin += childMin;
            ++inflowCountMin;
        }
    }
    // CSS Flexbox §9.9.1: a single-line (nowrap) row flex container's
    // min-content main size is the sum of its items' min-content contributions
    // plus inter-item column gaps.
    if (isHorizontalNowrapMin) {
        if (inflowCountMin > 1) {
            float gap = resolveLength(styleVal(node, Prop::ColumnGap), 0, fontSize);
            sumChildMin += gap * static_cast<float>(inflowCountMin - 1);
        }
        return sumChildMin;
    }
    return maxChildMin;
}

static float computeMaxContentWidthImpl(LayoutNode* node, TextMetrics& metrics) {
    if (!node) return 0.0f;
    node->maxContentFirstLineW = node->maxContentLastLineW = -1.0f;
    if (math::isMathRoot(node)) return math::mathContentWidth(node, metrics);

    // Replaced elements report their own content width via intrinsicSize().
    // See the same note in computeMinContentWidth above.
    {
        float iw = 0, ih = 0;
        if (naturalSize(node, iw, ih, 0.0f)) {
            const std::string& wVal = styleVal(node, Prop::Width);
            if (wVal.find('%') != std::string::npos) return 0.0f;
            float fs = resolveLength(styleVal(node, Prop::FontSize), 16.0f, 16.0f);
            if (fs <= 0.0f) fs = 16.0f;
            if (wVal.empty() || wVal == "auto" || isIntrinsicSizingKeyword(wVal))
                return replacedAutoWidth(node, iw, fs);
            return resolveLength(wVal, 0.0f, fs);
        }
    }

    // Tables size by columns — see the matching note in computeMinContentWidth.
    {
        const std::string& d = styleVal(node, Prop::Display);
        if (d == "table" || d == "inline-table") {
            float minW = 0, maxW = 0;
            computeTableIntrinsicWidths(node, metrics, minW, maxW);
            return maxW;
        }
        // Grids size by column tracks: the generic "widest child" fallback
        // below would collapse a fixed-track grid (auto-width items measure
        // 0) or undercount a multi-column one.
        if (d == "grid" || d == "inline-grid") {
            return gridIntrinsicWidth(node, metrics, true);
        }
    }

    float fontSize = resolveLength(styleVal(node, Prop::FontSize), 16.0f, 16.0f);
    if (fontSize <= 0.0f) fontSize = 16.0f;
    const std::string& fontFamily = styleVal(node, Prop::FontFamily);
    const std::string& fontWeight = styleVal(node, Prop::FontWeight);
    FontFeatureScope features(metrics, fontFeaturesOf(node));
    // letter-spacing / word-spacing inflate the laid-out width; intrinsic
    // measurement must match what text.cpp will produce or callers wrap.
    float letterSpacing = resolveLength(styleVal(node, Prop::LetterSpacing), 0, fontSize);
    float wordSpacing   = resolveLength(styleVal(node, Prop::WordSpacing), 0, fontSize);

    // Determine if this container lays out children horizontally (sum) vs vertically (max)
    const std::string& display = styleVal(node, Prop::Display);
    const std::string& flexDir = styleVal(node, Prop::FlexDirection);
    bool isHorizontal = (display == "flex" || display == "inline-flex") &&
                        (flexDir.empty() || flexDir == "row" || flexDir == "row-reverse");
    bool isFlexContainer = (display == "flex" || display == "inline-flex");

    float maxChildMax = 0.0f;
    float sumChildMax = 0.0f;
    float rubyBase = 0.0f;   // sumChildMax where the next ruby annotation's base starts

    // Track whether every in-flow child is inline-level. A block container
    // whose children are all inline-level (text, inline, inline-block, and
    // inline ::before/::after) forms a single inline formatting context, so
    // its max-content width is the whole content laid out on one unbroken
    // line — the SUM of the pieces — not the widest child. With a block-level
    // child present, children stack and the widest wins (the fallback below).
    bool allInline = true;
    int inflowCount = 0;

    // Floats: in max-content every float sits beside the ones before it (2048's
    // rows of float:left cells), and beside the line or the block after them:
    // their widths add up. One that clears starts its side anew, and what comes
    // after that line or block has them behind it.
    float floatLeft = 0.0f, floatRight = 0.0f;
    float floatRunMax = 0.0f;
    bool anyFloats = false;

    // With a block-level child present, the inline-level children between two
    // blocks still share one line (an anonymous block box), so each such run
    // contributes its SUM; the widest run competes with the widest block. A
    // flex container's children are each their own item, so it keeps no runs.
    float lineRun = 0.0f;
    float lineRunMax = 0.0f;
    auto addToLine = [&](float w) {
        if (isFlexContainer) return;
        lineRun += w;
        lineRunMax = std::max(lineRunMax, lineRun + floatLeft + floatRight);
    };

    // A <br> or a kept newline ends the line: the first one, whose indent
    // differs, and the widest of the others.
    float firstLine = -1.0f, laterLines = 0.0f;
    auto endLine = [&] {
        if (firstLine < 0.0f) firstLine = lineRun;
        else laterLines = std::max(laterLines, lineRun);
        lineRun = 0.0f;
    };

    auto isWhitespaceOnly = [](std::string_view s) {
        for (char c : s) {
            if (!std::isspace(static_cast<unsigned char>(c))) return false;
        }
        return true;
    };

    // A pure-whitespace text node between inline-level siblings collapses to
    // ONE space in layout (block.cpp emits a synthetic space item), so the
    // single-line (max-content) sum must count it too — table cells were
    // measuring exactly (N-1) space advances narrower than Chromium for a
    // run of N inline-blocks and wrapping content that fits. The space only
    // counts when inline content both precedes AND follows (mirrors layout's
    // leading-skip and trailing-trim), hence the pending buffer.
    float spaceW = metrics.measureWidth(" ", fontFamily, fontSize, fontWeight)
        + letterSpacing + wordSpacing;
    float pendingSpace = 0.0f;
    bool prevInlineContent = false;
    const std::string& wsModeOuter = styleVal(node, Prop::WhiteSpace);
    bool collapsingWs = wsModeOuter.empty() || wsModeOuter == "normal" ||
                        wsModeOuter == "nowrap" || wsModeOuter == "pre-line";

    for (auto* child : getLayoutChildren(node)) {
        if (child->isTextNode()) {
            // Flex containers discard whitespace-only text nodes (CSS Flexbox §4)
            if (isFlexContainer && isWhitespaceOnly(child->textContent())) continue;
            std::string_view text = child->textContent();
            const bool endsLines = !isFlexContainer && wsModeOuter != "nowrap" && !wsModeOuter.empty() &&
                                   wsModeOuter != "normal" && text.find('\n') != std::string_view::npos;
            if (collapsingWs && !endsLines && isWhitespaceOnly(text)) {
                if (prevInlineContent) pendingSpace = spaceW;
                continue;
            }
            // The container's white-space mode decides how the FINAL layout
            // sizes this text. When it collapses and wraps at word boundaries
            // (white-space: normal, not break-word/break-all), block.cpp lays
            // the line out as per-word runs + synthetic space items; its
            // reconstructed single-line width is a hair wider than one whole-
            // string measurement, so max-content must be reconstructed the same
            // way or a cell sized to it wraps its own text (see block.cpp's
            // word-mode item construction / measureWordModeIntrinsics).
            // overflow-wrap / word-break do not change how a line is
            // reconstructed: a word is only ever cut once it overflows.
            const std::string& wsMode = styleVal(node, Prop::WhiteSpace);
            bool wordMode = wsMode.empty() || wsMode == "normal";
            float w;
            if (endsLines) {
                // Its first line goes on from what is before it, and what is
                // after it goes on from its last.
                const bool folds = wsMode == "pre-line";
                const std::string& transform = styleVal(node, Prop::TextTransform);
                w = 0.0f;
                for (std::string_view rest = text;;) {
                    const size_t end = rest.find('\n');
                    const std::string_view line = rest.substr(0, end);
                    const float lineW = measureUnbreakableRun(line, folds, fontFamily, fontSize, fontWeight,
                        letterSpacing, wordSpacing, transform, metrics, transformContextOf(child, transform));
                    if (folds && !line.empty() && prevInlineContent && std::isspace(static_cast<unsigned char>(line.front())))
                        pendingSpace = spaceW;
                    if (lineW > 0.0f) {
                        addToLine(pendingSpace + lineW);
                        pendingSpace = 0.0f;
                        prevInlineContent = true;
                        if (folds && std::isspace(static_cast<unsigned char>(line.back()))) pendingSpace = spaceW;
                    }
                    w = std::max(w, lineW);
                    if (end == std::string_view::npos) break;
                    endLine();
                    pendingSpace = 0.0f;
                    prevInlineContent = false;
                    rest.remove_prefix(end + 1);
                }
                maxChildMax = std::max(maxChildMax, w);
                sumChildMax += w;
                ++inflowCount;
                continue;
            }
            if (wordMode) {
                float mn, mx;
                measureWordModeIntrinsics(std::string(text), fontFamily,
                    fontSize, fontWeight, letterSpacing, wordSpacing,
                    styleVal(node, Prop::TextTransform), metrics, mn, mx,
                    transformContextOf(child, styleVal(node, Prop::TextTransform)));
                w = mx;
            } else {
                // nowrap / pre*: a line is a single whole-string measurement,
                // so each is measured as one piece. Shared with the min-content
                // path, which needs the identical number whenever wrapping is
                // forbidden. All but nowrap end a line at a newline, and all
                // but nowrap and pre-line keep every space, at the ends too.
                const bool nowrap = wsMode == "nowrap", folds = nowrap || wsMode == "pre-line";
                w = 0.0f;
                for (std::string_view rest = text; !rest.empty();) {
                    const size_t end = nowrap ? std::string_view::npos : rest.find('\n');
                    w = std::max(w, measureUnbreakableRun(rest.substr(0, end), folds, fontFamily,
                        fontSize, fontWeight, letterSpacing, wordSpacing,
                        styleVal(node, Prop::TextTransform), metrics,
                        transformContextOf(child, styleVal(node, Prop::TextTransform))));
                    if (end == std::string_view::npos) break;
                    rest.remove_prefix(end + 1);
                }
            }
            // Both measurements above trim this run's own edge white space —
            // they have to, since a run cannot know what sits beside it. So a
            // space where this run meets an inline sibling is counted here,
            // exactly as it is for a whitespace-only text node between two
            // siblings, and for the same reason: it is real width on the line.
            const bool spaceBefore =
                collapsingWs && std::isspace(static_cast<unsigned char>(text.front()));
            const bool spaceAfter =
                collapsingWs && std::isspace(static_cast<unsigned char>(text.back()));
            if (spaceBefore && prevInlineContent) pendingSpace = spaceW;

            sumChildMax += pendingSpace;
            addToLine(pendingSpace + w);
            pendingSpace = 0.0f;
            prevInlineContent = true;
            maxChildMax = std::max(maxChildMax, w);
            sumChildMax += w;
            if (spaceAfter) pendingSpace = spaceW;   // only if something follows
            ++inflowCount;   // text runs are inline-level
        } else {
            if (styleVal(child, Prop::Display) == "none") continue;
            // Out-of-flow children contribute nothing to intrinsic sizes.
            const std::string& cpos = styleVal(child, Prop::Position);
            if (cpos == "absolute" || cpos == "fixed") continue;
            const std::string& cdisp = styleVal(child, Prop::Display);
            if (!isFlexContainer && isBr(child)) {
                endLine();
                pendingSpace = 0.0f;
                prevInlineContent = false;
                ++inflowCount;
                continue;
            }
            if (cdisp == "inline-block" && isRubyText(child, node)) {
                // Beside its base, not after it: the wider of the two counts.
                const float text = widthContribution(child, fontSize, /*maxContent=*/true, metrics);
                const float more = isBesideBase(child) ? text : std::max(0.0f, text - (sumChildMax - rubyBase));
                sumChildMax += more;
                addToLine(more);
                rubyBase = sumChildMax;
                maxChildMax = std::max(maxChildMax, text);
                pendingSpace = 0.0f;
                prevInlineContent = true;
                ++inflowCount;
                continue;
            }
            const bool inlineLevel = cdisp == "inline" || isAtomicInlineDisplay(cdisp);
            const std::string& cfloat = styleVal(child, Prop::Float);
            const bool floating = !isFlexContainer && (cfloat == "left" || cfloat == "right");
            // A float shares the line with inline content, so it does not end
            // the single-line case below.
            if (!inlineLevel && !floating) {
                allInline = false;
                // (The line before it took the floats' room.)
                if (prevInlineContent || lineRun > 0.0f) floatLeft = floatRight = 0.0f;
                // A block ends the line: white space at either side of it collapses away.
                lineRun = 0.0f;
                pendingSpace = 0.0f;
                prevInlineContent = false;
            }
            ++inflowCount;
            // White space where this inline box meets the previous one. The
            // box measures itself with its own edge trimmed, so the space
            // between the two belongs to neither and has to be added here.
            if (inlineLevel && collapsingWs && prevInlineContent &&
                subtreeEdgeSpace(child, /*leading=*/true).value_or(false))
                pendingSpace = spaceW;
            float childMax = isHorizontal ? flexContribution(child, fontSize, /*maxContent=*/true, metrics)
                                          : widthContribution(child, fontSize, /*maxContent=*/true, metrics);
            // A box on a line takes no width from it, whatever its margins.
            if (inlineLevel && !isFlexContainer && cdisp != "inline") childMax = std::max(0.0f, childMax);
            if (!isFlexContainer && !inlineLevel) {
                const std::string& clr = styleVal(child, Prop::Clear);
                if (clr == "left" || clr == "both") floatLeft = 0.0f;
                if (clr == "right" || clr == "both") floatRight = 0.0f;
            }
            if (floating) {
                anyFloats = true;
                (cfloat == "left" ? floatLeft : floatRight) += childMax;
                floatRunMax = std::max(floatRunMax, floatLeft + floatRight);
                lineRunMax = std::max(lineRunMax, lineRun + floatLeft + floatRight);
                // A float is not on the line's inline axis: a collapsible
                // space before it renders no gap (layout drops it), and the
                // space stays pending for inline content after it.
                maxChildMax = std::max(maxChildMax, childMax);
                sumChildMax += childMax;
                continue;
            }
            if (!inlineLevel && !isFlexContainer && (floatLeft > 0.0f || floatRight > 0.0f)) {
                // One that keeps clear of floats stands between them, its
                // margins in the room they take.
                if (nodeEstablishesBFC(child) || cdisp == "table" || child->hasIntrinsicRatio()) {
                    float fs = resolveLength(styleVal(child, Prop::FontSize), fontSize, fontSize);
                    if (fs <= 0.0f) fs = fontSize;
                    const float left = resolveLength(styleVal(child, Prop::MarginLeft), 0, fs);
                    const float right = resolveLength(styleVal(child, Prop::MarginRight), 0, fs);
                    childMax += std::max(floatLeft, left) - left + std::max(floatRight, right) - right;
                }
                floatLeft = floatRight = 0.0f;
            }
            sumChildMax += pendingSpace;
            if (cdisp == "inline" && child->maxContentFirstLineW >= 0.0f && !isFlexContainer) {
                // Its left edge is on its first line and its right one on its last.
                float fs = resolveLength(styleVal(child, Prop::FontSize), fontSize, fontSize);
                if (fs <= 0.0f) fs = fontSize;
                const Edges border = resolveBorders(child, 0.0f, fs);
                const float left = border.left + resolveLength(styleVal(child, Prop::PaddingLeft), 0, fs) +
                                   resolveLength(styleVal(child, Prop::MarginLeft), 0, fs);
                const float right = border.right + resolveLength(styleVal(child, Prop::PaddingRight), 0, fs) +
                                    resolveLength(styleVal(child, Prop::MarginRight), 0, fs);
                addToLine(pendingSpace + child->maxContentFirstLineW + left);
                endLine();
                addToLine(childMax - left - right);   // the widest between them
                endLine();
                addToLine(child->maxContentLastLineW + right);
            } else if (inlineLevel) {
                addToLine(pendingSpace + childMax);
            }
            pendingSpace = 0.0f;
            prevInlineContent = inlineLevel;
            maxChildMax = std::max(maxChildMax, childMax);
            sumChildMax += childMax;
            // And white space at this box's far edge, which counts only if
            // inline content follows — the same pending buffer a whitespace-
            // only text node between siblings uses, and deliberately the same
            // variable: two collapsible spaces meeting at a boundary are one
            // space, not two.
            if (inlineLevel && collapsingWs &&
                subtreeEdgeSpace(child, /*leading=*/false).value_or(false))
                pendingSpace = spaceW;
        }
    }
    // Flex-row: children are side-by-side, so sum their widths.
    // Block/flex-column: children stack, so use the widest.
    if (isHorizontal) {
        // Add gaps between children
        float gap = resolveLength(styleVal(node, Prop::ColumnGap), 0, fontSize);
        int childCount = 0;
        for (auto* child : getLayoutChildren(node)) {
            if (!child->isTextNode()) {
                if (styleVal(child, Prop::Display) == "none") continue;
                const std::string& cpos = styleVal(child, Prop::Position);
                if (cpos == "absolute" || cpos == "fixed") continue;
                childCount++;
            } else if (!isFlexContainer || !isWhitespaceOnly(child->textContent())) {
                childCount++;
            }
        }
        if (childCount > 1) sumChildMax += gap * (childCount - 1);
        return sumChildMax;
    }
    // Lines that end where the content says: the widest, beside the floats.
    if (allInline && firstLine >= 0.0f) {
        node->maxContentFirstLineW = firstLine;
        node->maxContentLastLineW = lineRun;
        endLine();
        const IntrinsicIndent indents = intrinsicIndentOf(node, fontSize);
        return std::max(0.0f, std::max(firstLine + indents.first, laterLines + indents.rest) + floatRunMax);
    }
    // Pure inline formatting context: all in-flow children share one line,
    // so max-content is their combined width, not the widest single piece.
    const float indent = allInline && inflowCount > 0 ? intrinsicIndentOf(node, fontSize).first : 0.0f;
    if (allInline && anyFloats) return std::max(0.0f, std::max(lineRunMax, floatRunMax) + indent);
    if (allInline && inflowCount > 1) return std::max(0.0f, sumChildMax + indent);
    return std::max(0.0f, std::max({maxChildMax, floatRunMax, lineRunMax}) + indent);
}

} // namespace htmlayout::layout
