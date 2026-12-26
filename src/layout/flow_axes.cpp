#include "layout/flow_axes.h"
#include "layout/formatting_context.h"
#include "layout/replaced_size.h"
#include <algorithm>
#include <array>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace htmlayout::layout {

// What a box's flow wrote, kept while the box holds the page's coordinates.
struct FlowPlace {
    // The box itself, about its parent's contents.
    bool outside = false;
    FlowMode around = FlowMode::Horizontal;
    Rect content;
    Edges margin, padding, border;
    std::vector<Rect> runs;
    Rect shown;   // where it was put on the page last
    // What the box holds about its own contents.
    bool inside = false;
    float naturalHeight = 0.0f;
    std::vector<LayoutBox::PartBox> partBoxes;
    std::vector<Rect> fragments;
    std::vector<LayoutBox::LineBoxRecord> lineBoxes;
};

namespace {

// One tree at a time, as every pass global.
FlowMode g_flow = FlowMode::Horizontal;
bool g_inUse = false;
float g_pageWidth = 0.0f, g_pageHeight = 0.0f;

using PropTable = std::array<Prop, kPropCount>;

PropTable propTable(FlowMode m) {
    PropTable t{};
    for (size_t i = 0; i < kPropCount; ++i) t[i] = static_cast<Prop>(i);
    const auto put = [&t](Prop asked, Prop answer) { t[static_cast<size_t>(asked)] = answer; };
    const EdgeProps sides[] = {
        {Prop::Top, Prop::Right, Prop::Bottom, Prop::Left},
        kMarginProps,
        kPaddingProps,
        {Prop::BorderTopStyle, Prop::BorderRightStyle, Prop::BorderBottomStyle, Prop::BorderLeftStyle},
        {Prop::BorderTopWidth, Prop::BorderRightWidth, Prop::BorderBottomWidth, Prop::BorderLeftWidth},
    };
    for (const EdgeProps& s : sides) {
        const bool rl = m == FlowMode::VerticalRl, up = m == FlowMode::SidewaysLr;
        put(s.top, rl ? s.right : s.left);
        put(s.bottom, rl ? s.left : s.right);
        put(s.left, up ? s.bottom : s.top);
        put(s.right, up ? s.top : s.bottom);
    }
    const auto swap = [&put](Prop a, Prop b) {
        put(a, b);
        put(b, a);
    };
    swap(Prop::Width, Prop::Height);
    swap(Prop::MinWidth, Prop::MinHeight);
    swap(Prop::MaxWidth, Prop::MaxHeight);
    swap(Prop::OverflowX, Prop::OverflowY);
    swap(Prop::ContainIntrinsicWidth, Prop::ContainIntrinsicHeight);
    return t;
}

void setFlow(FlowMode m) {
    static const std::array<PropTable, 3> tables = {
        propTable(FlowMode::VerticalRl), propTable(FlowMode::VerticalLr), propTable(FlowMode::SidewaysLr)};
    g_flow = m;
    g_flowProps = isVertical(m) ? tables[static_cast<size_t>(m) - 1].data() : nullptr;
}

FlowMode parseFlow(const std::string& v) {
    if (v.empty() || v[0] == 'h') return FlowMode::Horizontal;
    if (v == "vertical-rl" || v == "sideways-rl" || v == "tb" || v == "tb-rl") return FlowMode::VerticalRl;
    if (v == "vertical-lr") return FlowMode::VerticalLr;
    if (v == "sideways-lr") return FlowMode::SidewaysLr;
    return FlowMode::Horizontal;
}

// By the style as it stands, with no projection built for the asking.
FlowMode styledFlow(const LayoutNode* node) {
    const auto& style = node->computedStyle();
    const auto it = style.find("writing-mode");
    return it == style.end() ? FlowMode::Horizontal : parseFlow(it->second);
}

bool isNamed(const LayoutNode* node, std::string_view lower) {
    const std::string_view tag = node->tagName();
    if (node->isTextNode() || tag.size() != lower.size()) return false;
    for (size_t i = 0; i < tag.size(); ++i) {
        const char c = tag[i];
        if ((c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c) != lower[i]) return false;
    }
    return true;
}

bool isOutOfFlow(const LayoutNode* node) {
    const std::string& pos = styleVal(node, Prop::Position);
    return pos == "absolute" || pos == "fixed";
}

bool sameRect(const Rect& a, const Rect& b) {
    return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}

FlowPlace& placeOf(LayoutNode* node) {
    if (!node->flowPlace) node->flowPlace = std::make_shared<FlowPlace>();
    return *node->flowPlace;
}

// The width an auto-width box takes among lines that run across its own: its
// contents', held to the room there is (§7.3). Negative where the box works out
// its width by itself or has one set.
float fittedWidth(LayoutNode* node, float available, TextMetrics& metrics) {
    const std::string& w = styleVal(node, Prop::Width);
    if (!w.empty() && w != "auto") return -1.0f;
    const std::string& display = styleVal(node, Prop::Display);
    if (display == "table" || display == "inline-table" || display == "inline-block" || display == "inline") return -1.0f;
    float nw = 0.0f, nh = 0.0f;
    if (node->intrinsicSize(nw, nh, 0.0f) || preferredRatio(node)) return -1.0f;

    float fontSize = resolveLength(styleVal(node, Prop::FontSize), 16.0f, 16.0f);
    if (fontSize <= 0.0f) fontSize = 16.0f;
    LayoutBox& b = node->box;
    const float basis = edgeBasis(node, available);
    b.margin = resolveEdges(node, kMarginProps, basis, fontSize);
    b.padding = resolveEdges(node, kPaddingProps, basis, fontSize);
    b.border = resolveBorders(node, basis, fontSize);
    const float room = available - b.margin.left - b.margin.right - b.padding.left - b.padding.right - b.border.left -
                       b.border.right;
    const float fit = std::min(computeMaxContentWidth(node, metrics),
                               std::max(computeMinContentWidth(node, metrics), std::max(0.0f, room)));
    return holdWidth(node, fit, available, fontSize, metrics);
}

} // namespace

FlowMode flowOf(const LayoutNode* node) {
    if (!node) return FlowMode::Horizontal;
    if (node->isTextNode()) return flowOf(node->parent());
    if (!node->parent()) {
        FlowMode m = styledFlow(node);
        if (isNamed(node, "html"))
            for (const LayoutNode* child : node->children())
                if (child && isNamed(child, "body")) {
                    m = styledFlow(child);
                    break;
                }
        if (isVertical(m)) g_inUse = true;
        return m;
    }
    const FlowMode m = parseFlow(styleVal(node, Prop::WritingMode));
    if (isVertical(m)) g_inUse = true;
    if (!g_inUse) return m;
    const std::string& display = styleVal(node, Prop::Display);
    if (display.starts_with("table-") && display != "table-cell" && display != "table-caption") return flowOf(node->parent());
    return m;
}

bool breaksFlow(const LayoutNode* node) {
    const LayoutNode* parent = node->parent();
    return parent && styledFlow(node) != styledFlow(parent);
}

bool flowsInUse() { return g_inUse; }
void setFlowsInUse(bool inUse) { g_inUse = inUse; }
void noteFlow() { g_inUse = true; }
FlowMode currentFlow() { return g_flow; }

FlowScope::FlowScope(FlowMode m) : prev_(g_flow) {
    if (m != prev_) setFlow(m);
}
FlowScope::~FlowScope() {
    if (g_flow != prev_) setFlow(prev_);
}

Rect toPage(FlowMode m, const Rect& r, float width, float height) {
    switch (m) {
        case FlowMode::VerticalRl: return {width - r.y - r.height, r.x, r.height, r.width};
        case FlowMode::VerticalLr: return {r.y, r.x, r.height, r.width};
        case FlowMode::SidewaysLr: return {r.y, height - r.x - r.width, r.height, r.width};
        default: return r;
    }
}

Rect fromPage(FlowMode m, const Rect& r, float width, float height) {
    switch (m) {
        case FlowMode::VerticalRl: return {r.y, width - r.x - r.width, r.height, r.width};
        case FlowMode::VerticalLr: return {r.y, r.x, r.height, r.width};
        case FlowMode::SidewaysLr: return {height - r.y - r.height, r.x, r.height, r.width};
        default: return r;
    }
}

// (Edges are top, right, bottom, left.)
Edges toPage(FlowMode m, const Edges& e) {
    switch (m) {
        case FlowMode::VerticalRl: return {e.left, e.top, e.right, e.bottom};
        case FlowMode::VerticalLr: return {e.left, e.bottom, e.right, e.top};
        case FlowMode::SidewaysLr: return {e.right, e.bottom, e.left, e.top};
        default: return e;
    }
}

Edges fromPage(FlowMode m, const Edges& e) {
    switch (m) {
        case FlowMode::VerticalRl: return {e.right, e.bottom, e.left, e.top};
        case FlowMode::VerticalLr: return {e.left, e.bottom, e.right, e.top};
        case FlowMode::SidewaysLr: return {e.left, e.top, e.right, e.bottom};
        default: return e;
    }
}

bool naturalSize(const LayoutNode* node, float& width, float& height, float maxWidth) {
    if (!isVertical(g_flow)) return node->intrinsicSize(width, height, maxWidth);
    const bool has = node->intrinsicSize(width, height, 0.0f);
    std::swap(width, height);
    return has;
}

void layoutAcrossFlows(LayoutNode* node, float availableWidth, TextMetrics& metrics, LayoutInner inner) {
    const FlowMode outer = g_flow, own = flowOf(node);
    const bool turned = isVertical(outer) != isVertical(own);
    LayoutBox& b = node->box;
    const float askedHeight = node->availableHeight, askedWidth = node->overrideContentWidth;
    const float basisWidth = node->edgeBasisWidth;
    const uint32_t basisPass = node->edgeBasisPass;
    // Percentages of margin and padding are of the containing block's lines,
    // whichever way the box's own run.
    node->edgeBasisWidth = edgeBasis(node, availableWidth);
    node->edgeBasisPass = currentLayoutPass();
    {
        FlowScope scope(own);
        float available = availableWidth;
        if (turned) {
            const float presetHeight = b.contentRect.height;
            b.contentRect.width = 0.0f;
            b.contentRect.height = std::max(0.0f, askedWidth);
            node->availableHeight = std::max(0.0f, availableWidth);
            const float page = isVertical(own) ? g_pageHeight : g_pageWidth;
            available = askedHeight > 0.0f ? askedHeight : page > 0.0f ? page : availableWidth;
            node->overrideContentWidth = presetHeight > 0.0f ? presetHeight : fittedWidth(node, available, metrics);
        }
        inner(node, available, metrics);
    }
    node->availableHeight = askedHeight;
    node->overrideContentWidth = askedWidth;
    node->edgeBasisWidth = basisWidth;
    node->edgeBasisPass = basisPass;

    b.margin = fromPage(outer, toPage(own, b.margin));
    b.padding = fromPage(outer, toPage(own, b.padding));
    b.border = fromPage(outer, toPage(own, b.border));
    if (turned) std::swap(b.contentRect.width, b.contentRect.height);
    // Its lines are none of the parent's, and it holds its own floats.
    b.baselineOffset = b.firstBaselineOffset = kNoBaseline;
    b.inlineExtentAbove = b.inlineExtentBelow = -1.0f;
    b.escapedFloats.clear();
    b.naturalHeight = b.flowHeight = b.contentRect.height;
}

bool crossesFlow(const LayoutNode* node) {
    return !node->isTextNode() && isVertical(flowOf(node)) != isVertical(g_flow);
}

float crossContentWidth(LayoutNode* node, TextMetrics& metrics) {
    if (node->crossContentW >= 0.0f) return node->crossContentW;
    // Laid out with no size given, percentages of it counting as auto; the
    // layout that uses the width does it again with what there is.
    const float askedHeight = node->availableHeight, askedWidth = node->overrideContentWidth;
    node->availableHeight = 0.0f;
    node->overrideContentWidth = -1.0f;
    Rect& content = node->box.contentRect;
    content.width = content.height = 0.0f;
    layoutNode(node, 0.0f, metrics);
    const float width = content.width;
    content.width = content.height = 0.0f;
    node->cachedAvailWidth = std::numeric_limits<float>::quiet_NaN();
    node->availableHeight = askedHeight;
    node->overrideContentWidth = askedWidth;
    node->crossContentW = width;
    return width;
}

void turnMove(const LayoutNode* node, float& dx, float& dy) {
    const FlowMode own = flowOf(node);
    if (own == g_flow) return;
    const Rect to = fromPage(own, toPage(g_flow, Rect{dx, dy, 0.0f, 0.0f}, 0.0f, 0.0f), 0.0f, 0.0f);
    dx = to.x;
    dy = to.y;
}

void setFlowPage(float width, float height) {
    g_pageWidth = width;
    g_pageHeight = height;
}

void restoreFlows(LayoutNode* node) {
    if (!node) return;
    LayoutBox& b = node->box;
    if (FlowPlace* p = node->flowPlace.get()) {
        if (p->outside) {
            p->outside = false;
            b.contentRect = p->content;
            b.margin = p->margin;
            b.padding = p->padding;
            b.border = p->border;
            for (size_t i = 0; i < b.textRuns.size() && i < p->runs.size(); ++i) {
                PlacedTextRun& run = b.textRuns[i];
                run.x = p->runs[i].x;
                run.y = p->runs[i].y;
                run.width = p->runs[i].width;
                run.height = p->runs[i].height;
            }
            b.textFlow = 0;
        }
        if (p->inside) {
            p->inside = false;
            b.naturalHeight = p->naturalHeight;
            b.partBoxes = std::move(p->partBoxes);
            b.fragments = std::move(p->fragments);
            b.lineBoxes = std::move(p->lineBoxes);
            p->partBoxes.clear();
            p->fragments.clear();
            p->lineBoxes.clear();
        }
    }
    if (node->isTextNode()) return;
    restoreFlows(node->pseudoBefore());
    for (LayoutNode* child : node->children()) restoreFlows(child);
    restoreFlows(node->pseudoAfter());
}

void dropFlowPlace(LayoutNode* node) {
    if (node->flowPlace) node->flowPlace->outside = node->flowPlace->inside = false;
}

void placeFlowBox(LayoutNode* node, FlowMode m, float width, float height) {
    if (!isVertical(m)) return;
    FlowPlace& p = placeOf(node);
    if (p.outside) return;
    LayoutBox& b = node->box;
    p.outside = true;
    p.content = b.contentRect;
    p.margin = b.margin;
    p.padding = b.padding;
    p.border = b.border;
    p.runs.clear();
    b.contentRect = toPage(m, b.contentRect, width, height);
    b.margin = toPage(m, b.margin);
    b.padding = toPage(m, b.padding);
    b.border = toPage(m, b.border);
    for (PlacedTextRun& run : b.textRuns) {
        const Rect was{run.x, run.y, run.width, run.height};
        p.runs.push_back(was);
        const Rect now = toPage(m, was, width, height);
        run.x = now.x;
        run.y = now.y;
        run.width = now.width;
        run.height = now.height;
    }
    if (node->isTextNode()) b.textFlow = static_cast<uint8_t>(m);
}

void placeFlows(LayoutNode* node) {
    if (!node || node->isTextNode() || styleVal(node, Prop::Display) == "none") return;
    const FlowMode m = flowOf(node);
    LayoutBox& b = node->box;
    const float width = b.contentRect.width, height = b.contentRect.height;
    FlowPlace* p = nullptr;
    if (isVertical(m)) {
        p = &placeOf(node);
        if (p->inside) return;
        p->inside = true;
        p->naturalHeight = b.naturalHeight;
        p->partBoxes = b.partBoxes;
        p->fragments = b.fragments;
        p->lineBoxes = b.lineBoxes;
        for (auto& part : b.partBoxes) {
            part.contentRect = toPage(m, part.contentRect, width, height);
            part.margin = toPage(m, part.margin);
            part.padding = toPage(m, part.padding);
            part.border = toPage(m, part.border);
        }
        for (Rect& r : b.fragments) r = toPage(m, r, b.fullWidth(), b.fullHeight());
        for (auto& line : b.lineBoxes) {
            const Rect r = toPage(m, Rect{line.left, line.top, line.width, line.height}, width, height);
            line = {r.y, r.height, r.x, r.width};
        }
    }
    float bottom = 0.0f;
    for (LayoutNode* child : getLayoutChildren(node)) {
        const bool text = child->isTextNode();
        if (!text && (styleVal(child, Prop::Display) == "none" || isOutOfFlow(child))) continue;
        if (isVertical(m)) {
            placeFlowBox(child, m, width, height);
            const LayoutBox& c = child->box;
            FlowPlace& cp = placeOf(child);
            // A box whose parent was not laid out again moves on the page all
            // the same when the parent grows on the side its lines start from.
            if (node->lastLayoutPass != currentLayoutPass() && !sameRect(cp.shown, c.contentRect)) {
                markHitBoundsDirty(child);
                node->changedPass = currentLayoutPass();
            }
            cp.shown = c.contentRect;
            bottom = std::max(bottom, c.contentRect.y + c.contentRect.height + c.padding.bottom + c.border.bottom +
                                          c.margin.bottom);
        }
        if (!text) placeFlows(child);
    }
    if (p) b.naturalHeight = std::max(height, bottom);
}

void noteFlowAround(LayoutNode* node, FlowMode m) {
    if (!isVertical(m) && !node->flowPlace) return;
    FlowPlace& p = placeOf(node);
    if (p.around == m) return;
    p.around = m;
    node->cachedAvailWidth = std::numeric_limits<float>::quiet_NaN();
}

} // namespace htmlayout::layout
