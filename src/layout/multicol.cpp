#include "layout/multicol.h"
#include "layout/block_internal.h"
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
    if (child->intrinsicSize(iw, ih, availWidth)) {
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
        if (visibleOv && child->box.baselineOffset >= 0) {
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

// Whether a block may be divided between columns: nothing but lines in it, and
// no decoration of its own that would have to be divided too.
// How far down a box its ::first-letter reaches; 0 without one.
float letterBottom(const LayoutBox& b) {
    for (const auto& p : b.partBoxes)
        if (p.part == kFirstLetter)
            return p.contentRect.y + p.contentRect.height + p.padding.bottom + p.border.bottom;
    return 0.0f;
}

bool dividesByLine(LayoutNode* n) {
    const std::string& display = styleVal(n, Prop::Display);
    if (display != "block" && display != "list-item") return false;
    const std::string& inside = styleVal(n, Prop::BreakInside);
    if (inside == "avoid" || inside == "avoid-column") return false;
    const LayoutBox& b = n->box;
    if (b.lineBoxes.size() < 4) return false;
    // A dropped first letter moves with the first lines; other floats do not.
    if (!b.escapedFloats.empty() &&
        (b.escapedFloats.size() != 1 || letterBottom(b) <= 0 ||
         b.escapedFloats[0].y + b.escapedFloats[0].height > b.contentRect.height + 0.5f))
        return false;
    if (b.padding.top + b.padding.bottom + b.border.top + b.border.bottom > 0) return false;
    const std::string& height = styleVal(n, Prop::Height);
    if (!height.empty() && height != "auto") return false;
    const std::string& overflow = styleVal(n, Prop::Overflow);
    if (!overflow.empty() && overflow != "visible") return false;
    const auto& style = n->computedStyle();
    const auto painted = [&](const char* prop, const char* none) {
        const auto it = style.find(prop);
        return it != style.end() && !it->second.empty() && it->second != none;
    };
    if (painted("background-color", "transparent") || painted("background-image", "none")) return false;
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
            // block, or some lines of one that may be divided (its first two
            // and last two stay together: orphans and widows), or a line of
            // the container's own inline content.
            struct FragItem {
                LayoutNode* node = nullptr;            // the block; null for the container's lines
                size_t source = 0;                     // which entry of `divided` its lines are of
                bool lines = false;
                float lineTop = 0;
                float height = 0;                      // border-box / line height
                float marginTop = 0, marginBottom = 0; // blocks only
                bool breakBefore = false, breakAfter = false;
            };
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
                    layoutNode(child, actualColWidth, metrics);
                    const std::string& bb = styleVal(child, Prop::BreakBefore);
                    const std::string& ba = styleVal(child, Prop::BreakAfter);
                    FragItem whole;
                    whole.node = child;
                    whole.height = child->box.fullHeight();
                    whole.marginTop = child->box.margin.top;
                    whole.marginBottom = child->box.margin.bottom;
                    whole.breakBefore = (bb == "column" || bb == "always");
                    whole.breakAfter = (ba == "column" || ba == "always");
                    if (columnCount > 1 && dividesByLine(child)) {
                        const auto& lines = child->box.lineBoxes;
                        const size_t n = lines.size();
                        for (size_t k = 0; k < n;) {
                            size_t take = k == 0 || k + 2 == n ? 2 : 1;
                            if (k == 0) {
                                const float letter = letterBottom(child->box);
                                while (take < n && lines[take].top < letter - 0.5f) ++take;
                                if (take + 1 == n) take = n;
                            }
                            FragItem fi;
                            fi.node = child;
                            fi.source = divided.size();
                            fi.lines = true;
                            fi.lineTop = lines[k].top;
                            for (size_t m = k; m < k + take; ++m) fi.height += lines[m].height;
                            if (k == 0) { fi.marginTop = whole.marginTop; fi.breakBefore = whole.breakBefore; }
                            k += take;
                            if (k == n) { fi.marginBottom = whole.marginBottom; fi.breakAfter = whole.breakAfter; }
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
            auto fill = [&](float H, bool commit) {
                int col = 0;
                float y = 0, maxBottom = 0, prevMB = 0;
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
                    float spacing = colEmpty ?
                        (keepTopMargin ? it.marginTop : 0.0f) :
                        std::max({prevMB, it.marginTop, 0.0f}) +
                        std::min({prevMB, it.marginTop, 0.0f});
                    float top = y + spacing;
                    if (!colEmpty && top + it.height > H + 0.001f) {
                        ++col; top = 0; colEmpty = true;
                    }
                    if (commit) { itemCol[k] = col; itemY[k] = top; }
                    y = top + it.height;
                    maxBottom = std::max(maxBottom, y);
                    colEmpty = false;
                    prevMB = it.marginBottom;
                    if (it.breakAfter) {
                        ++col; y = 0; colEmpty = true; prevMB = 0;
                        keepTopMargin = true;
                    }
                }
                int used = frag.empty() ? 1 : (colEmpty ? col : col + 1);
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
                H = fill(unbounded, false).second;
            } else {
                // column-fill: balance (the default) — find the minimal
                // column height that still fits within columnCount
                // columns. Feasibility is monotonic in H, so bisect,
                // then tighten H to the tallest column actually used.
                // The floor is the tallest unbreakable item: a smaller H
                // can look "feasible" by spreading one oversized item
                // per column, but the container gets no shorter and the
                // distribution stops matching Chromium's.
                float total = fill(unbounded, false).second;
                float tallest = 0.0f;
                for (auto& it : frag) tallest = std::max(tallest, it.height);
                float lo = tallest, hi = std::max({total, tallest, 1.0f});
                for (int iter = 0; iter < 60 && hi - lo > 0.0005f; ++iter) {
                    float mid = (lo + hi) * 0.5f;
                    if (fill(mid, false).first <= columnCount) hi = mid;
                    else lo = mid;
                }
                H = hi;
                // A definite height caps the balanced column height:
                // balancing may want a shorter column (honored), but never a
                // taller one — overflow spills into extra columns instead.
                if (specifiedHeight >= 0.0f)
                    H = std::min(H, std::max(1.0f, node->box.contentRect.height));
            }
            float maxBottom = fill(H, true).second;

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
                // All of one block's lines: its box is what holds them all.
                size_t end = k;
                float top = itemY[k], bottom = 0;
                while (end < frag.size() && frag[end].lines && frag[end].source == it.source) {
                    top = std::min(top, itemY[end]);
                    bottom = std::max(bottom, itemY[end] + frag[end].height);
                    ++end;
                }
                std::vector<LineGroup> groups;
                for (size_t m = k; m < end; ++m) {
                    LineGroup g;
                    g.top = frag[m].lineTop;
                    g.bottom = g.top + frag[m].height;
                    g.dx = (itemCol[m] - (c ? itemCol[k] : 0)) * step;
                    g.dy = itemY[m] - g.top + (c ? -top : totalY);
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
                    c->box.contentRect.y = totalY + top;
                    c->box.contentRect.height = bottom - top;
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
