#include "layout/flex_items.h"
#include "layout/formatting_context.h"
#include "layout/block_internal.h"
#include "layout/replaced_size.h"
#include "layout/text.h"
#include "layout/style_util.h"
#include "layout/style_cache.h"
#include <algorithm>
#include <climits>
#include <cmath>
#include <numeric>

namespace htmlayout::layout {

using layout::styleVal;

namespace {

float resolveFlexDim(const std::string& value, float available, float fontSize) {
    if (value.empty() || value == "auto" || value == "none" || isIntrinsicSizingKeyword(value)) return -1.0f;
    return resolveLength(value, available, fontSize);
}

// The flex base size of a replaced item with a ratio whose main size is auto
// (CSS Flexbox §9.2 step 3B): its cross size through the ratio where that is
// definite, stretched in a single line included, else its natural size within
// the cross limits. An automatic minimum is the same size.
void sizeMediaItem(LayoutNode* container, FlexItem& item, bool isRow, float ratio, float mainAvailable,
                   float crossAvailable, float fontSize, bool minMainAuto) {
    LayoutNode* n = item.node;
    const Edges pad = resolveEdges(n, kPaddingProps, mainAvailable, fontSize);
    const Edges bor = resolveBorders(n, mainAvailable, fontSize);
    const Edges& margin = n->box.margin;
    const float edgesH = pad.left + pad.right + bor.left + bor.right;
    const float edgesV = pad.top + pad.bottom + bor.top + bor.bottom;
    const float edgesCross = isRow ? edgesV : edgesH, edgesMain = isRow ? edgesH : edgesV;
    const bool borderBox = styleVal(n, Prop::BoxSizing) == "border-box";
    const auto cross = [&](Prop p) {
        const std::string& v = styleVal(n, p);
        if (crossAvailable <= 0.0f && v.find('%') != std::string::npos) return -1.0f;
        const float px = resolveFlexDim(v, crossAvailable, fontSize);
        return borderBox && px >= 0 ? std::max(0.0f, px - edgesCross) : px;
    };
    const float lo = std::max(0.0f, cross(isRow ? Prop::MinHeight : Prop::MinWidth));
    float hi = cross(isRow ? Prop::MaxHeight : Prop::MaxWidth);
    if (hi >= 0) hi = std::max(hi, lo);

    float size = cross(isRow ? Prop::Height : Prop::Width);
    if (size < 0 && crossAvailable > 0) {
        const std::string& self = styleVal(n, Prop::AlignSelf);
        const std::string& align = self.empty() || self == "auto" ? styleVal(container, Prop::AlignItems) : self;
        const std::string& wrap = styleVal(container, Prop::FlexWrap);
        const bool autoMargin = styleVal(n, isRow ? Prop::MarginTop : Prop::MarginLeft) == "auto" ||
                                styleVal(n, isRow ? Prop::MarginBottom : Prop::MarginRight) == "auto";
        if (!autoMargin && (align.empty() || align == "normal" || align == "stretch") &&
            (wrap.empty() || wrap == "nowrap")) {
            const float margins = isRow ? margin.top + margin.bottom : margin.left + margin.right;
            size = std::max(0.0f, crossAvailable - margins - edgesCross);
        }
    }
    if (size < 0) {
        float w = 0, h = 0;
        n->intrinsicSize(w, h, isRow ? mainAvailable : crossAvailable);
        size = isRow ? w / ratio : w;
    }
    if (hi >= 0) size = std::min(size, hi);
    size = std::max(size, lo);
    item.flexBasis = (isRow ? size * ratio : size / ratio) + edgesMain;
    if (!minMainAuto) return;
    item.colAutoMinPending = false;
    item.minMain = item.maxMain >= 0 ? std::min(item.flexBasis, item.maxMain) : item.flexBasis;
}

} // namespace

bool flexItemStretches(const LayoutNode* item, const std::string& alignItems, bool isRow) {
    const std::string& size = styleVal(item, isRow ? Prop::Height : Prop::Width);
    if (!size.empty() && size != "auto" && !(isRow && isIndefiniteHeight(item, size))) return false;
    if (styleVal(item, isRow ? Prop::MarginTop : Prop::MarginLeft) == "auto" ||
        styleVal(item, isRow ? Prop::MarginBottom : Prop::MarginRight) == "auto")
        return false;
    const std::string& self = styleVal(item, Prop::AlignSelf);
    const std::string& align = self.empty() || self == "auto" ? alignItems : self;
    return align.empty() || align == "normal" || align == "stretch";
}

float clampFlexCross(const LayoutNode* item, float size, bool isRow, float available, float edges, float fontSize) {
    const bool borderBox = styleVal(item, Prop::BoxSizing) == "border-box";
    if (const float own = resolveLength(styleVal(item, Prop::FontSize), fontSize, fontSize); own > 0) fontSize = own;
    const auto limit = [&](Prop p) {
        const std::string& v = styleVal(item, p);
        if (available <= 0 && v.find('%') != std::string::npos) return -1.0f;
        const float px = resolveFlexDim(v, available, fontSize);
        return borderBox && px >= 0 ? std::max(0.0f, px - edges) : px;
    };
    const float hi = limit(isRow ? Prop::MaxHeight : Prop::MaxWidth), lo = limit(isRow ? Prop::MinHeight : Prop::MinWidth);
    if (hi >= 0) size = std::min(size, hi);
    return lo >= 0 ? std::max(size, lo) : size;
}

// CSS Flexbox §9.4 step 11: a stretched item's used cross size is definite,
// and its contents are laid out again against it — so a `flex: 1` or `1fr`
// inside a card stretched to a taller neighbour fills the card. Row flex
// only (the cross size is the height).
void relayoutStretchedRowItem(FlexItem* item, float stretchCross, float vExtra,
                              TextMetrics& metrics) {
    LayoutNode* n = item->node;
    if (item->preStretched) return;
    const float naturalH = item->crossSize - n->box.margin.top - n->box.margin.bottom - vExtra;
    const bool grew = stretchCross > naturalH + 0.01f;
    const bool reused = n->lastLayoutPass != currentLayoutPass();
    if (!grew && !reused) return;
    const float contentW = n->box.contentRect.width;
    const float availW = item->finalMain;
    n->availableHeight = stretchCross + vExtra;
    n->overrideContentWidth = contentW;
    if (beginLayoutNode(n, availW)) {
        n->box.contentRect.height = stretchCross;
        layoutNode(n, availW, metrics);
    }
    n->overrideContentWidth = -1.0f;
    n->box.contentRect.width = contentW;
}

void relayoutStretchedColumnItem(FlexItem* item, float width, TextMetrics& metrics) {
    LayoutNode* n = item->node;
    if (n->box.contentRect.width == width) return;
    const float height = n->box.contentRect.height;
    const float outer = width + n->box.padding.left + n->box.padding.right + n->box.border.left + n->box.border.right;
    n->overrideContentWidth = width;
    if (beginLayoutNode(n, outer)) {
        n->box.contentRect.height = height;
        layoutNode(n, outer, metrics);
    }
    n->overrideContentWidth = -1.0f;
    n->box.contentRect.width = width;
    n->box.contentRect.height = height;
}

std::vector<FlexLine> breakFlexLines(std::vector<FlexItem>& items, float room, float gapMain, bool isRow, bool balance) {
    const auto breakAt = [&](float limit) {
        std::vector<FlexLine> lines;
        for (auto& item : items) {
            const float outer = item.hypotheticalMain + flexItemMarginMain(item, isRow);
            // A shrink-to-fit container is sized to the sum of these same
            // items, added up in another order; a last-bit difference must not
            // break the line (see kFitSlack).
            const bool fits = !lines.empty() &&
                              (limit < 0 || lines.back().mainSize + gapMain + outer <= limit + kFitSlack);
            if (!fits) lines.emplace_back();
            FlexLine& line = lines.back();
            line.mainSize += outer + (line.items.empty() ? 0.0f : gapMain);
            line.items.push_back(&item);
        }
        return lines;
    };
    std::vector<FlexLine> lines = breakAt(room);
    if (!balance || room < 0 || lines.size() < 2) return lines;
    float lo = 0, hi = room;
    for (int i = 0; i < 24 && hi - lo > 0.01f; ++i) {
        const float mid = (lo + hi) * 0.5f;
        if (breakAt(mid).size() <= lines.size()) hi = mid;
        else lo = mid;
    }
    return breakAt(hi);
}

std::string collapsedFlexLineText(std::string_view text, const std::string& whiteSpace) {
    if (whiteSpace == "pre" || whiteSpace == "pre-wrap" || whiteSpace == "break-spaces")
        return std::string(text);
    const bool keepNewlines = whiteSpace == "pre-line";
    std::string out;
    out.reserve(text.size());
    bool space = false;
    for (char ch : text) {
        const bool nl = ch == '\n' || ch == '\r';
        if (nl && keepNewlines) {
            while (!out.empty() && out.back() == ' ') out.pop_back();
            out += '\n';
            space = false;
            continue;
        }
        if (nl || std::isspace(static_cast<unsigned char>(ch))) {
            space = true;
            continue;
        }
        if (space && !out.empty() && out.back() != '\n') out += ' ';
        space = false;
        out += ch;
    }
    return out;
}

bool measureTextItem(LayoutNode* container, LayoutNode* text, float fontSize,
                     TextMetrics& metrics, float* widestWord) {
    const std::string_view content = text->textContent();
    if (std::all_of(content.begin(), content.end(),
                    [](char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; }))
        return false;
    const std::string& fontFamily = styleVal(container, Prop::FontFamily);
    const std::string& fontWeight = styleVal(container, Prop::FontWeight);
    FontFeatureScope features(metrics, fontFeaturesOf(container));
    const std::string shaped = applyTextTransform(
        collapsedFlexLineText(content, styleVal(container, Prop::WhiteSpace)),
        styleVal(container, Prop::TextTransform));
    text->box.contentRect.width = metrics.measureWidth(shaped, fontFamily, fontSize, fontWeight);
    text->box.contentRect.height = metrics.lineHeight(fontFamily, fontSize, fontWeight);
    if (!widestWord) return true;
    *widestWord = 0.0f;
    std::string word;
    for (size_t i = 0; i <= shaped.size(); i++) {
        const char c = i < shaped.size() ? shaped[i] : ' ';
        if (!std::isspace(static_cast<unsigned char>(c))) {
            word += c;
        } else if (!word.empty()) {
            *widestWord = std::max(*widestWord, metrics.measureWidth(word, fontFamily, fontSize, fontWeight));
            word.clear();
        }
    }
    return true;
}

float wrapFlexTextItem(LayoutNode* container, LayoutNode* text, float width, float natural,
                       float fontSize, TextMetrics& metrics) {
    auto& box = text->box;
    box.textRuns.clear();
    const std::string& ws = styleVal(container, Prop::WhiteSpace);
    const bool wraps = !(ws == "nowrap" || ws == "pre");
    const std::string& fontFamily = styleVal(container, Prop::FontFamily);
    const std::string& fontWeight = styleVal(container, Prop::FontWeight);
    // One line's height, as collectAndMeasureFlexItems measured it.
    const float lineH = metrics.lineHeight(fontFamily, fontSize, fontWeight);
    box.contentRect.width = width;
    box.contentRect.height = lineH;
    if (!wraps || width + kFitSlack >= natural || width <= 0) return lineH;
    FontFeatureScope features(metrics, fontFeaturesOf(container));
    const std::string shaped = applyTextTransform(collapsedFlexLineText(text->textContent(), ws),
                                                  styleVal(container, Prop::TextTransform));
    const auto lines = breakTextIntoRuns(shaped, width, fontFamily, fontSize, fontWeight, ws, metrics,
                                         styleVal(container, Prop::OverflowWrap),
                                         styleVal(container, Prop::WordBreak));
    if (lines.size() <= 1) return lineH;
    float y = 0;
    for (const auto& l : lines) {
        PlacedTextRun r;
        r.srcStart = l.srcStart;
        r.srcEnd = l.srcEnd;
        r.x = 0;
        r.y = y;
        r.width = l.width;
        r.height = lineH;
        r.text = l.text;
        box.textRuns.push_back(std::move(r));
        y += lineH;
    }
    box.contentRect.height = y;
    return y;
}

void offsetFlexTextRuns(LayoutNode* text) {
    auto& box = text->box;
    for (auto& r : box.textRuns) {
        r.x += box.contentRect.x;
        r.y += box.contentRect.y;
    }
}

float flexItemBaseline(LayoutNode* container, LayoutNode* n, float fontSize, TextMetrics& metrics) {
    float top = n->box.margin.top + n->box.border.top + n->box.padding.top;
    if (n->box.firstBaselineOffset >= 0) return top + n->box.firstBaselineOffset;
    if (n->box.baselineOffset >= 0) return top + n->box.baselineOffset;
    LayoutNode* sn = n->isTextNode() ? container : n;
    float fs = resolveLength(styleVal(sn, Prop::FontSize), fontSize, fontSize);
    if (fs <= 0) fs = fontSize;
    const std::string& fam = styleVal(sn, Prop::FontFamily);
    const std::string& wt  = styleVal(sn, Prop::FontWeight);
    float lh  = resolveLineHeight(styleVal(sn, Prop::LineHeight), fs, fam, wt, metrics);
    float nat = metrics.naturalHeight(fam, fs, wt);
    float asc = metrics.ascent(fam, fs, wt);
    return top + std::floor((lh - nat) * 0.5f) + asc;
}

void collectAndMeasureFlexItems(LayoutNode* node, bool isRow, float fontSize,
                                float containerMain, float mainAvailable,
                                float childAvailableHeight, bool columnAutoHeight,
                                TextMetrics& metrics, std::vector<FlexItem>& items) {
    const LayoutNode* legend = fieldsetLegendOf(node);
    for (auto* child : getLayoutChildren(node)) {
        if (child == legend) continue;
        if (child->isTextNode()) {
            float widestWord = 0.0f;
            if (!measureTextItem(node, child, fontSize, metrics, isRow ? &widestWord : nullptr)) continue;

            FlexItem item;
            item.node = child;
            item.flexGrow = 0;
            item.flexShrink = 1;
            item.flexBasis = isRow ? child->box.contentRect.width : child->box.contentRect.height;
            item.minMain = widestWord;
            item.maxMain = -1;
            item.order = 0;
            items.push_back(item);
            continue;
        }
        child->viewportHeight = node->viewportHeight;
        child->availableHeight = childAvailableHeight;
        auto& cs = child->computedStyle();
        if (styleVal(child, Prop::Display) == "none") {
            clearHiddenBox(child);
            continue;
        }
        const std::string& childPos = styleVal(child, Prop::Position);
        if (childPos == "absolute" || childPos == "fixed") continue;

        FlexItem item;
        item.node = child;
        float childFontSize = resolveLength(styleVal(child, Prop::FontSize), fontSize, fontSize);
        if (childFontSize <= 0) childFontSize = fontSize;

        item.flexGrow = resolveLength(styleVal(child, Prop::FlexGrow), 0, childFontSize);
        item.flexShrink = resolveLength(styleVal(child, Prop::FlexShrink), 0, childFontSize);
        if (item.flexShrink < 0) item.flexShrink = 1.0f;
        const float rawOrder = resolveLength(styleVal(child, Prop::Order), 0, childFontSize);
        if (!std::isfinite(rawOrder)) item.order = 0;
        else if (rawOrder > static_cast<float>(INT_MAX / 2)) item.order = INT_MAX / 2;
        else if (rawOrder < static_cast<float>(INT_MIN / 2)) item.order = INT_MIN / 2;
        else item.order = static_cast<int>(rawOrder);

        child->box.margin = resolveEdges(child, kMarginProps, containerMain, childFontSize);

        const std::string& basis = styleVal(child, Prop::FlexBasis);
        bool basisFromMainDim = false;
        if (basis == "auto" || basis.empty()) {
            float dim = resolveFlexDim(styleVal(child, isRow ? Prop::Width : Prop::Height),
                                       mainAvailable, childFontSize);
            item.flexBasis = dim >= 0 ? dim : -1.0f;
            basisFromMainDim = (dim >= 0);
        } else {
            item.flexBasis = resolveLength(basis, mainAvailable, childFontSize);
            basisFromMainDim = (item.flexBasis >= 0);
        }
        float contentBoxEdges = 0;
        if (styleVal(child, Prop::BoxSizing) != "border-box") {
            float& edges = contentBoxEdges;
            if (isRow) {
                edges += resolveLength(styleVal(child, Prop::PaddingLeft), mainAvailable, childFontSize) +
                         resolveLength(styleVal(child, Prop::PaddingRight), mainAvailable, childFontSize);
                if (styleVal(child, Prop::BorderLeftStyle) != "none")
                    edges += resolveLength(styleVal(child, Prop::BorderLeftWidth), mainAvailable, childFontSize);
                if (styleVal(child, Prop::BorderRightStyle) != "none")
                    edges += resolveLength(styleVal(child, Prop::BorderRightWidth), mainAvailable, childFontSize);
            } else {
                edges += resolveLength(styleVal(child, Prop::PaddingTop), mainAvailable, childFontSize) +
                         resolveLength(styleVal(child, Prop::PaddingBottom), mainAvailable, childFontSize);
                if (styleVal(child, Prop::BorderTopStyle) != "none")
                    edges += resolveLength(styleVal(child, Prop::BorderTopWidth), mainAvailable, childFontSize);
                if (styleVal(child, Prop::BorderBottomStyle) != "none")
                    edges += resolveLength(styleVal(child, Prop::BorderBottomWidth), mainAvailable, childFontSize);
            }
        }
        if (basisFromMainDim) item.flexBasis += contentBoxEdges;

        const std::string& minMainVal =
            styleVal(child, isRow ? Prop::MinWidth : Prop::MinHeight);
        bool minMainAuto = (minMainVal == "auto" || minMainVal.empty());
        if (isRow) {
            item.minMain = minMainAuto ? -1.0f : resolveFlexDim(minMainVal, mainAvailable, childFontSize);
            item.maxMain = resolveFlexDim(styleVal(child, Prop::MaxWidth), mainAvailable, childFontSize);
        } else {
            item.minMain = minMainAuto ? -1.0f : resolveFlexDim(minMainVal, mainAvailable, childFontSize);
            item.maxMain = resolveFlexDim(styleVal(child, Prop::MaxHeight), mainAvailable, childFontSize);
        }
        if (item.minMain >= 0) item.minMain += contentBoxEdges;
        if (item.maxMain >= 0) item.maxMain += contentBoxEdges;
        // `min-width: min-content | max-content | fit-content` on a row item:
        // the floor is its content's own width (fit-content's floor is its
        // min-content), plus padding and border. resolveLength reads a keyword
        // as 0, which let `flex: 1 1 0` squeeze a button's label under its edge.
        if (isRow && isIntrinsicSizingKeyword(minMainVal)) {
            float content = minMainVal == "max-content" ? computeMaxContentWidth(item.node, metrics)
                                                        : computeMinContentWidth(item.node, metrics);
            float ph = resolveLength(styleVal(child, Prop::PaddingLeft), mainAvailable, childFontSize) +
                       resolveLength(styleVal(child, Prop::PaddingRight), mainAvailable, childFontSize);
            Edges bEdges = resolveBorders(item.node, mainAvailable, childFontSize);
            item.minMain = content + ph + bEdges.left + bEdges.right;
            if (item.maxMain >= 0 && item.minMain > item.maxMain) item.minMain = item.maxMain;
        }
        if (minMainAuto && isRow) {
            const std::string& overflow = styleVal(child, Prop::OverflowX);
            if (overflow == "visible" || overflow.empty()) {
                float minContent = computeMinContentWidth(item.node, metrics);
                float ph = resolveLength(styleVal(child, Prop::PaddingLeft), mainAvailable, childFontSize) +
                           resolveLength(styleVal(child, Prop::PaddingRight), mainAvailable, childFontSize);
                Edges bEdges = resolveBorders(item.node, mainAvailable, childFontSize);
                float bh = bEdges.left + bEdges.right;
                item.minMain = minContent + ph + bh;
                const std::string& wProp = styleVal(child, Prop::Width);
                if (!isIntrinsicSizingKeyword(wProp)) {
                    float specMain = resolveFlexDim(wProp, mainAvailable, childFontSize);
                    if (specMain >= 0) {
                        if (styleVal(child, Prop::BoxSizing) != "border-box")
                            specMain += ph + bh;
                        if (item.minMain > specMain) item.minMain = specMain;
                    }
                }
                if (item.maxMain >= 0 && item.minMain > item.maxMain)
                    item.minMain = item.maxMain;
            }
        } else if (minMainAuto && !isRow) {
            const std::string& overflow = styleVal(child, Prop::OverflowY);
            if (overflow == "visible" || overflow.empty())
                item.colAutoMinPending = true;
        }
        if (item.minMain < 0) item.minMain = 0;
        if (item.flexBasis < 0) {
            if (const float ratio = replacedRatio(child); ratio > 0) {
                const float cross = !isRow ? containerMain
                    : childAvailableHeight > 0 ? childAvailableHeight : node->box.contentRect.height;
                sizeMediaItem(node, item, isRow, ratio, mainAvailable, cross, childFontSize, minMainAuto);
            }
        }

        items.push_back(item);
    }

    std::stable_sort(items.begin(), items.end(),
        [](const FlexItem& a, const FlexItem& b) { return a.order < b.order; });

    auto measureOuterMain = [&](FlexItem& item) -> float {
        if (item.node->box.dirty || !(item.node->measuredAtW == containerMain) ||
            !(item.node->cachedAvailHeight == item.node->availableHeight)) {
            layoutNode(item.node, containerMain, metrics);
            item.node->measuredAtW = containerMain;
            item.node->measuredOuterMain =
                item.node->box.contentRect.height +
                item.node->box.padding.top + item.node->box.padding.bottom +
                item.node->box.border.top + item.node->box.border.bottom;
        }
        return item.node->measuredOuterMain;
    };

    for (auto& item : items) {
        if (item.flexBasis >= 0) {
            item.hypotheticalMain = item.flexBasis;
            if (columnAutoHeight && item.flexGrow > 0 && !item.node->isTextNode()) {
                item.contentMain = measureOuterMain(item);
                if (item.maxMain >= 0 && item.contentMain > item.maxMain)
                    item.contentMain = item.maxMain;
            }
            if (item.hypotheticalMain == 0 && !item.node->isTextNode()) {
                auto& cs = item.node->computedStyle();
                if (styleVal(item.node, Prop::BoxSizing) == "border-box") {
                    float childFontSize = resolveLength(styleVal(item.node, Prop::FontSize), fontSize, fontSize);
                    if (childFontSize <= 0) childFontSize = fontSize;
                    float edges = 0;
                    if (isRow) {
                        edges += resolveLength(styleVal(item.node, Prop::PaddingLeft), mainAvailable, childFontSize) +
                                 resolveLength(styleVal(item.node, Prop::PaddingRight), mainAvailable, childFontSize);
                        if (styleVal(item.node, Prop::BorderLeftStyle) != "none")
                            edges += resolveLength(styleVal(item.node, Prop::BorderLeftWidth), mainAvailable, childFontSize);
                        if (styleVal(item.node, Prop::BorderRightStyle) != "none")
                            edges += resolveLength(styleVal(item.node, Prop::BorderRightWidth), mainAvailable, childFontSize);
                    } else {
                        edges += resolveLength(styleVal(item.node, Prop::PaddingTop), mainAvailable, childFontSize) +
                                 resolveLength(styleVal(item.node, Prop::PaddingBottom), mainAvailable, childFontSize);
                        if (styleVal(item.node, Prop::BorderTopStyle) != "none")
                            edges += resolveLength(styleVal(item.node, Prop::BorderTopWidth), mainAvailable, childFontSize);
                        if (styleVal(item.node, Prop::BorderBottomStyle) != "none")
                            edges += resolveLength(styleVal(item.node, Prop::BorderBottomWidth), mainAvailable, childFontSize);
                    }
                    item.hypotheticalMain = edges;
                }
            }
        } else {
            if (isRow) {
                float intrinsic = computeMaxContentWidth(item.node, metrics);
                auto& cs = item.node->computedStyle();
                float childFontSize = resolveLength(styleVal(item.node, Prop::FontSize), fontSize, fontSize);
                if (childFontSize <= 0) childFontSize = fontSize;
                float ph = resolveLength(styleVal(item.node, Prop::PaddingLeft), mainAvailable, childFontSize) +
                           resolveLength(styleVal(item.node, Prop::PaddingRight), mainAvailable, childFontSize);
                Edges bEdges = resolveBorders(item.node, mainAvailable, childFontSize);
                float bh = bEdges.left + bEdges.right;
                item.hypotheticalMain = intrinsic + ph + bh;
                if (item.hypotheticalMain > mainAvailable)
                    item.hypotheticalMain = mainAvailable;
                if (item.node->box.dirty || std::isnan(item.node->cachedAvailWidth))
                    layoutNode(item.node, item.hypotheticalMain, metrics);
            } else {
                item.hypotheticalMain = measureOuterMain(item);
                if (item.colAutoMinPending && item.hypotheticalMain > item.minMain) {
                    item.minMain = item.hypotheticalMain;
                    if (item.maxMain >= 0 && item.minMain > item.maxMain)
                        item.minMain = item.maxMain;
                }
            }
        }
        item.baseMain = item.hypotheticalMain;
        if (item.maxMain >= 0 && item.hypotheticalMain > item.maxMain)
            item.hypotheticalMain = item.maxMain;
        if (item.hypotheticalMain < item.minMain)
            item.hypotheticalMain = item.minMain;
    }
}

void resolveFlexibleLineLengths(FlexLine& line, float mainAvailable, float gapMain, bool isRow) {
    float totalHypothetical = 0;
    float totalMargins = 0;
    float totalGaps = (line.items.size() > 1) ? gapMain * (line.items.size() - 1) : 0;
    for (auto* item : line.items) {
        totalHypothetical += item->hypotheticalMain;
        totalMargins += flexItemMarginMain(*item, isRow);
    }

    bool growing = totalHypothetical + totalMargins + totalGaps < mainAvailable;

    for (auto* item : line.items) {
        item->finalMain = item->hypotheticalMain;
        float factor = growing ? item->flexGrow : item->flexShrink;
        item->frozen = (factor == 0) ||
            (growing && item->baseMain > item->hypotheticalMain) ||
            (!growing && item->baseMain < item->hypotheticalMain);
    }

    for (size_t iter = 0; iter <= line.items.size(); iter++) {
        float freeSpace = mainAvailable - totalMargins - totalGaps;
        float totalFactor = 0, totalScaled = 0;
        bool anyUnfrozen = false;
        for (auto* item : line.items) {
            if (item->frozen) {
                freeSpace -= item->finalMain;
            } else {
                freeSpace -= item->baseMain;
                totalFactor += growing ? item->flexGrow : item->flexShrink;
                totalScaled += item->flexShrink * item->baseMain;
                anyUnfrozen = true;
            }
        }
        if (!anyUnfrozen) break;

        float used = freeSpace;
        if (totalFactor > 0 && totalFactor < 1) used *= totalFactor;

        float totalViolation = 0;
        for (auto* item : line.items) {
            if (item->frozen) continue;
            float target = item->baseMain;
            if (growing) {
                if (used > 0 && totalFactor > 0)
                    target += used * (item->flexGrow / std::max(totalFactor, 1.0f));
            } else {
                if (used < 0 && totalScaled > 0)
                    target += used * ((item->flexShrink * item->baseMain) / totalScaled);
            }
            float clamped = target;
            if (item->maxMain >= 0 && clamped > item->maxMain) clamped = item->maxMain;
            if (clamped < item->minMain) clamped = item->minMain;
            if (clamped < 0) clamped = 0;
            item->finalMain = clamped;
            totalViolation += clamped - target;
        }

        if (totalViolation > 0.0001f) {
            for (auto* item : line.items)
                if (!item->frozen && item->finalMain > item->minMain - 0.0001f &&
                    item->finalMain <= item->minMain + 0.0001f)
                    item->frozen = true;
        } else if (totalViolation < -0.0001f) {
            for (auto* item : line.items)
                if (!item->frozen && item->maxMain >= 0 &&
                    item->finalMain >= item->maxMain - 0.0001f)
                    item->frozen = true;
        } else {
            break;
        }
    }
}

} // namespace htmlayout::layout
