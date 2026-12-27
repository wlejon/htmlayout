#include "layout/flex_items.h"
#include "layout/formatting_context.h"
#include "layout/block_internal.h"
#include "layout/line_edges.h"
#include "layout/replaced_size.h"
#include "layout/text.h"
#include "layout/text_breaks.h"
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

} // namespace

bool hasPercentHeightChild(LayoutNode* n) {
    if (const std::string& d = styleVal(n, Prop::Display); d.find("flex") != std::string::npos || d.find("grid") != std::string::npos)
        if (styleVal(n, Prop::RowGap).find('%') != std::string::npos) return true;
    for (const LayoutNode* child : getLayoutChildren(n)) {
        if (child->isTextNode()) continue;
        for (Prop p : {Prop::Height, Prop::MinHeight, Prop::MaxHeight})
            if (styleVal(child, p).find('%') != std::string::npos) return true;
        if (styleVal(child, Prop::Position) == "relative" && (styleVal(child, Prop::Top).find('%') != std::string::npos ||
                                                              styleVal(child, Prop::Bottom).find('%') != std::string::npos))
            return true;
    }
    return false;
}

bool flexItemStretches(const LayoutNode* item, const std::string& alignItems, bool isRow) {
    const std::string& size = styleVal(item, isRow ? Prop::Height : Prop::Width);
    if (!size.empty() && size != "auto") return false;   // (a percentage of an indefinite height too)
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
    // At its natural height its contents stand as they are, reused ones too
    // (they were laid out at it, or would not have been), but for percentages
    // of the height, which only now is one.
    if (std::abs(stretchCross - naturalH) <= 0.01f && !hasPercentHeightChild(n)) return;
    const float contentW = n->box.contentRect.width;
    const float availW = item->finalMain;
    // Its margins are the line's: its own layout would resolve the auto ones anew.
    const auto margin = n->box.margin;
    n->availableHeight = stretchCross + vExtra;
    n->overrideContentWidth = contentW;
    if (stretchCross <= 0.0f) n->overrideContentHeight = 0.0f;   // (0 in the box would say it has none)
    if (beginLayoutNode(n, availW)) {
        n->box.contentRect.height = stretchCross;
        layoutNode(n, availW, metrics);
        placeBlockContentAt(n, stretchCross);
    }
    n->overrideContentWidth = n->overrideContentHeight = -1.0f;
    n->box.contentRect.width = contentW;
    n->box.margin = margin;
}

void relayoutStretchedColumnItem(FlexItem* item, float width, TextMetrics& metrics) {
    LayoutNode* n = item->node;
    if (n->box.contentRect.width == width) return;
    const float height = n->box.contentRect.height;
    const auto margin = n->box.margin;
    const float outer = width + n->box.padding.left + n->box.padding.right + n->box.border.left + n->box.border.right;
    n->overrideContentWidth = width;
    if (const std::string& h = styleVal(n, Prop::Height); !h.empty() && h != "auto") n->overrideContentHeight = height;
    if (beginLayoutNode(n, outer)) {
        n->box.contentRect.height = item->asContents ? 0.0f : height;
        layoutNode(n, outer, metrics);
        placeBlockContentAt(n, height);
    }
    n->overrideContentWidth = n->overrideContentHeight = -1.0f;
    n->box.contentRect.width = width;
    n->box.contentRect.height = height;
    n->box.margin = margin;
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
    const std::string& transform = styleVal(container, Prop::TextTransform);
    const std::string shaped = applyTextTransform(
        collapsedFlexLineText(content, styleVal(container, Prop::WhiteSpace)), transform,
        transformContextOf(text, transform));
    const float letters = resolveLength(styleVal(container, Prop::LetterSpacing), 0, fontSize);
    const float words = resolveLength(styleVal(container, Prop::WordSpacing), 0, fontSize);
    const auto measure = [&](const std::string& s) {
        return measureRunWidth(s, fontFamily, fontSize, fontWeight, metrics, letters, words);
    };
    text->box.contentRect.width = measure(shaped);
    text->box.contentRect.height =
        resolveLineHeight(styleVal(container, Prop::LineHeight), fontSize, fontFamily, fontWeight, metrics);
    if (!widestWord) return true;
    *widestWord = 0.0f;
    std::string word;
    for (size_t i = 0; i <= shaped.size(); i++) {
        const char c = i < shaped.size() ? shaped[i] : ' ';
        if (!std::isspace(static_cast<unsigned char>(c))) {
            word += c;
        } else if (!word.empty()) {
            *widestWord = std::max(*widestWord, measure(word));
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
    // Each line is line-height high, the text in the middle of it.
    const float lineH = resolveLineHeight(styleVal(container, Prop::LineHeight), fontSize, fontFamily, fontWeight, metrics);
    const float textH = metrics.naturalHeight(fontFamily, fontSize, fontWeight);
    const float lead = std::floor((lineH - textH) * 0.5f);
    box.contentRect.width = width;
    box.contentRect.height = lineH;
    const bool whole = !wraps || width + kFitSlack >= natural || width <= 0;
    FontFeatureScope features(metrics, fontFeaturesOf(container));
    const std::string& transform = styleVal(container, Prop::TextTransform);
    const std::string shaped = applyTextTransform(collapsedFlexLineText(text->textContent(), ws), transform,
                                                  transformContextOf(text, transform));
    const auto lines = breakTextIntoRuns(shaped, whole ? std::max(width, natural) + 1.0f : width, fontFamily, fontSize, fontWeight, ws, metrics,
                                         styleVal(container, Prop::OverflowWrap),
                                         styleVal(container, Prop::WordBreak),
                                         resolveLength(styleVal(container, Prop::LetterSpacing), 0, fontSize),
                                         resolveLength(styleVal(container, Prop::WordSpacing), 0, fontSize));
    if (lines.empty()) return lineH;
    float y = 0;
    for (const auto& l : lines) {
        PlacedTextRun r;
        r.srcStart = l.srcStart;
        r.srcEnd = l.srcEnd;
        r.x = 0;
        r.y = y + lead;
        r.width = l.width;
        r.height = textH;
        r.text = l.text;
        box.textRuns.push_back(std::move(r));
        y += lineH;
    }
    box.contentRect.height = y;
    return y;
}

void offsetFlexTextRuns(const LayoutNode* container, LayoutNode* text) {
    auto& box = text->box;
    for (size_t i = 0; i < box.textRuns.size(); i++) {
        auto& r = box.textRuns[i];
        const float spare = std::max(0.0f, box.contentRect.width - r.width);
        const std::string align = spare > 0 ? lineAlignment(container, i + 1 == box.textRuns.size()) : "left";
        r.x += box.contentRect.x + (align == "center" ? spare * 0.5f : align == "right" ? spare : 0.0f);
        r.y += box.contentRect.y;
    }
}

float flexItemBaseline(LayoutNode* container, LayoutNode* n, float fontSize, TextMetrics& metrics) {
    float top = n->box.margin.top + n->box.border.top + n->box.padding.top;
    if (hasBaseline(n->box.firstBaselineOffset)) return top + n->box.firstBaselineOffset;
    // One with no line stands on its bottom edge.
    if (!n->isTextNode()) return top + n->box.contentRect.height + n->box.padding.bottom + n->box.border.bottom;
    LayoutNode* sn = container;
    float fs = resolveLength(styleVal(sn, Prop::FontSize), fontSize, fontSize);
    if (fs <= 0) fs = fontSize;
    const std::string& fam = styleVal(sn, Prop::FontFamily);
    const std::string& wt  = styleVal(sn, Prop::FontWeight);
    float lh  = resolveLineHeight(styleVal(sn, Prop::LineHeight), fs, fam, wt, metrics);
    float nat = metrics.naturalHeight(fam, fs, wt);
    float asc = metrics.ascent(fam, fs, wt);
    return top + std::floor((lh - nat) * 0.5f) + asc;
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
    // An item shrinks in proportion to its content size, and to no less than its
    // padding and border.
    const auto edges = [&](const FlexItem& item) { return isRow ? item.edgesH : item.edgesV; };
    const auto scaledShrink = [&](const FlexItem& item) {
        return item.flexShrink * std::max(0.0f, item.baseMain - edges(item));
    };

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
                totalScaled += scaledShrink(*item);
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
                    target += used * (scaledShrink(*item) / totalScaled);
            }
            float clamped = target;
            if (item->maxMain >= 0 && clamped > item->maxMain) clamped = item->maxMain;
            if (clamped < item->minMain) clamped = item->minMain;
            clamped = std::max(clamped, edges(*item));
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
