#include "layout/flex.h"
#include "layout/flex_items.h"
#include "layout/formatting_context.h"
#include "layout/grid_plan.h"
#include "layout/replaced_size.h"
#include "layout/text.h"
#include "layout/style_util.h"
#include "layout/style_cache.h"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace htmlayout::layout {

using layout::styleVal;

void layoutFlex(LayoutNode* node, float availableWidth, TextMetrics& metrics) {
    if (!node) return;

    auto& style = node->computedStyle();
    float fontSize = resolveLength(styleVal(node, Prop::FontSize), 16.0f, 16.0f);
    if (fontSize <= 0) fontSize = 16.0f;

    // Resolve container edges
    const float edgesOf = edgeBasis(node, availableWidth);
    node->box.margin = resolveEdges(node, kMarginProps, edgesOf, fontSize);
    node->box.padding = resolveEdges(node, kPaddingProps, edgesOf, fontSize);
    node->box.border = resolveBorders(node, availableWidth, fontSize);

    float paddingH = node->box.padding.left + node->box.padding.right;
    float borderH = node->box.border.left + node->box.border.right;
    float paddingV = node->box.padding.top + node->box.padding.bottom;
    float borderV = node->box.border.top + node->box.border.bottom;

    // Container dimensions
    float specW = resolveDim(styleVal(node, Prop::Width), availableWidth, fontSize);
    float containerMain;
    if (const std::string& wVal = styleVal(node, Prop::Width); isIntrinsicSizingKeyword(wVal)) {
        containerMain = intrinsicKeywordWidth(node, wVal,
            availableWidth - node->box.margin.left - node->box.margin.right - paddingH - borderH, metrics);
    } else if (specW >= 0) {
        if (styleVal(node, Prop::BoxSizing) == "border-box")
            containerMain = specW - paddingH - borderH;
        else
            containerMain = specW;
        if (containerMain < 0) containerMain = 0;
    } else if (const float byRatio = ratioAutoWidth(node, paddingH + borderH, paddingV + borderV, fontSize, metrics);
               byRatio >= 0) {
        containerMain = byRatio;   // from the height
    } else {
        containerMain = availableWidth - node->box.margin.left - node->box.margin.right - paddingH - borderH;
        if (containerMain < 0) containerMain = 0;
        // An inline-level flex container is an atomic inline: with an auto
        // width it shrinks to fit its content (CSS2 §10.3.9, Flexbox §9.2)
        // rather than filling the line. So does a floated one (§10.3.5).
        const std::string& flt = styleVal(node, Prop::Float);
        if ((styleVal(node, Prop::Display) == "inline-flex" || flt == "left" || flt == "right") &&
            node->overrideContentWidth < 0.0f) {
            float minC = computeMinContentWidth(node, metrics);
            float maxC = computeMaxContentWidth(node, metrics);
            containerMain = std::min(maxC, std::max(minC, containerMain));
        }
    }

    // Under `box-sizing: border-box` every specified box dimension — width,
    // min-width, max-width, height — names the border box, while the sizes
    // tracked from here on are content sizes. Converting once keeps the two from
    // being silently compared to each other.
    const bool borderBox = styleVal(node, Prop::BoxSizing) == "border-box";
    auto toContent = [&](float v, float edges) {
        return (borderBox && v >= 0) ? std::max(0.0f, v - edges) : v;
    };

    containerMain = holdWidth(node, containerMain, availableWidth, fontSize, metrics);
    // A parent flex/grid algorithm already resolved (and clamped) this box's
    // used width and passes it as its content width, together with the box's
    // border-box size as availableWidth. Re-resolving a percentage `width`
    // against that would take the percentage twice (40% of 40%).
    if (node->overrideContentWidth >= 0.0f)
        containerMain = node->overrideContentWidth;
    node->box.contentRect.width = containerMain;
    shareInlineMargins(node, availableWidth);

    // Flex properties
    const std::string& flexDir = styleVal(node, Prop::FlexDirection);
    const std::string& flexWrap = styleVal(node, Prop::FlexWrap);
    const std::string& justifyContent = styleVal(node, Prop::JustifyContent);
    const std::string& alignItems = styleVal(node, Prop::AlignItems);
    const std::string& alignContent = styleVal(node, Prop::AlignContent);

    bool isRow = (flexDir == "row" || flexDir == "row-reverse" || flexDir.empty());
    bool isReverse = (flexDir == "row-reverse" || flexDir == "column-reverse");
    // `balance` goes with either of the wrapping words, or alone.
    const bool isWrapReverse = flexWrap.find("wrap-reverse") != std::string::npos;
    const bool balances = flexWrap.find("balance") != std::string::npos;
    const bool isWrap = isWrapReverse || balances || flexWrap == "wrap";

    // Under `direction: rtl` a row flex container's main axis runs right-to-left,
    // so the main-start edge is the right edge and items pack from the right —
    // positionally identical to row-reverse. XOR the two so `row`+rtl reverses
    // and `row-reverse`+rtl cancels back to left-to-right. (For a column it turns
    // the cross axis: rtlCross below.)
    if (isRow && styleVal(node, Prop::Direction) == "rtl")
        isReverse = !isReverse;

    // The height properties as content heights; -1 for auto, none, and a
    // percentage of an indefinite height.
    const auto heightOf = [&](Prop p) {
        return toContent(resolveHeight(node, styleVal(node, p), fontSize), paddingV + borderV);
    };
    const float minHeight = heightOf(Prop::MinHeight), maxHeight = heightOf(Prop::MaxHeight);
    const auto clampHeight = [&](float h) {
        if (maxHeight >= 0 && h > maxHeight) h = maxHeight;
        if (minHeight >= 0 && h < minHeight) h = minHeight;
        return h;
    };
    // Clamped before the items flex: they share a `height: 88vh; max-height:
    // 660px` column's 660, so that a fixed footer stays in view.
    // An auto height may follow from the width through aspect-ratio, and is
    // then no less than the items unless min-height or overflow says so.
    float setHeight = toContent(usedHeight(node, fontSize), paddingV + borderV);
    bool ratioGrows = false;
    if (setHeight < 0 && !(node->box.contentRect.height > 0)) {
        if (const PreferredRatio ratio = preferredRatio(node)) {
            setHeight = ratio.height(containerMain, paddingH + borderH, paddingV + borderV);
            ratioGrows = hasAutomaticMinimum(node, Prop::MinHeight);
        }
    }
    if (setHeight >= 0) setHeight = clampHeight(setHeight);
    float mainAvailable = isRow ? containerMain : setHeight;
    // Column flex with no explicit height but a definite available height from
    // the parent (e.g. parent flex distributed space to us): use it as the
    // main-axis constraint so children are properly sized.
    if (!isRow && mainAvailable < 0 && node->box.contentRect.height > 0) {
        // An outer pass (e.g. position:absolute with top+bottom pinned, or an
        // enclosing flex that stretched/grew this item) already resolved a
        // definite content height for this container — use it as the main-axis
        // constraint. Note: the *containing block's* availableHeight is NOT a
        // substitute — an auto-height column flex container that was not
        // stretched is content-sized (fit-content) per CSS2 §10.6.7, and its
        // children must never be flex-shrunk to the parent's height.
        mainAvailable = node->box.contentRect.height;
    }
    bool columnAutoHeight = (!isRow && mainAvailable < 0);
    if (mainAvailable < 0) mainAvailable = containerMain; // initial fallback for column with auto height

    // The definite height a percentage height, row gap or relative offset is of;
    // 0 where it follows from the contents.
    float definiteHeight = 0.0f;
    if (isRow) definiteHeight = setHeight >= 0 ? setHeight : std::max(0.0f, node->box.contentRect.height);
    else if (!columnAutoHeight) definiteHeight = mainAvailable;

    const float columnGap = resolveLength(styleVal(node, Prop::ColumnGap), containerMain, fontSize);
    const float rowGap = resolveLength(styleVal(node, Prop::RowGap), definiteHeight, fontSize);
    const float gapMain = isRow ? columnGap : rowGap, gapCross = isRow ? rowGap : columnGap;
    const float childAvailableHeight = isRow ? std::max(0.0f, setHeight) : definiteHeight;

    // Collect flex items, filtering out absolutely/fixed positioned children.
    // Text nodes become anonymous flex items (CSS spec).
    std::vector<FlexItem> items;
    measureFlexItems(node, isRow, fontSize, containerMain, mainAvailable,
                     childAvailableHeight, columnAutoHeight, metrics, items);

    // Compute per-item main-axis margins for sizing and positioning
    auto itemMarginMain = [&](const FlexItem& item) -> float {
        return flexItemMarginMain(item, isRow);
    };

    // Split into flex lines. A column as tall as its contents has room for a
    // line as long as its max-height, or any.
    float lineRoom = -1.0f;
    if (isWrap && !columnAutoHeight) lineRoom = mainAvailable;
    else if (isWrap && maxHeight >= 0) lineRoom = clampHeight(maxHeight);
    std::vector<FlexLine> lines = breakFlexLines(items, lineRoom, gapMain, isRow, balances);

    // The cross axis runs from the far edge (right, bottom) under wrap-reverse
    // and in a right-to-left column, and back again under both: the first line
    // lands there. Lines are stacked from the near edge, so they are reversed
    // here, and an alignment is turned into the edge it names, `flex-start`
    // for the near one. start and end follow the direction alone.
    const bool rtlCross = !isRow && styleVal(node, Prop::Direction) == "rtl";
    const bool crossFlips = isWrapReverse != rtlCross;
    if (crossFlips) std::reverse(lines.begin(), lines.end());
    auto flipCrossAlign = [&](const std::string& a) -> std::string {
        const bool start = a == "start" || a == "self-start", end = a == "end" || a == "self-end";
        if (start || end) return start == rtlCross ? "flex-end" : "flex-start";
        if (crossFlips && a == "flex-start") return "flex-end";
        if (crossFlips && a == "flex-end") return "flex-start";
        return a;
    };
    const auto isBaseline = [&](const LayoutNode* n) {
        const std::string& self = styleVal(n, Prop::AlignSelf);
        return parseAlignment(self == "auto" || self.empty() ? alignItems : self).at == "baseline";
    };
    // An item's own alignment as such an edge, first and last baseline read.
    auto itemAlignment = [&](const LayoutNode* n) {
        const std::string& self = styleVal(n, Prop::AlignSelf);
        Alignment a = parseAlignment(self == "auto" || self.empty() ? alignItems : self);
        if (a.at == "baseline" && !isRow) a.at = "start";
        a.at = flipCrossAlign(a.at);
        return a;
    };

    // An item with one across a row takes no part in its baseline alignment.
    const auto hasAutoMargin = [](const LayoutNode* n) {
        return !n->isTextNode() &&
               (styleVal(n, Prop::MarginTop) == "auto" || styleVal(n, Prop::MarginBottom) == "auto");
    };

    // A column flex container with an auto height has an *indefinite* main size,
    // so §9.7 measures free space against the sum of the items' contributions:
    // it is zero, and the container is exactly the size of what is in it —
    // nothing grows into it and nothing is shrunk to fit it.
    if (columnAutoHeight) {
        // Of several lines, the longest.
        float longest = 0;
        for (const auto& line : lines) {
            float needed = gapMain * static_cast<float>(line.items.size() - 1);
            for (const auto* item : line.items)
                needed += item->hypotheticalMain + itemMarginMain(*item);
            longest = std::max(longest, needed);
        }
        // The content-sized main size is still clamped by min/max-height, and
        // the items flex against the clamped size: a `max-height: 80vh` panel
        // whose body is `flex: 1; min-height: 0; overflow: auto` shrinks that
        // body to fit and scrolls it, instead of laying it out at full content
        // height past the box.
        mainAvailable = clampHeight(longest);
    }

    // A height the ratio gave is no less than the items' least.
    if (!isRow && ratioGrows && lines.size() == 1) {
        float needed = gapMain * static_cast<float>(items.empty() ? 0 : items.size() - 1);
        for (const FlexItem& item : items) needed += item.hypotheticalMain + itemMarginMain(item);
        mainAvailable = clampHeight(std::max(mainAvailable, needed));
    }

    // Resolve flexible lengths per line
    for (auto& line : lines) {
        resolveFlexibleLineLengths(line, mainAvailable, gapMain, isRow);

        // Lays an item out at its final main size
        const auto layoutItem = [&](FlexItem* item) {
            // Text nodes (anonymous flex items) already have their size set
            if (item->node->isTextNode()) {
                if (isRow) {
                    // Shrunk below its one line, it wraps.
                    item->crossSize = wrapFlexTextItem(node, item->node, item->finalMain, item->flexBasis, fontSize, metrics);
                } else {
                    item->node->box.contentRect.height = item->finalMain;
                    item->crossSize = item->node->box.contentRect.width;
                }
                return;
            }

            float childFontSize = resolveLength(styleVal(item->node, Prop::FontSize), fontSize, fontSize);
            if (childFontSize <= 0) childFontSize = fontSize;

            // Layout the item to determine cross size
            if (isRow) {
                // Main = width, cross = height
                float contentWidth = item->finalMain;
                // If this item has no explicit height and the container has a
                // definite cross size, pre-set contentRect.height to the stretch
                // height so the inner layout (e.g. a CSS Grid with 1fr rows or
                // a nested flex column) sees a definite height up front rather
                // than collapsing to content size. Computed here but written
                // below, after the item has been claimed for this layout pass —
                // see beginLayoutNode.
                float preStretchH = -1.0f;
                {
                    const float containerCrossH = definiteHeight;
                    if (containerCrossH > 0) {
                        // Propagate the container's definite cross size as the
                        // item's availableHeight so a *percentage* height on the
                        // item (e.g. a non-stretch <iframe height:100%> aligned
                        // to center) resolves against it instead of collapsing to
                        // 0. This is independent of stretch — any item needs a
                        // definite CB height to resolve percentage heights.
                        item->node->availableHeight = containerCrossH;
                        // Single-line only. An item stretches to its LINE, and
                        // only in a single-line container is the line the
                        // container. Pre-setting a wrapping container's items
                        // to the container height made every line that tall —
                        // and the auto-height case feeds the container's own
                        // previous pass back in as "definite", so a wrapping
                        // row inside a column flex grew fivefold per pass
                        // (82 → 402 → 2002 → … 944,786px). Multi-line items
                        // are stretched to their line's measured cross size
                        // once the lines are known (the stretch branch of the
                        // alignment loop below).
                        // Nor where the items may yet make a ratio's height grow.
                        if (!isWrap && !ratioGrows && flexItemStretches(item->node, alignItems, isRow)) {
                            // Auto-height stretch item: also pre-set contentRect
                            // height to the stretch height so the inner layout
                            // (e.g. a CSS Grid with 1fr rows or a nested flex
                            // column) sees a definite height up front rather than
                            // collapsing to content size.
                            const float mar =
                                resolveLength(styleVal(item->node, Prop::MarginTop), containerMain, childFontSize) +
                                resolveLength(styleVal(item->node, Prop::MarginBottom), containerMain, childFontSize);
                            preStretchH = clampFlexCross(item->node, containerCrossH - mar - item->edgesV, isRow,
                                                         containerCrossH, item->edgesV, fontSize);
                            item->preStretched = preStretchH > 0;
                        }
                    }
                }
                // The flex algorithm resolved the used main size (finalMain,
                // border-box). Pass the flexed CONTENT width into the inner
                // layout via overrideContentWidth so the item's children are
                // laid out against the flexed size rather than the item's
                // specified style width (which flexing may have grown or
                // shrunk away from).
                item->node->overrideContentWidth = std::max(0.0f, contentWidth - item->edgesH);
                // Claim the item before writing the stretch height into its box:
                // that height is an *input* to its inner layout, and layoutNode()
                // clears a node's box on its first visit of a pass. An item with a
                // definite flex-basis (`flex: 1`) is never measured, so this final
                // layout IS its first visit. beginLayoutNode returns false when the
                // item's cached subtree is still valid — then nothing is laid out
                // and the writes below simply re-state what the box already holds.
                const float targetPresetH = preStretchH > 0 ? preStretchH : 0.0f;
                if (!item->node->box.dirty && !(item->node->visitPresetH == targetPresetH)) {
                    item->node->cachedAvailHeight = std::numeric_limits<float>::quiet_NaN();
                }
                const bool alreadyVisited = (item->node->lastLayoutPass == currentLayoutPass());
                bool laidNow = beginLayoutNode(item->node, contentWidth);
                if (laidNow) {
                    if (preStretchH > 0) {
                        item->node->box.contentRect.height = preStretchH;
                    } else if (alreadyVisited) {
                        // Re-lay from the natural height, not a stretch an
                        // earlier visit left. The zero is the measuring visit's
                        // preset too, so layoutNode's same-question check would
                        // match and hand back this box — whose answer was just
                        // overwritten. A nested row's text then measured 0 tall.
                        item->node->box.contentRect.height = 0.0f;
                        item->node->visitPresetH = std::numeric_limits<float>::quiet_NaN();
                    }
                    layoutNode(item->node, contentWidth, metrics);
                    if (preStretchH > 0) placeBlockContentAt(item->node, preStretchH);
                }
                item->node->overrideContentWidth = -1.0f;
                item->node->box.contentRect.width = contentWidth -
                    item->node->box.padding.left - item->node->box.padding.right -
                    item->node->box.border.left - item->node->box.border.right;
                if (item->node->box.contentRect.width < 0) item->node->box.contentRect.width = 0;

                // A reused box holds last pass's FINAL height — align stretch
                // included — so deriving the cross size from it would feed the
                // previous line height back in and lines could never shrink.
                // Use the cross size recorded when the item was last laid.
                if (laidNow || item->node->flexNaturalCross < 0) {
                    item->crossSize = item->node->box.contentRect.height +
                        item->node->box.padding.top + item->node->box.padding.bottom +
                        item->node->box.border.top + item->node->box.border.bottom +
                        item->node->box.margin.top + item->node->box.margin.bottom;
                    item->node->flexNaturalCross = item->crossSize;
                } else {
                    item->crossSize = item->node->flexNaturalCross;
                    float natContentH = item->crossSize -
                        item->node->box.padding.top - item->node->box.padding.bottom -
                        item->node->box.border.top - item->node->box.border.bottom -
                        item->node->box.margin.top - item->node->box.margin.bottom;
                    if (natContentH >= 0) item->node->box.contentRect.height = natContentH;
                }
            } else {
                // Main = height, cross = width
                // The item's own percentages are of the container's height; the
                // height it was given goes into its box, where the inner layout
                // reads it, and what was laid out at another is no answer.
                item->node->availableHeight = childAvailableHeight;
                const float grownContentH = std::max(0.0f, item->finalMain - item->edgesV);
                const bool sets = resolveHeight(item->node, styleVal(item->node, Prop::Height), fontSize) >= 0.0f;
                if (float own = resolveHeight(item->node, styleVal(item->node, Prop::Height), fontSize); sets) {
                    if (styleVal(item->node, Prop::BoxSizing) != "border-box") own += item->edgesV;
                    if (std::abs(item->finalMain - own) > 0.01f) item->node->overrideContentHeight = grownContentH;
                }
                if (!item->node->box.dirty && !(item->node->visitPresetH == grownContentH))
                    item->node->cachedAvailWidth = std::numeric_limits<float>::quiet_NaN();
                // An auto-width item that is not stretched has its contents'
                // width; the alignment pass below positions the fitted box.
                item->node->overrideContentWidth = item->columnWidth;
                // Claim the item before writing the grown height into its box: that
                // height is an *input* to its inner layout (it is what lets a nested
                // `flex: 1` or `1fr` descendant distribute the space), and layoutNode()
                // clears a node's box on its first visit of a pass. An item with a
                // definite flex-basis (`flex: 1`) is never measured, so this final
                // layout IS its first visit. beginLayoutNode returns false when the
                // item's cached subtree is still valid — then nothing is laid out and
                // the re-apply below simply re-states what the box already holds.
                bool laidNow = beginLayoutNode(item->node, containerMain);
                if (laidNow) {
                    // (As its contents make it in a column its contents make, it is
                    // no height percentages inside could be of.)
                    item->asContents = columnAutoHeight && item->flexBasis < 0 && !sets &&
                                       std::abs(item->finalMain - item->baseMain) < 0.01f;
                    item->node->box.contentRect.height = item->asContents ? 0.0f : grownContentH;
                    layoutNode(item->node, containerMain, metrics);
                    placeBlockContentAt(item->node, grownContentH);
                }
                item->node->overrideContentWidth = item->node->overrideContentHeight = -1.0f;
                // Re-apply (block/flex inner layout may have overwritten) — the
                // flex contract is that the item is finalMain on the main axis.
                item->node->box.contentRect.height = grownContentH;
                if (item->node->box.contentRect.height < 0) item->node->box.contentRect.height = 0;

                // Auto margins take up what the line has to spare, below. The
                // item's own layout resolved them in the container's whole
                // width, which would make the line that wide.
                if (styleVal(item->node, Prop::MarginLeft) == "auto") item->node->box.margin.left = 0.0f;
                if (styleVal(item->node, Prop::MarginRight) == "auto") item->node->box.margin.right = 0.0f;

                // Same as the row branch: a reused box's width may carry last
                // pass's cross stretch, so use the recorded natural cross size.
                if (laidNow || item->node->flexNaturalCross < 0) {
                    item->crossSize = item->node->box.contentRect.width +
                        item->node->box.padding.left + item->node->box.padding.right +
                        item->node->box.border.left + item->node->box.border.right +
                        item->node->box.margin.left + item->node->box.margin.right;
                    item->node->flexNaturalCross = item->crossSize;
                } else {
                    item->crossSize = item->node->flexNaturalCross;
                    float natContentW = item->crossSize -
                        item->node->box.padding.left - item->node->box.padding.right -
                        item->node->box.border.left - item->node->box.border.right -
                        item->node->box.margin.left - item->node->box.margin.right;
                    if (natContentW >= 0) item->node->box.contentRect.width = natContentW;
                }
            }
        };
        for (auto* item : line.items) layoutItem(item);
        // A column's items are not shorter than their contents, which now are
        // known: the line is flexed again around those that came out so.
        while (!isRow && raiseColumnMinimums(line)) {
            resolveFlexibleLineLengths(line, mainAvailable, gapMain, isRow);
            for (auto* item : line.items) layoutItem(item);
        }

        // Determine line cross size (§9.4 step 8): the largest item's, or what
        // the baseline-aligned ones reach above and below their shared
        // baseline together, which can be more than any of them is.
        float maxCross = 0, above = 0, below = std::numeric_limits<float>::lowest();   // (it can be under an item)
        for (auto* item : line.items) {
            maxCross = std::max(maxCross, item->crossSize);
            if (!isRow || itemAlignment(item->node).at != "baseline") continue;
            if (hasAutoMargin(item->node)) continue;
            const float baseline = flexItemBaseline(node, item->node, fontSize, metrics);
            above = std::max(above, baseline);
            below = std::max(below, item->crossSize - baseline);
        }
        line.crossSize = std::max(maxCross, above + below);
    }

    // Distribute cross-axis space among lines (align-content)
    float totalLineCross = 0;
    for (auto& line : lines) totalLineCross += line.crossSize;
    float totalLineGaps = (lines.size() > 1) ? gapCross * (lines.size() - 1) : 0;
    const float contentsH = contentHeight(lines, isRow, gapMain, gapCross);

    // Determine definite cross size
    float crossAvailable = -1;
    if (isRow) {
        if (setHeight >= 0) {
            crossAvailable = ratioGrows ? clampHeight(std::max(setHeight, totalLineCross + totalLineGaps)) : setHeight;
            // If an outer pass grew this container's content height beyond its
            // specified height (flex item with flex-grow or stretched abs box),
            // honor the grown height for cross-axis alignment so children center
            // within the actual occupied area.
            if (node->box.contentRect.height > crossAvailable)
                crossAvailable = node->box.contentRect.height;
        } else if (node->box.contentRect.height > 0) {
            // Style height is auto, but the container was already sized by an
            // outer pass (e.g. position:absolute with inset:0, or stretched by
            // an enclosing flex). Use that resolved height so align-items can
            // place items in the cross axis instead of collapsing to 0.
            crossAvailable = node->box.contentRect.height;
        }
        // Auto height, sized by its lines — but min-height floors that size
        // (§9.4 step 15), and the floored size is what the lines are aligned
        // in: a `min-height: 52px; align-items: center` row centres its items
        // in the 52px box, not at the top of a content-sized line.
        // A max-height caps it the same way.
        if (crossAvailable < 0) {
            const float natural = totalLineCross + totalLineGaps, clamped = clampHeight(natural);
            if (clamped != natural) crossAvailable = clamped;
        }
    } else {
        crossAvailable = containerMain; // for column flex, cross = width
    }

    // CSS Flexbox §9.4: if the flex container is single-line and has a
    // definite cross size, the cross size of the (single) flex line is the
    // container's inner cross size. align-items must then center within that
    // full size rather than within the largest item's outer cross size — even
    // if that size is smaller than the largest item (items can overflow).
    // One that wraps is multi-line however many lines it has.
    if (!isWrap && lines.size() == 1 && crossAvailable >= 0) {
        lines[0].crossSize = crossAvailable;
        totalLineCross = crossAvailable;
    }

    float crossOffset = 0;
    float crossGapAdjusted = gapCross;
    if (crossAvailable >= 0 && lines.size() > 0) {
        float freeCross = crossAvailable - totalLineCross - totalLineGaps;

        // Lines that overflow stay centred or packed at the end, unless the
        // alignment is `safe`; what shares space out has none to share.
        // Then stretch and space-between are flex-start, the others start.
        Alignment content = parseAlignment(alignContent);
        const bool stretches = content.at.empty() || content.at == "normal" || content.at == "stretch";
        if (freeCross < 0 && (content.safe || content.at == "space-around" || content.at == "space-evenly"))
            content.at = "start";
        else if (freeCross < 0 && stretches)
            content.at = "flex-start";
        else if (content.at == "space-between" && (freeCross < 0 || lines.size() == 1))
            content.at = "flex-start";
        const std::string effAlignContent = flipCrossAlign(content.at);

        if (effAlignContent == "center") {
            crossOffset = freeCross / 2.0f;
        } else if (effAlignContent == "flex-end") {
            crossOffset = freeCross;
        } else if (effAlignContent == "space-between" && lines.size() > 1) {
            crossGapAdjusted = gapCross + freeCross / (lines.size() - 1);
        } else if (effAlignContent == "space-around" && !lines.empty()) {
            float lineGap = freeCross / lines.size();
            crossOffset = lineGap / 2.0f;
            crossGapAdjusted = gapCross + lineGap;
        } else if (effAlignContent == "space-evenly" && !lines.empty()) {
            float lineGap = freeCross / (lines.size() + 1);
            crossOffset = lineGap;
            crossGapAdjusted = gapCross + lineGap;
        } else if (effAlignContent == "stretch" || effAlignContent == "normal" || effAlignContent.empty()) {
            // Stretch: distribute free space equally to each line's cross size
            if (!lines.empty() && freeCross > 0) {
                float extra = freeCross / lines.size();
                for (auto& line : lines) line.crossSize += extra;
            }
        }
        // else flex-start (default): crossOffset = 0
    }

    // Position items
    float crossCursor = crossOffset;
    float maxMainExtent = 0;  // track max main-axis extent across all lines
    float maxCrossExtent = 0;  // and how far any item reaches across
    for (auto& line : lines) {
        // Compute justify-content offsets
        float totalMain = 0;
        float totalMainMargins = 0;
        float totalGaps = (line.items.size() > 1) ? gapMain * (line.items.size() - 1) : 0;
        for (auto* item : line.items) {
            totalMain += item->finalMain;
            totalMainMargins += itemMarginMain(*item);
        }
        float freeMain = mainAvailable - totalMain - totalMainMargins - totalGaps;

        // Auto margins on main axis: count how many auto margins exist on the main axis.
        // If any exist, they absorb all free space (overriding justify-content).
        int autoMainMargins = 0;
        for (auto* item : line.items) {
            if (item->node->isTextNode()) continue;
            auto& cs = item->node->computedStyle();
            if (isRow) {
                if (styleVal(item->node, Prop::MarginLeft) == "auto") autoMainMargins++;
                if (styleVal(item->node, Prop::MarginRight) == "auto") autoMainMargins++;
            } else {
                if (styleVal(item->node, Prop::MarginTop) == "auto") autoMainMargins++;
                if (styleVal(item->node, Prop::MarginBottom) == "auto") autoMainMargins++;
            }
        }

        // Distribute free space to auto margins (resolve them from 0 to computed value)
        if (autoMainMargins > 0 && freeMain > 0) {
            float perAutoMargin = freeMain / autoMainMargins;
            for (auto* item : line.items) {
                if (item->node->isTextNode()) continue;
                auto& cs = item->node->computedStyle();
                if (isRow) {
                    if (styleVal(item->node, Prop::MarginLeft) == "auto")
                        item->node->box.margin.left = perAutoMargin;
                    if (styleVal(item->node, Prop::MarginRight) == "auto")
                        item->node->box.margin.right = perAutoMargin;
                } else {
                    if (styleVal(item->node, Prop::MarginTop) == "auto")
                        item->node->box.margin.top = perAutoMargin;
                    if (styleVal(item->node, Prop::MarginBottom) == "auto")
                        item->node->box.margin.bottom = perAutoMargin;
                }
            }
            // Recalculate totalMainMargins with resolved auto margins
            totalMainMargins = 0;
            for (auto* item : line.items) totalMainMargins += itemMarginMain(*item);
            freeMain = 0; // all free space consumed by auto margins
        }

        float mainCursor = 0;
        float gap = gapMain;
        // start and end are the writing direction's, left and right the
        // screen's; only the flex- values turn with flex-direction.
        const bool turned = flexDir == "row-reverse" || flexDir == "column-reverse";
        Alignment justified = parseAlignment(justifyContent);
        if (freeMain < 0) {
            // Overflowing, a `safe` alignment is start, and there is no space
            // to share out: space-between is flex-start, the others start.
            if (justified.safe || justified.at == "space-around" || justified.at == "space-evenly") justified.at = "start";
            else if (justified.at == "space-between") justified.at = "flex-start";
        }
        const std::string& justify = justified.at;
        const bool packsAtEnd = justify == "flex-end" || justify == (turned ? "start" : "end") ||
                                (isRow && justify == (isReverse ? "left" : "right"));
        // Auto margins take free space before justify-content; a line that
        // overflows leaves them none, and is still aligned.
        if (autoMainMargins == 0 || freeMain < 0) {
            if (justify == "center") {
                mainCursor = freeMain / 2.0f;
            } else if (packsAtEnd) {
                mainCursor = freeMain;
            } else if (justify == "space-between" && line.items.size() > 1) {
                gap = gapMain + freeMain / (line.items.size() - 1);
            } else if (justify == "space-around" && !line.items.empty()) {
                float itemGap = freeMain / line.items.size();
                mainCursor = itemGap / 2.0f;
                gap = gapMain + itemGap;
            } else if (justify == "space-evenly" && !line.items.empty()) {
                float itemGap = freeMain / (line.items.size() + 1);
                mainCursor = itemGap;
                gap = gapMain + itemGap;
            }
        }
        // else flex-start: mainCursor = 0

        if (isReverse) {
            // Reverse the item positions: they pack from the main-end, so the
            // justify-content offset is measured back from it.
            mainCursor = mainAvailable - mainCursor;
        }

        for (size_t i = 0; i < line.items.size(); i++) {
            auto* item = line.items[i];
            auto& cs = item->node->computedStyle();

            // Cross-axis auto margins: if auto margins exist on the cross axis,
            // they absorb free space (overriding align-items/align-self).
            bool hasCrossAutoMargin = false;
            if (!item->node->isTextNode()) {
                if (isRow) {
                    hasCrossAutoMargin = (styleVal(item->node, Prop::MarginTop) == "auto" ||
                                          styleVal(item->node, Prop::MarginBottom) == "auto");
                } else {
                    hasCrossAutoMargin = (styleVal(item->node, Prop::MarginLeft) == "auto" ||
                                          styleVal(item->node, Prop::MarginRight) == "auto");
                }
            }

            // Cross-axis alignment
            const Alignment own = itemAlignment(item->node);
            // `safe` does not let an item overflow its line's start.
            const std::string align = own.safe && item->crossSize > line.crossSize ? flipCrossAlign("start") : own.at;

            float crossPos = crossCursor;
            if (hasCrossAutoMargin) {
                // Cross-axis auto margins absorb free space (override align-items/align-self).
                // The free space is measured with the auto margins at zero:
                // the item's own layout may already have resolved them (a
                // block centres a fixed-width box in its available width), and
                // counting those would leave no free space to distribute.
                float autoNow = 0.0f;
                if (isRow) {
                    if (styleVal(item->node, Prop::MarginTop) == "auto") autoNow += item->node->box.margin.top;
                    if (styleVal(item->node, Prop::MarginBottom) == "auto") autoNow += item->node->box.margin.bottom;
                } else {
                    if (styleVal(item->node, Prop::MarginLeft) == "auto") autoNow += item->node->box.margin.left;
                    if (styleVal(item->node, Prop::MarginRight) == "auto") autoNow += item->node->box.margin.right;
                }
                float freeCross = line.crossSize - (item->crossSize - autoNow);
                if (freeCross < 0) freeCross = 0;
                if (isRow) {
                    bool topAuto = (styleVal(item->node, Prop::MarginTop) == "auto");
                    bool bottomAuto = (styleVal(item->node, Prop::MarginBottom) == "auto");
                    if (topAuto && bottomAuto) {
                        item->node->box.margin.top = freeCross / 2.0f;
                        item->node->box.margin.bottom = freeCross / 2.0f;
                    } else if (topAuto) {
                        item->node->box.margin.top = freeCross;
                    } else {
                        item->node->box.margin.bottom = freeCross;
                    }
                } else {
                    bool leftAuto = (styleVal(item->node, Prop::MarginLeft) == "auto");
                    bool rightAuto = (styleVal(item->node, Prop::MarginRight) == "auto");
                    if (leftAuto && rightAuto) {
                        item->node->box.margin.left = freeCross / 2.0f;
                        item->node->box.margin.right = freeCross / 2.0f;
                    } else if (leftAuto) {
                        item->node->box.margin.left = freeCross;
                    } else {
                        item->node->box.margin.right = freeCross;
                    }
                }
                // Recalculate crossSize with resolved margins
                if (isRow) {
                    item->crossSize = item->node->box.contentRect.height +
                        item->node->box.padding.top + item->node->box.padding.bottom +
                        item->node->box.border.top + item->node->box.border.bottom +
                        item->node->box.margin.top + item->node->box.margin.bottom;
                } else {
                    item->crossSize = item->node->box.contentRect.width +
                        item->node->box.padding.left + item->node->box.padding.right +
                        item->node->box.border.left + item->node->box.border.right +
                        item->node->box.margin.left + item->node->box.margin.right;
                }
                crossPos = crossCursor;
            } else if (align == "baseline" && isRow) {
                // Baseline alignment: each item's first baseline below its
                // outer top edge (flexItemBaseline), lined up on the line's
                // lowest.
                auto itemBaselineOf = [&](auto* it) -> float {
                    return flexItemBaseline(node, it->node, fontSize, metrics);
                };
                float itemBaseline = itemBaselineOf(item);

                // Find max baseline in this line for baseline-aligned items
                float maxBaseline = 0;
                for (auto* li : line.items)
                    if (itemAlignment(li->node).at == "baseline" && !hasAutoMargin(li->node)) maxBaseline = std::max(maxBaseline, itemBaselineOf(li));
                crossPos = crossCursor + (maxBaseline - itemBaseline);
            } else if (align == "center") {
                crossPos = crossCursor + (line.crossSize - item->crossSize) / 2.0f;
            } else if (align == "flex-end") {
                crossPos = crossCursor + line.crossSize - item->crossSize;
            } else if (align == "stretch" || align == "normal") {
                // Stretch to fill line cross size (only if no explicit cross dimension)
                if (isRow) {
                    if (item->node->isTextNode() || flexItemStretches(item->node, alignItems, isRow)) {
                        const auto& ib = item->node->box;
                        const float vExtra = ib.padding.top + ib.padding.bottom +
                                             ib.border.top + ib.border.bottom;
                        float stretchCross = line.crossSize -
                            ib.margin.top - ib.margin.bottom - vExtra;
                        if (!item->node->isTextNode())
                            stretchCross = clampFlexCross(item->node, stretchCross, isRow, definiteHeight, vExtra, fontSize);
                        if (stretchCross <= 0 && !item->node->isTextNode()) {
                            relayoutStretchedRowItem(item, 0.0f, vExtra, metrics);
                            item->node->box.contentRect.height = 0.0f;
                        }
                        if (stretchCross > 0) {
                            // A text item has no content box to lay out again (and
                            // that would drop the lines it wrapped into).
                            if (!item->node->isTextNode())
                                relayoutStretchedRowItem(item, stretchCross, vExtra, metrics);
                            item->node->box.contentRect.height = stretchCross;
                        }
                    }
                } else {
                    const std::string& w = styleVal(item->node, Prop::Width);
                    // (A text item's line keeps its width beside the far edge.)
                    if ((w == "auto" || w.empty()) && !(crossFlips && item->node->isTextNode())) {
                        float stretchCross = line.crossSize -
                            item->node->box.margin.left - item->node->box.margin.right -
                            item->node->box.padding.left - item->node->box.padding.right -
                            item->node->box.border.left - item->node->box.border.right;
                        if (!item->node->isTextNode()) {
                            const float edges = item->node->box.padding.left + item->node->box.padding.right +
                                                item->node->box.border.left + item->node->box.border.right;
                            stretchCross = clampFlexCross(item->node, stretchCross, isRow, containerMain, edges, fontSize);
                            if (isWrap && stretchCross > 0) relayoutStretchedColumnItem(item, stretchCross, metrics);
                        }
                        if (stretchCross > 0) item->node->box.contentRect.width = stretchCross;
                    }
                }
                crossPos = crossCursor;
                if (crossFlips) {
                    // One held short of the line stands at the edge it starts from.
                    const LayoutBox& ib = item->node->box;
                    crossPos += line.crossSize - (isRow ? ib.fullHeight() + ib.margin.top + ib.margin.bottom
                                                        : ib.fullWidth() + ib.margin.left + ib.margin.right);
                }
            }
            // Baseline-aligned items of a column stand side by side, together at
            // the edge their line starts from.
            else if (!isRow && crossFlips && isBaseline(item->node)) {
                float widest = 0.0f;
                for (auto* li : line.items)
                    if (isBaseline(li->node)) widest = std::max(widest, li->crossSize);
                crossPos = crossCursor + line.crossSize - widest;
            }
            // else flex-start (default): crossPos stays at crossCursor

            maxCrossExtent = std::max(maxCrossExtent, crossPos + item->crossSize);

            // Set position (margins are added to contentRect below, advance
            // cursor by outer size = finalMain + margins)
            float marginM = itemMarginMain(*item);
            float outerMain = item->finalMain + marginM;
            float mainPos;
            if (isReverse) {
                mainCursor -= outerMain;
                mainPos = mainCursor;
                if (i + 1 < line.items.size()) mainCursor -= gap;
            } else {
                mainPos = mainCursor;
                mainCursor += outerMain;
                if (i + 1 < line.items.size()) mainCursor += gap;
            }

            if (isRow) {
                item->node->box.contentRect.x = mainPos +
                    item->node->box.margin.left + item->node->box.padding.left + item->node->box.border.left;
                item->node->box.contentRect.y = crossPos +
                    item->node->box.margin.top + item->node->box.padding.top + item->node->box.border.top;
            } else {
                item->node->box.contentRect.y = mainPos +
                    item->node->box.margin.top + item->node->box.padding.top + item->node->box.border.top;
                item->node->box.contentRect.x = crossPos +
                    item->node->box.margin.left + item->node->box.padding.left + item->node->box.border.left;
            }
            if (item->node->isTextNode()) offsetFlexTextRuns(item->node);

            // Apply position: relative offset (not sticky's: block.cpp)
            const std::string& childPos = styleVal(item->node, Prop::Position);
            if (childPos == "relative") {
                const RelativeShift d =
                    relativeShift(item->node, containerMain, definiteHeight > 0 ? definiteHeight : -1.0f, fontSize);
                item->node->box.contentRect.x += d.x;
                item->node->box.contentRect.y += d.y;
            }
        }

        // The extent the line covers from the main-start edge. A reversed
        // line runs back from the main-end, so its cursor finishes at the
        // start of what it covers: the extent is what lies past it. Taking
        // the cursor itself made every auto-height column-reverse container
        // zero tall.
        const float lineExtent = isReverse ? mainAvailable - mainCursor : mainCursor;
        if (lineExtent > maxMainExtent) maxMainExtent = lineExtent;
        crossCursor += line.crossSize + crossGapAdjusted;
    }

    // The container's first baseline (CSS Flexbox §8.5), below its content
    // top: the first line's baseline-aligned item's if one is, else its first
    // item's. Recorded, an inline-flex box sits on the line's baseline by its
    // text, as an inline-block does; unrecorded, its bottom edge sat there,
    // lifting a chip's text a line-height above the words beside it.
    node->box.baselineOffset = kNoBaseline;
    node->box.firstBaselineOffset = kNoBaseline;
    if (!lines.empty() && !lines.front().items.empty()) {
        auto* first = lines.front().items.front();
        if (isRow) {
            for (auto* li : lines.front().items)
                if (itemAlignment(li->node).at == "baseline") { first = li; break; }
        }
        const auto& fb = first->node->box;
        // (Where it stands in the flow, whatever position: relative moved it by.)
        float moved = 0.0f;
        if (!first->node->isTextNode() && styleVal(first->node, Prop::Position) == "relative")
            moved = relativeShift(first->node, containerMain, definiteHeight > 0 ? definiteHeight : -1.0f, fontSize).y;
        float b = fb.contentRect.y - moved - fb.padding.top - fb.border.top - fb.margin.top +
                  flexItemBaseline(node, first->node, fontSize, metrics);
        node->box.baselineOffset = node->box.firstBaselineOffset = b;
    }

    // Set container dimensions
    node->box.contentRect.width = containerMain;

    if (setHeight >= 0) {
        node->box.contentRect.height = ratioGrows ? std::max(setHeight, isRow ? crossAvailable : maxMainExtent) : setHeight;
    } else {
        // For row flex, height = cross extent. For column flex, height = main extent.
        if (isRow) {
            node->box.contentRect.height = crossCursor > 0 ? crossCursor - crossGapAdjusted : 0;
        } else {
            node->box.contentRect.height = maxMainExtent;
        }
    }

    // Store natural height before clamping (for scroll extent calculation).
    // For row flex, natural height = cross extent. For column flex, natural height = main extent.
    float naturalH;
    if (isRow) {
        // Items taller than a line held to the container's height reach past it.
        naturalH = std::max(maxCrossExtent, crossCursor > 0 ? crossCursor - crossGapAdjusted : 0.0f);
    } else {
        naturalH = maxMainExtent;
    }
    applyCalcSizeHeight(node, fontSize);
    node->box.flowHeight = contentsH;
    node->box.naturalHeight = std::max(naturalH, node->box.contentRect.height);
    node->box.contentRect.height = clampHeight(node->box.contentRect.height);
    applyCalcSizeLimits(node, naturalH, fontSize);
}

} // namespace htmlayout::layout
