#include "layout/multicol.h"
#include "layout/block_internal.h"
#include "layout/flow_axes.h"
#include "layout/formatting_context.h"
#include "layout/style_cache.h"
#include "layout/style_util.h"
#include "layout/text_parts.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace htmlayout::layout {

ColumnGeometry columnGeometry(const std::string& count, const std::string& width, const std::string& gap,
                              float contentWidth, float fontSize) {
    constexpr int kMaxColumns = 1000;
    ColumnGeometry out;
    out.gap = gap.empty() || gap == "normal" ? fontSize : resolveLength(gap, contentWidth, fontSize);
    if (!std::isfinite(out.gap) || out.gap < 0) out.gap = 0;
    const bool counted = !count.empty() && count != "auto";
    if (counted) out.count = std::clamp(std::atoi(count.c_str()), 1, kMaxColumns);
    if (!width.empty() && width != "auto") {
        const double column = static_cast<double>(resolveLength(width, contentWidth, fontSize));
        const double fits = (static_cast<double>(contentWidth) + out.gap) / (column + out.gap);
        if (column > 0 && std::isfinite(fits)) {
            const int n = static_cast<int>(std::clamp(fits, 1.0, static_cast<double>(kMaxColumns)));
            out.count = counted ? std::min(out.count, n) : n;
        }
    }
    out.width = std::max(0.0f, (contentWidth - out.gap * (out.count - 1)) / out.count);
    return out;
}

using layout::styleVal;

namespace {

// Baseline geometry of an atomic inline-level box (inline-block, replaced
// element…) that has already been laid out. `height` is the margin-box
// height. Returns the distance from the margin-box top to the box's
// baseline plus the vertical-align keyword (0 = baseline, 1 = top,
// 2 = middle, 3 = bottom) — CSS2 §10.8.1.
struct AtomicInlineGeom {
    float baseline = 0;
    int valign = 0;
};

AtomicInlineGeom atomicInlineGeometry(LayoutNode* child, float height,
                                      float strutBelow, float availWidth,
                                      TextMetrics& metrics) {
    AtomicInlineGeom g;
    auto& styleRef = child->computedStyle();
    const std::string& va = styleVal(child, Prop::VerticalAlign);
    if (va == "top" || va == "text-top") g.valign = 1;
    else if (va == "middle") g.valign = 2;
    else if (va == "bottom" || va == "text-bottom") g.valign = 3;

    float iw = 0, ih = 0;
    if (naturalSize(child, iw, ih, availWidth)) {
        std::string_view tag = child->tagName();
        bool isTextarea = (tag == "textarea" || tag == "TEXTAREA");
        if (child->hasIntrinsicRatio() || isTextarea) {
            // Replaced media (img/canvas/video/svg) and the multi-line
            // <textarea> align by the bottom margin edge, so the line strut's
            // descent hangs below the control (Blink).
            g.baseline = height;
        } else {
            std::string_view ctype = child->attribute("type");
            bool isCheckRadio = (tag == "input" || tag == "INPUT") &&
                                (ctype == "checkbox" || ctype == "radio");
            if (isCheckRadio) {
                // Checkbox/radio: align by the bottom of the border box.
                g.baseline = height - child->box.margin.bottom;
            } else {
                // Single-line form controls (input, select, button-type
                // inputs): align by the control's internal text baseline —
                // top border + padding + the control font's ascent.
                float fs = resolveLength(styleVal(child, Prop::FontSize), 16.0f, 16.0f);
                if (fs <= 0.0f) fs = 16.0f;
                const std::string& fam = styleVal(child, Prop::FontFamily);
                const std::string& wt  = styleVal(child, Prop::FontWeight);
                float asc = fs > 0.0f ? metrics.ascent(fam, fs, wt) : 0.0f;
                if (asc <= 0.0f) asc = fs * 0.8f;
                g.baseline = child->box.margin.top + child->box.border.top +
                             child->box.padding.top + asc;
            }
            if (g.baseline > height) g.baseline = height;
            if (g.baseline < 0) g.baseline = 0;
            (void)strutBelow;
        }
    } else {
        // Atomic inline: baseline of the last line box when it has in-flow
        // content and visible overflow; otherwise the bottom margin edge.
        const std::string& ov = styleVal(child, Prop::Overflow);
        bool visibleOv = ov.empty() || ov == "visible";
        if (visibleOv && hasBaseline(child->box.baselineOffset)) {
            g.baseline = child->box.margin.top + child->box.border.top +
                child->box.padding.top + child->box.baselineOffset;
            if (g.baseline > height) g.baseline = height;
        } else {
            g.baseline = height;
        }
    }
    return g;
}

} // anonymous namespace

namespace {

// Lines [first, last) of one block (or of the container's own text), which a
// column takes whole.
struct LineGroup {
    float top = 0, bottom = 0;   // where the lines were laid out
    float dx = 0, dy = 0;        // where the column puts them, from there
};

// Moves `parent`'s inline content with the lines it is in. (ox, oy) is the
// origin its children's positions are relative to, before anything moved;
// (px, py) how far that origin itself was moved.
void moveLines(LayoutNode* const* kids, size_t count, const std::vector<LineGroup>& groups,
               float ox, float oy, float px, float py) {
    const auto groupAt = [&](float y) -> const LineGroup& {
        for (const auto& g : groups)
            if (y < g.bottom) return g;
        return groups.back();
    };
    for (size_t i = 0; i < count; ++i) {
        LayoutNode* c = kids[i];
        LayoutBox& box = c->box;
        if (c->isTextNode()) {
            float l = 0, t = 0, r = 0, b = 0;
            bool any = false;
            for (auto& run : box.textRuns) {
                const LineGroup& g = groupAt(oy + run.y + run.height * 0.5f);
                run.x += g.dx - px;
                run.y += g.dy - py;
                l = any ? std::min(l, run.x) : run.x;
                t = any ? std::min(t, run.y) : run.y;
                r = any ? std::max(r, run.x + run.width) : run.x + run.width;
                b = any ? std::max(b, run.y + run.height) : run.y + run.height;
                any = true;
            }
            if (any) box.contentRect = {l, t, r - l, b - t};
            continue;
        }
        const std::string& display = styleVal(c, Prop::Display);
        const std::string& position = styleVal(c, Prop::Position);
        if (display == "none" || position == "absolute" || position == "fixed") continue;
        const bool flows = display == "inline" || display == "contents";
        const float x = ox + box.contentRect.x, y = oy + box.contentRect.y;
        // An inline element goes with its first line, its content with theirs.
        const float probe = flows ? std::min(box.contentRect.height, 1.0f) : box.contentRect.height;
        const LineGroup& g = groupAt(y + probe * 0.5f);
        box.contentRect.x += g.dx - px;
        box.contentRect.y += g.dy - py;
        if (!flows) continue;
        const auto inner = getLayoutChildren(c);
        moveLines(inner.data(), inner.size(), groups, x, y, g.dx, g.dy);
    }
}

// How far down a box its ::first-letter reaches; 0 without one.
float letterBottom(const LayoutBox& b) {
    for (const auto& p : b.partBoxes)
        if (p.part == kFirstLetter)
            return p.contentRect.y + p.contentRect.height + p.padding.bottom + p.border.bottom;
    return 0.0f;
}

// The least lines `prop` (orphans or widows) keeps together.
size_t linesKept(const LayoutNode* n, Prop prop) {
    const int v = std::atoi(styleVal(n, prop).c_str());
    return v > 0 ? static_cast<size_t>(v) : 2;
}

// Whether a block may be divided between columns: nothing but lines in it, and
// enough of them to leave its orphans and widows on either side.
bool dividesByLine(LayoutNode* n) {
    const std::string& display = styleVal(n, Prop::Display);
    if (display != "block" && display != "list-item") return false;
    const std::string& inside = styleVal(n, Prop::BreakInside);
    if (inside == "avoid" || inside == "avoid-column") return false;
    const LayoutBox& b = n->box;
    if (b.lineBoxes.size() < linesKept(n, Prop::Orphans) + linesKept(n, Prop::Widows)) return false;
    // A dropped first letter moves with the first lines; other floats do not.
    if (!b.escapedFloats.empty() &&
        (b.escapedFloats.size() != 1 || letterBottom(b) <= 0 ||
         b.escapedFloats[0].y + b.escapedFloats[0].height > b.contentRect.height + 0.5f))
        return false;
    const std::string& height = styleVal(n, Prop::Height);
    if (!height.empty() && height != "auto") return false;
    const std::string& overflow = styleVal(n, Prop::Overflow);
    if (!overflow.empty() && overflow != "visible") return false;
    float lines = 0;
    for (const auto& l : b.lineBoxes) lines += l.height;
    return std::abs(lines - b.contentRect.height) < 0.5f;   // no blocks among them
}

}  // namespace

bool isMulticolContainer(const LayoutNode* node) {
    const std::string& colCount = styleVal(node, Prop::ColumnCount);
    const std::string& colWidth = styleVal(node, Prop::ColumnWidth);
    return (!colCount.empty() && colCount != "auto") ||
           (!colWidth.empty() && colWidth != "auto");
}

bool layoutMulticolIfNeeded(LayoutNode* node, float contentWidth, float fontSize,
                            float specifiedHeight, TextMetrics& metrics) {
    // Multi-column layout: redistribute children into columns if column-count or column-width is set
    const std::string& colCountStr = styleVal(node, Prop::ColumnCount);
    const std::string& colWidthStr = styleVal(node, Prop::ColumnWidth);

    bool hasMulticol = (!colCountStr.empty() && colCountStr != "auto") ||
                       (!colWidthStr.empty() && colWidthStr != "auto");

    if (!hasMulticol) return false;

    const ColumnGeometry columns =
        columnGeometry(colCountStr, colWidthStr, styleVal(node, Prop::ColumnGap), contentWidth, fontSize);
    const int columnCount = columns.count;
    const float columnGap = columns.gap;
    const float actualColWidth = columns.width;

    // Compute total content height (already computed as cursorY or specifiedHeight)
    float totalHeight = node->box.contentRect.height;

    // Target column height: divide total evenly
    float targetColHeight = totalHeight / columnCount;
    if (targetColHeight < 1.0f) targetColHeight = 1.0f;

    // Redistribute in-flow children into columns
    // Collect in-flow children (not absolute, not display:none)
    std::vector<LayoutNode*> inFlowChildren;
    for (auto* child : getLayoutChildren(node)) {
        if (child->isTextNode()) {
            inFlowChildren.push_back(child);
            continue;
        }
        auto& cs = child->computedStyle();
        if (styleVal(child, Prop::Display) == "none") continue;
        const std::string& cp = styleVal(child, Prop::Position);
        if (cp == "absolute" || cp == "fixed") continue;
        inFlowChildren.push_back(child);
    }

    // Split children into segments separated by column-span:all elements.
    // Each segment is laid out in columns; spanners get full width between segments.
    struct Segment {
        std::vector<LayoutNode*> children;
        bool isSpanner = false; // true = column-span:all element
    };
    std::vector<Segment> segments;
    Segment current;

    for (auto* child : inFlowChildren) {
        if (!child->isTextNode() && styleVal(child, Prop::ColumnSpan) == "all") {
            if (!current.children.empty()) {
                segments.push_back(std::move(current));
                current = Segment{};
            }
            Segment spanner;
            spanner.isSpanner = true;
            spanner.children.push_back(child);
            segments.push_back(std::move(spanner));
        } else {
            current.children.push_back(child);
        }
    }
    if (!current.children.empty()) segments.push_back(std::move(current));

    float totalY = 0.0f;

    for (auto& seg : segments) {
        if (seg.isSpanner) {
            // Layout spanner at full container width
            auto* child = seg.children[0];
            setFloatsBeside(child, {}, 0.0f, 0.0f);
            layoutNode(child, contentWidth, metrics);
            child->box.contentRect.x = child->box.margin.left +
                child->box.padding.left + child->box.border.left;
            child->box.contentRect.y = totalY + child->box.margin.top +
                child->box.padding.top + child->box.border.top;
            float childFullH = child->box.margin.top + child->box.border.top +
                child->box.padding.top + child->box.contentRect.height +
                child->box.padding.bottom + child->box.border.bottom +
                child->box.margin.bottom;
            totalY += childFullH;
        } else {
            // Lay the segment out as a sequence of items no column divides: a
            // block, or some lines of one that may be divided (its orphans and
            // its widows stay together), or a line of the container's own
            // inline content.
            struct FragItem {
                LayoutNode* node = nullptr;            // the block; null for the container's lines
                size_t source = 0;                     // which entry of `divided` its lines are of
                bool lines = false;
                float lineTop = 0;
                float height = 0;                      // border-box / line height
                float marginTop = 0, marginBottom = 0; // blocks only
                float lead = 0;                        // padding and border of its block above its lines
                float cloneTop = 0, cloneBottom = 0;   // the same, had again by every column (box-decoration-break)
                bool breakBefore = false, breakAfter = false;
                bool joined = false;                   // no break wanted before it
            };
            const auto avoids = [](const std::string& v) { return v == "avoid" || v == "avoid-column"; };
            bool avoidNext = false;                    // the block before asks for none after it
            struct Divided { LayoutNode* node; std::vector<LayoutNode*> children; };
            std::vector<FragItem> frag;
            std::vector<Divided> divided;

            auto isInlineLevel = [](LayoutNode* c) {
                if (c->isTextNode()) return true;
                const std::string& f = styleVal(c, Prop::Float);
                if (!f.empty() && f != "none") return false;
                const std::string& d = styleVal(c, Prop::Display);
                return d == "inline" || d == "inline-block" ||
                       d == "inline-flex" || d == "inline-grid";
            };

            size_t ci = 0;
            while (ci < seg.children.size()) {
                LayoutNode* child = seg.children[ci];
                if (isInlineLevel(child)) {
                    size_t cj = ci;
                    while (cj < seg.children.size() &&
                           isInlineLevel(seg.children[cj])) ++cj;
                    Divided own{nullptr, {seg.children.begin() + static_cast<std::ptrdiff_t>(ci),
                                          seg.children.begin() + static_cast<std::ptrdiff_t>(cj)}};
                    InlineRunEnv env;
                    env.children = &own.children;
                    env.anonymous = true;
                    env.firstFormattedLine = ci == 0;
                    env.startsBlock = ci == 0 && &seg == &segments.front();
                    node->box.lineBoxes.clear();
                    float below = 0;
                    layoutInlineRun(node, actualColWidth, fontSize, metrics, below, env);
                    for (const auto& line : node->box.lineBoxes) {
                        if (line.height <= 0) continue;
                        if (env.startsBlock && !frag.empty() && frag.back().lines &&
                            line.top < letterBottom(node->box) - 0.5f) {
                            frag.back().height = line.top + line.height - frag.back().lineTop;
                            continue;
                        }
                        FragItem fi;
                        fi.source = divided.size();
                        fi.lines = true;
                        fi.lineTop = line.top;
                        fi.height = line.height;
                        frag.push_back(fi);
                    }
                    node->box.lineBoxes.clear();
                    divided.push_back(std::move(own));
                    ci = cj;
                } else {
                    setFloatsBeside(child, {}, 0.0f, 0.0f);
                    layoutNode(child, actualColWidth, metrics);
                    const std::string& bb = styleVal(child, Prop::BreakBefore);
                    const std::string& ba = styleVal(child, Prop::BreakAfter);
                    FragItem whole;
                    whole.node = child;
                    whole.height = child->box.fullHeight();
                    whole.marginTop = flowMarginTop(child->box);
                    whole.marginBottom = flowMarginBottom(child->box);
                    whole.breakBefore = (bb == "column" || bb == "always");
                    whole.breakAfter = (ba == "column" || ba == "always");
                    whole.joined = avoidNext || avoids(bb);
                    avoidNext = avoids(ba);
                    if (columnCount > 1 && dividesByLine(child)) {
                        const auto& lines = child->box.lineBoxes;
                        const size_t n = lines.size();
                        const size_t orphans = linesKept(child, Prop::Orphans), widows = linesKept(child, Prop::Widows);
                        const Edges& pad = child->box.padding;
                        const Edges& bor = child->box.border;
                        const float above = pad.top + bor.top, below = pad.bottom + bor.bottom;
                        const bool clone = styleVal(child, Prop::BoxDecorationBreak) == "clone";
                        for (size_t k = 0; k < n;) {
                            size_t take = n - k == widows ? widows : 1;
                            if (k == 0) {
                                take = orphans;
                                const float letter = letterBottom(child->box);
                                while (take < n && lines[take].top < letter - 0.5f) ++take;
                                if (take > n || n - take < widows) take = n;
                            }
                            FragItem fi;
                            fi.node = child;
                            fi.source = divided.size();
                            fi.lines = true;
                            fi.lineTop = lines[k].top;
                            for (size_t m = k; m < k + take; ++m) fi.height += lines[m].height;
                            if (clone) { fi.cloneTop = above; fi.cloneBottom = below; }
                            if (k == 0) {
                                fi.marginTop = whole.marginTop;
                                fi.breakBefore = whole.breakBefore;
                                fi.joined = whole.joined;
                                fi.lead = above;
                                fi.height += above;
                                fi.cloneTop = 0;
                            }
                            k += take;
                            if (k == n) {
                                fi.marginBottom = whole.marginBottom;
                                fi.breakAfter = whole.breakAfter;
                                fi.height += below;
                                fi.cloneBottom = 0;
                            }
                            frag.push_back(fi);
                        }
                        divided.push_back({child, getLayoutChildren(child)});
                    } else {
                        frag.push_back(whole);
                    }
                    ++ci;
                }
            }

            // Greedy fragmentation at column height H: items stack with
            // collapsed sibling margins; margins are truncated at a
            // column top (CSS Fragmentation §adjoining margins). Returns
            // {columns used, tallest column content height}.
            std::vector<int> itemCol(frag.size(), 0);
            std::vector<float> itemY(frag.size(), 0.0f);
            auto fill = [&](float H) {
                int col = 0;
                size_t colStart = 0;   // the column's first item
                float y = 0, prevMB = 0;
                bool colEmpty = true;
                // Margins truncate only at UNFORCED breaks (css-break
                // §5.2). The first column's top and forced break-before/
                // after columns keep the leading margin — the multicol
                // container is a BFC, so it doesn't collapse away.
                bool keepTopMargin = true;
                for (size_t k = 0; k < frag.size(); ++k) {
                    auto& it = frag[k];
                    if (it.breakBefore && !colEmpty) {
                        ++col; y = 0; colEmpty = true; prevMB = 0;
                        keepTopMargin = true;
                    }
                    if (colEmpty) colStart = k;
                    float spacing = colEmpty ?
                        (keepTopMargin ? it.marginTop : 0.0f) :
                        std::max({prevMB, it.marginTop, 0.0f}) +
                        std::min({prevMB, it.marginTop, 0.0f});
                    float top = y + spacing;
                    if (!colEmpty && top + it.height + it.cloneBottom > H + 0.001f) {
                        // The break goes before the items that ask to stay
                        // with this one, unless that is the whole column.
                        size_t from = k;
                        while (from > colStart && frag[from].joined) --from;
                        ++col;
                        if (from > colStart && from < k) {
                            y = 0; colEmpty = true; prevMB = 0;
                            keepTopMargin = false;
                            k = from - 1;
                            continue;
                        }
                        top = 0; colEmpty = true; colStart = k;
                    }
                    if (colEmpty) top += it.cloneTop;
                    itemCol[k] = col;
                    itemY[k] = top;
                    y = top + it.height;
                    colEmpty = false;
                    prevMB = it.marginBottom;
                    if (it.breakAfter) {
                        ++col; y = 0; colEmpty = true; prevMB = 0;
                        keepTopMargin = true;
                    }
                }
                int used = frag.empty() ? 1 : (colEmpty ? col : col + 1);
                float maxBottom = 0;
                for (size_t k = 0; k < frag.size(); ++k) {
                    const bool last = k + 1 == frag.size() || itemCol[k + 1] != itemCol[k];
                    maxBottom = std::max(maxBottom, itemY[k] + frag[k].height + (last ? frag[k].cloneBottom : 0.0f));
                }
                return std::pair<int, float>{used, maxBottom};
            };

            const float unbounded = std::numeric_limits<float>::max() * 0.25f;
            const bool fillAuto = (styleVal(node, Prop::ColumnFill) == "auto");
            float H;
            if (specifiedHeight >= 0.0f && fillAuto) {
                // column-fill: auto with a definite height: columns fill to
                // it sequentially and overflow into extra columns when the
                // content doesn't fit.
                H = std::max(1.0f, node->box.contentRect.height);
            } else if (columnCount <= 1) {
                H = fill(unbounded).second;
            } else {
                // column-fill: balance (the default) — find the minimal
                // column height that still fits within columnCount
                // columns. Feasibility is monotonic in H, so bisect,
                // then tighten H to the tallest column actually used.
                // The floor is the tallest unbreakable item: a smaller H
                // can look "feasible" by spreading one oversized item
                // per column, but the container gets no shorter and the
                // distribution stops matching Chromium's.
                float total = fill(unbounded).second;
                float tallest = 0.0f;
                for (auto& it : frag) tallest = std::max(tallest, it.cloneTop + it.height + it.cloneBottom);
                float lo = tallest, hi = std::max({total, tallest, 1.0f});
                for (int iter = 0; iter < 60 && hi - lo > 0.0005f; ++iter) {
                    float mid = (lo + hi) * 0.5f;
                    if (fill(mid).first <= columnCount) hi = mid;
                    else lo = mid;
                }
                H = hi;
                // A definite height caps the balanced column height:
                // balancing may want a shorter column (honored), but never a
                // taller one — overflow spills into extra columns instead.
                if (specifiedHeight >= 0.0f)
                    H = std::min(H, std::max(1.0f, node->box.contentRect.height));
            }
            const float maxBottom = fill(H).second;

            const float step = actualColWidth + columnGap;
            for (size_t k = 0; k < frag.size();) {
                const FragItem& it = frag[k];
                LayoutNode* c = it.node;
                const float colX = itemCol[k] * step;
                if (!it.lines) {
                    c->box.contentRect.x = colX + c->box.margin.left +
                        c->box.padding.left + c->box.border.left;
                    c->box.contentRect.y = totalY + itemY[k] +
                        c->box.padding.top + c->box.border.top;
                    if (c->box.contentRect.width > actualColWidth)
                        c->box.contentRect.width = actualColWidth;
                    ++k;
                    continue;
                }
                // All of one block's lines: its box is what holds them all,
                // and `parts` its border box in each of its columns.
                size_t end = k;
                float top = std::numeric_limits<float>::max(), bottom = 0;
                std::vector<Rect> parts;
                while (end < frag.size() && frag[end].lines && frag[end].source == it.source) {
                    const FragItem& f = frag[end];
                    const bool opens = end == k || itemCol[end] != itemCol[end - 1];
                    const bool closes = end + 1 == frag.size() || frag[end + 1].source != it.source ||
                                        !frag[end + 1].lines || itemCol[end + 1] != itemCol[end];
                    const float from = itemY[end] - (opens ? f.cloneTop : 0.0f);
                    const float to = itemY[end] + f.height + (closes ? f.cloneBottom : 0.0f);
                    if (opens) parts.push_back({itemCol[end] * step, from, 0, 0});
                    parts.back().height = to - parts.back().y;
                    top = std::min(top, from);
                    bottom = std::max(bottom, to);
                    ++end;
                }
                const Edges pad = c ? c->box.padding : Edges{}, bor = c ? c->box.border : Edges{};
                const float above = pad.top + bor.top;
                std::vector<LineGroup> groups;
                for (size_t m = k; m < end; ++m) {
                    LineGroup g;
                    g.top = frag[m].lineTop;
                    g.bottom = m + 1 < end ? frag[m + 1].lineTop : g.top + frag[m].height;
                    g.dx = (itemCol[m] - (c ? itemCol[k] : 0)) * step;
                    g.dy = itemY[m] + frag[m].lead - g.top + (c ? -top - above : totalY);
                    groups.push_back(g);
                }
                const auto& kids = divided[it.source].children;
                moveLines(kids.data(), kids.size(), groups, 0, 0, 0, 0);
                // The parts are on the first of the lines.
                if (c || (k == 0 && &seg == &segments.front())) {
                    for (auto& part : (c ? c : node)->box.partBoxes) {
                        part.contentRect.x += groups.front().dx;
                        part.contentRect.y += groups.front().dy;
                    }
                }
                if (c) {
                    c->box.contentRect.x = colX + c->box.margin.left +
                        c->box.padding.left + c->box.border.left;
                    c->box.contentRect.y = totalY + top + above;
                    c->box.contentRect.height = std::max(0.0f, bottom - top - above - pad.bottom - bor.bottom);
                    if (parts.size() > 1) {
                        for (Rect& r : parts) {
                            r.x -= itemCol[k] * step;
                            r.y -= top;
                            r.width = c->box.fullWidth();
                        }
                        c->box.fragments = std::move(parts);
                    }
                    c->box.contentRect.width += (itemCol[end - 1] - itemCol[k]) * step;
                    for (auto& line : c->box.lineBoxes) {
                        const LineGroup* at = &groups.back();
                        for (const auto& g : groups)
                            if (line.top < g.bottom - 0.01f) { at = &g; break; }
                        line.top += at->dy;
                        line.left += at->dx;
                    }
                    // Its box is no longer what laying it out alone gives, so
                    // the next pass must not hand it back.
                    c->cachedAvailWidth = std::numeric_limits<float>::quiet_NaN();
                }
                k = end;
            }
            totalY += maxBottom;
        }
    }
    if (specifiedHeight < 0.0f) node->box.contentRect.height = totalY;
    return true;
}

} // namespace htmlayout::layout
