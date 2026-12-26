// block_inline.cpp — inline formatting contexts (CSS2 §9.4.2, §10.8): the
// line builder for a block container whose in-flow children are all
// inline-level, and for each anonymous inline run of a block container that
// mixes block-level and inline-level children (the run sits in an anonymous
// block box of its own, CSS2 §9.2.1.1).
//
// Inline elements are not laid out as boxes of their own here. A non-replaced
// inline element (<span>, <b>, <a>, ...) whose content is all inline-level is
// *flattened* into the one sequence of line items (block_inline_items.cpp),
// bracketed by open and close markers carrying its inline-start and
// inline-end margin + border + padding. Lines are broken over that single
// sequence, so an inline element's text wraps where it stands — mid-line,
// after whatever precedes it — instead of being one box that has to fit whole
// or move to the next line.
//
// Once the lines are placed, each inline element's box is the union of its
// fragments (what Chromium reports for a wrapped inline), and everything
// inside it is rebased into its content coordinates, which is where the rest
// of the tree (painting, hit testing, caret and selection geometry) expects a
// child's geometry to be.
//
// An inline element holding block-level content (a float, a <div>) is still
// laid out as one atomic item by layoutInline().

#include "layout/block_internal.h"
#include "layout/block_inline_items.h"
#include "layout/formatting_context.h"
#include "layout/inline_features.h"
#include "layout/justify.h"
#include "layout/line_edges.h"
#include "layout/ruby.h"
#include "layout/text_box_trim.h"
#include "layout/style_util.h"
#include "layout/style_cache.h"
#include "layout/text.h"
#include "layout/bidi_line.h"
#include <algorithm>
#include <tuple>
#include <cctype>
#include <cmath>
#include <limits>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace htmlayout::layout {

using namespace ifc;

// May a line break between content of `a` and content of `b`, two boxes inside
// `root` (or `root` itself)? The innermost box holding both says so.
static bool wrapsBetween(LayoutNode* a, LayoutNode* b, LayoutNode* root) {
    auto holds = [](LayoutNode* outer, LayoutNode* inner) {
        for (; inner; inner = inner->parent()) if (inner == outer) return true;
        return false;
    };
    LayoutNode* common = a ? a : root;
    while (common && common != root && !holds(common, b ? b : root)) common = common->parent();
    if (!common) return true;
    const std::string& ws = styleVal(common, Prop::WhiteSpace);
    return ws != "nowrap" && ws != "pre";
}

void layoutBlockInlineContent(LayoutNode* node, float childAvailable, float fontSize,
                              TextMetrics& metrics, float& cursorY) {
    layoutInlineRun(node, childAvailable, fontSize, metrics, cursorY, InlineRunEnv{});
}

void layoutInlineRun(LayoutNode* node, float childAvailable, float fontSize,
                     TextMetrics& metrics, float& cursorY, const InlineRunEnv& env) {
    const std::string& whiteSpace = styleVal(node, Prop::WhiteSpace);
    // CSS2 §10.8: every line box starts with the block's strut (see
    // computeStrut for the Blink-compatible half-leading model).
    InlineCtx blockCtx = makeCtx(node, fontSize, metrics);
    const StrutMetrics& strut = blockCtx.strut;

    std::vector<IFCItem> items;
    std::vector<InlineBox> boxes;
    std::vector<PendingStatic> pendingStatic;
    {
        ItemCollector collect{node, childAvailable, metrics, items, boxes, pendingStatic};
        collect.acceptFloats = env.anonymous;
        if (env.children) collect.children(node, *env.children, blockCtx);
        else              collect.children(node, getLayoutChildren(node), blockCtx);
    }

    auto isContent = [&](size_t i) {
        return items[i].edge == 0 && !items[i].isFloat && !items[i].taken;
    };

    // Drop trailing collapsible whitespace synthetic items (markers after
    // them don't protect them: they collapse against the end all the same).
    // Dropped in place, so the markers keep their indices.
    for (size_t i = items.size(); i-- > 0;) {
        if (!isContent(i)) continue;
        if (isSpaceItem(items[i])) {
            items[i].dropped = true;
            items[i].width = 0.0f;
            continue;
        }
        break;
    }
    // Strip leading whitespace from the first text run (collapses against the
    // IFC's start, matching Chromium).
    for (size_t i = 0; i < items.size(); ++i) {
        if (!isContent(i)) continue;
        IFCItem& front = items[i];
        if (!front.isElement && !front.forceBreak && !front.preserved &&
            !front.text.empty() && front.text.front() == ' ') {
            front.text.erase(front.text.begin());
            front.width = front.text.empty() ? 0.0f
                                             : std::max(0.0f, front.width - front.spaceW);
        }
        break;
    }

    // A line box resolves the collapsed margin above it; a run that makes
    // none (white space between two blocks) leaves the margin alone.
    if (env.beforeLines) {
        bool anyLine = false;
        for (const auto& it : items) {
            if (it.isFloat || it.dropped) continue;
            if (it.forceBreak || it.isElement || (it.edge != 0 && it.width > 0) ||
                (it.edge == 0 && (it.preserved ? it.width > 0
                                               : it.text.find_first_not_of(' ') !=
                                                     std::string::npos))) {
                anyLine = true;
                break;
            }
        }
        if (anyLine) env.beforeLines();
    }

    const std::string& direction = styleVal(node, Prop::Direction);
    InlineFeatures features(node, childAvailable, fontSize, metrics, items, boxes, pendingStatic);
    features.prepare(blockCtx, env, cursorY, direction == "rtl");

    const std::string innerAlign = lineAlignment(node, false), lastAlign = lineAlignment(node, true);

    // Build line boxes first, then position with alignment.
    //
    // Wrapping is width-driven but must only land on a real break
    // opportunity: whitespace on one side of the boundary or a canBreak flag
    // from the word-boundary splitter. When a width overflow would cut an
    // atomic unit (e.g. "Citadel" + "." across an inline boundary with no
    // intervening space), retreat to the most recent break opportunity on
    // the line. Markers are transparent to that test — the content on either
    // side decides — except that a line never ends just after an element's
    // open marker nor starts just before its close marker, which would strand
    // the element's padding on a line of its own. A float is not line
    // content; a line may always break beside one.
    auto itemEndsInSpace = [](const IFCItem& it) {
        return it.canBreakAfter ||
               (!it.text.empty() && std::isspace(static_cast<unsigned char>(it.text.back())));
    };
    auto itemStartsInSpace = [](const IFCItem& it) {
        return it.canBreakBefore ||
               (!it.text.empty() && std::isspace(static_cast<unsigned char>(it.text.front())));
    };
    auto canBreakBetween = [&](size_t prev, size_t next) {
        if (prev >= items.size() || next >= items.size()) return true;
        if (items[prev].edge == +1 || items[next].edge == -1) return false;
        size_t p = prev;
        while (p > 0 && items[p].edge != 0) --p;
        size_t n = next;
        while (n + 1 < items.size() && items[n].edge != 0) ++n;
        const bool pContent = items[p].edge == 0;
        const bool nContent = items[n].edge == 0;
        if (!pContent || !nContent) return true;   // only markers on that side
        if (items[p].isFloat || items[n].isFloat) return true;
        if (items[p].ruby != 0 && items[p].ruby == items[n].ruby) return false;
        // Between two items the white-space of the box holding both decides
        // (CSS Text 3 §5.1): `<span nowrap><i inline-block></i>name</span>`
        // stays whole in a block that wraps, atomic inline or not.
        if (!wrapsBetween(items[p].owner, items[n].owner, node)) return false;
        return itemEndsInSpace(items[p]) || itemStartsInSpace(items[n]) ||
               features.breaksBetweenItems(p, n);
    };

    struct LineBounds {
        size_t start; size_t end; float totalWidth;
        float maxHeight = 0;   // final line box height
        float above = 0;       // distance from line top to the baseline
        float left = 0;        // the float-free band the line was built in
        float avail = 0;
        float hangLeft = 0;    // hanging punctuation standing left of the line
        bool endsWithBreak = false;
        bool holdsBox = false;       // an inline-block is on it, whatever its width
        float drop = 0;              // how far down it went for room beside the floats
    };
    std::vector<LineBounds> lines;

    // Resolve each line's vertical geometry (CSS2 §10.8): baseline-align the
    // items, take the union of their [baseline-above, baseline+below] extents
    // together with the block's strut. vertical-align: middle centers a box on
    // baseline + xHeight/2 and its extent participates in the union; a
    // top/bottom-aligned item that is still taller than the line grows it
    // downward (the baseline does not move).
    const float strutXHeight = strut.xHeight;
    auto lineExtents = [&](size_t s, size_t e) {
        const StrutMetrics& own = features.strutOf(lines.empty(), strut);
        float above = own.above;
        float below = own.below;
        for (size_t k = s; k < e; ++k) {
            const IFCItem& it = items[k];
            if (it.isFloat) continue;
            if (it.valign == 0) {
                above = std::max(above, it.above + it.shift);
                below = std::max(below, it.below - it.shift);
            } else if (it.valign == 2) {
                float a = it.height * 0.5f + strutXHeight * 0.5f;
                above = std::max(above, a);
                below = std::max(below, it.height - a);
            }
        }
        for (size_t k = s; k < e; ++k) {
            const IFCItem& it = items[k];
            if (it.valign != 1 && it.valign != 3) continue;
            if (it.height > above + below) below = it.height - above;
        }
        return std::pair<float, float>{above, below};
    };

    // Resolve text-indent up front: the first line's usable width is reduced
    // (or, for a negative indent, extended) by it, and the positioning pass
    // below offsets the first line's start by it. An inside list marker
    // occupies the start of the first line the same way.
    const TextIndent textIndent = textIndentOf(node);
    const float indentLength = resolveLength(textIndent.length, childAvailable, fontSize);
    const float marker = env.firstFormattedLine ? insideMarkerInlineSize(node, fontSize, metrics) : 0.0f;
    auto indentOf = [&](size_t line, bool afterBreak) {
        const bool indents = textIndent.indents(line == 0 && env.firstFormattedLine, line > 0 && afterBreak);
        return (indents ? indentLength : 0.0f) + (line == 0 ? marker : 0.0f);
    };
    auto lineIndent = [&](size_t line) { return indentOf(line, line > 0 && lines[line - 1].endsWithBreak); };

    const bool canWrap = whiteSpace != "nowrap" && whiteSpace != "pre";

    // text-wrap: balance | pretty (CSS Text 4 §6.3). Lines are built to a
    // narrower measure than the box when that leaves as many of them: the
    // narrowest there is, or the widest whose last line is no scrap. A run
    // floats narrow, or one cut inside a word, breaks as usual.
    float measure = std::numeric_limits<float>::infinity();
    const std::string& wrapStyle = styleVal(node, Prop::TextWrapStyle);
    if (canWrap && (wrapStyle == "balance" || wrapStyle == "pretty") && !features.narrowsLines() &&
        std::none_of(items.begin(), items.end(), [](const IFCItem& it) { return it.isFloat; }) &&
        (!env.band || env.band(cursorY, strut.lineHeight).second - env.band(cursorY, strut.lineHeight).first >= childAvailable)) {
        constexpr int kMostLines = 10;
        // How many lines a measure makes, and how wide the last is; 0 when
        // something does not fit it.
        auto linesAt = [&](float width, float& last) {
            int count = 1;
            float x = indentOf(0, false);
            size_t start = 0;
            for (size_t i = 0; i < items.size(); ++i) {
                if (items[i].forceBreak) {
                    if (i + 1 < items.size()) { ++count; x = indentOf(1, true); start = i + 1; }
                    continue;
                }
                const bool space = isSpaceItem(items[i]) || items[i].dropped;
                if (!space && x + items[i].width - items[i].hangW > width + kFitSlack) {
                    size_t at = i;
                    while (at > start && !canBreakBetween(at - 1, at)) --at;
                    if (at == start) return 0;
                    ++count;
                    x = indentOf(1, false);
                    start = at;
                    for (size_t k = at; k < i; ++k) x += items[k].width;
                    if (x + items[i].width - items[i].hangW > width + kFitSlack) return 0;
                }
                x += items[i].width;
            }
            last = x;
            return count;
        };
        float last = 0;
        const int count = linesAt(childAvailable, last);
        const bool balance = wrapStyle == "balance";
        const float scrap = childAvailable * 0.25f;
        if (count > 1 && count <= kMostLines && (balance || last < scrap)) {
            float lo = 0, hi = childAvailable;
            for (int step = 0; step < 16 && hi - lo > 0.5f; ++step) {
                const float mid = (lo + hi) * 0.5f;
                if (linesAt(mid, last) != count) {
                    lo = mid;   // too narrow
                } else if (balance) {
                    measure = hi = mid;
                } else if (last >= scrap) {
                    measure = lo = mid;
                } else {
                    hi = mid;
                }
            }
        }
    }
    {
        // Each line is built in the band the floats leave free at its top.
        float lineY = cursorY;
        auto bandAt = [&](float y) {
            std::pair<float, float> band{0.0f, childAvailable};
            if (env.band) band = env.band(y, strut.lineHeight);
            return features.clearOfLetter(band, y);
        };
        auto [curL, curR] = bandAt(lineY);
        size_t lineStart = 0;
        float cursorX = 0;
        float drop = 0;
        // A line with no room beside the floats for its first `width` goes
        // below the first of them to end (CSS2 §9.5).
        auto dropLine = [&](float width, float room) {
            if (!env.floatsEnd || curR - curL >= childAvailable || width <= room + kFitSlack) return false;
            const float end = env.floatsEnd(lineY);
            if (end <= lineY) return false;
            drop += end - lineY;
            lineY = end;
            std::tie(curL, curR) = bandAt(lineY);
            return true;
        };
        auto emitLine = [&](size_t endIdx, bool brk) {
            if (!brk) features.endLine(endIdx);
            features.lineBuilt(endIdx);
            float w = 0;
            bool holdsBox = false;   // an inline-block, whatever its width
            for (size_t k = lineStart; k < endIdx; ++k) {
                if (!items[k].isFloat && !items[k].forceBreak) w += items[k].width;
                holdsBox |= items[k].isElement && !items[k].isFloat;
            }
            auto [a, b] = lineExtents(lineStart, endIdx);
            LineBounds lb{lineStart, endIdx, w};
            lb.maxHeight = a + b;
            lb.above = a;
            lb.left = curL;
            lb.avail = curR - curL;
            lb.endsWithBreak = brk;
            lb.holdsBox = holdsBox;
            lb.drop = std::exchange(drop, 0.0f);
            lines.push_back(lb);
            if (lines.size() == 1 && features.styledFirstLine()) features.undressFrom(endIdx);
            if (!env.anonymous || w > 0 || brk || holdsBox) lineY += lb.maxHeight;
            lineStart = endIdx;
            cursorX = 0;
            features.lineStarts(endIdx, brk);
            auto next = bandAt(lineY);
            curL = next.first;
            curR = next.second;
        };
        auto sumWidths = [&](size_t s, size_t e) {
            float w = 0;
            for (size_t k = s; k < e; ++k)
                if (!items[k].isFloat) w += items[k].width;
            return w;
        };
        auto split = [&](size_t i, float maxW, bool mustFit) {
            return splitTextItem(items, i, maxW, mustFit, boxes, pendingStatic, metrics);
        };
        for (size_t i = 0; i < items.size(); i++) {
            if (items[i].isFloat) {
                // A float met in the middle of a line goes on that line,
                // narrowing it, when it fits beside the content already
                // there (CSS2 §9.5.1: as high as possible, but not above the
                // current line box). One that does not fit is placed below
                // the line under construction. At a line start it sits at
                // the line's own top.
                float placeY = lineY;
                bool onThisLine = cursorX <= 0;
                if (!onThisLine) {
                    LayoutNode* flt = items[i].node;
                    layoutNode(flt, childAvailable, metrics);
                    const float fw = flt->box.fullWidth() + flt->box.margin.left +
                                     flt->box.margin.right;
                    const float lineAvail = (curR - curL) - lineIndent(lines.size());
                    // Collapsible white space ending the line so far renders
                    // no gap before the float: it does not count.
                    float used = cursorX;
                    size_t l = i;
                    while (l > lineStart && !isContent(l - 1)) --l;
                    if (l > lineStart) {
                        const IFCItem& last = items[l - 1];
                        if (!last.isElement && !last.preserved && !last.forceBreak) {
                            size_t n = 0;
                            while (n < last.text.size() && last.text[last.text.size() - 1 - n] == ' ') ++n;
                            used -= n == last.text.size() ? last.width
                                                          : std::min(last.width, last.spaceW * static_cast<float>(n));
                        }
                    }
                    onThisLine = used + fw <= lineAvail + kFitSlack;
                    if (!onThisLine) {
                        auto [a, b] = lineExtents(lineStart, i);
                        placeY = lineY + a + b;
                    }
                }
                if (env.placeFloat) env.placeFloat(items[i].node, placeY);
                if (onThisLine) {
                    auto b = bandAt(lineY);
                    curL = b.first;
                    curR = b.second;
                }
                continue;
            }
            if (items[i].forceBreak) {
                // <br>: terminate line after including the break marker so it
                // advances cursorY by a full line even if the line was empty.
                // Where nothing but the ends of inline elements comes after
                // the last one, they are on its line: `<pre><span>a\n</span>`
                // is one line, as `<pre>a\n` is.
                size_t next = i + 1;
                while (next < items.size() && items[next].edge != 0 && items[next].width == 0) ++next;
                if (next < items.size()) next = i + 1;
                emitLine(next, true);
                i = next - 1;
                continue;
            }
            if (lines.empty() && features.styledFirstLine()) features.dress(i);
            const float lineAvail = std::min(curR - curL, measure) -
                                    lineIndent(lines.size()) + (lines.empty() ? features.startHang() : 0.0f);
            // A collapsible space never forces a wrap: trailing whitespace
            // "hangs" past the line edge (CSS Text white-space processing)
            // rather than moving to the next line. It is still added to
            // cursorX so an interior space counts toward the next word's fit
            // test; the trailing-space trim below zeroes it for the final
            // line width. Preserved white space at the end of a run hangs the
            // same way.
            const bool curIsSpace = isSpaceItem(items[i]) || items[i].dropped;
            const float fitW = items[i].width - items[i].hangW;
            if (cursorX <= 0 && !curIsSpace && !(canWrap && items[i].breakMode == 2)) {
                // As far as the line may first break.
                float first = fitW;
                for (size_t k = i + 1; k < items.size() && !items[k].forceBreak && !(canWrap && canBreakBetween(k - 1, k)); ++k)
                    if (!items[k].isFloat) first += items[k].width;
                if (dropLine(first, lineAvail)) {
                    --i;
                    continue;
                }
            }
            if (canWrap && !curIsSpace && cursorX + fitW > lineAvail + kFitSlack &&
                cursorX + fitW - features.endRoom(i) > lineAvail + kFitSlack) {
                const int mode = items[i].breakMode;
                // A break inside this run is later than any before it.
                if (items[i].inner && features.cut(i, lineAvail - cursorX, cursorX <= 0)) {
                    emitLine(i + 1, false);
                    continue;
                }
                // (A box before it on the line takes no width perhaps, or less than none.)
                bool alone = cursorX <= 0;
                for (size_t k = lineStart; alone && k < i; ++k) alone = !items[k].isElement || items[k].isFloat;
                if (alone) {
                    // Alone at the start of its line and still too wide: a run
                    // that may break inside a word is cut at the line edge.
                    if (mode > 0) split(i, lineAvail, /*mustFit=*/false);
                } else {
                    // word-break: break-all — every character boundary is an
                    // opportunity, so the latest one is inside this run.
                    if (mode == 2 && split(i, lineAvail - cursorX, /*mustFit=*/true)) {
                        cursorX += items[i].width;
                        continue;
                    }
                    // Find the latest in-range break point at or before i.
                    size_t breakIdx = i;
                    bool cutBefore = false;
                    while (breakIdx > lineStart && !canBreakBetween(breakIdx - 1, breakIdx)) {
                        --breakIdx;
                        // An item that fits whole may hold a break of its own.
                        if (items[breakIdx].inner &&
                            features.cut(breakIdx, lineAvail - sumWidths(lineStart, breakIdx), false)) {
                            cutBefore = true;
                            break;
                        }
                    }
                    if (cutBefore) {
                        emitLine(breakIdx + 1, false);
                        // The cut moved this item to i + 1, the next one tried.
                        cursorX = sumWidths(breakIdx + 1, i + 1);
                        continue;
                    }
                    if (breakIdx == lineStart && items[i].inner &&
                        features.cut(i, lineAvail - cursorX, /*anywhere=*/true)) {
                        emitLine(i + 1, false);
                        continue;
                    }
                    if (breakIdx == lineStart) {
                        // No opportunity on the line: overflow-wrap lets the
                        // run break at the edge.
                        if (mode == 1 && split(i, lineAvail - cursorX, /*mustFit=*/true)) {
                            cursorX += items[i].width;
                            continue;
                        }
                        // Otherwise break at this item anyway. An open marker
                        // goes with its content; a close marker never starts
                        // a line.
                        breakIdx = i;
                        while (breakIdx > lineStart && items[breakIdx - 1].edge == +1)
                            --breakIdx;
                        if (items[i].edge == -1) breakIdx = lineStart;
                    }
                    if (breakIdx > lineStart) {
                        emitLine(breakIdx, false);
                        cursorX = sumWidths(breakIdx, i);
                        // Test item i again on the new line: it may still not
                        // fit, and may be cut.
                        --i;
                        continue;
                    }
                }
            }
            cursorX += items[i].width;
        }
        if (lineStart < items.size()) emitLine(items.size(), false);
    }

    // Collapsible whitespace at a soft-wrap boundary is removed: a run that
    // starts a wrapped line drops its leading space and a run that ends any
    // line drops its trailing space (CSS Text white-space processing).
    // Markers and floats at the line edge are looked through, and so is the
    // forced break ending a line. Adjust the line's width so alignment math
    // matches.
    for (auto& line : lines) {
        if (line.start >= line.end) continue;
        size_t f = line.start;
        while (f < line.end && !isContent(f)) ++f;
        if (f < line.end) {
            IFCItem& first = items[f];
            if (!first.isElement && !first.forceBreak && !first.preserved) {
                while (!first.text.empty() && first.text.front() == ' ') {
                    first.text.erase(first.text.begin());
                    float cut = first.text.empty() ? first.width
                                                   : std::min(first.width, first.spaceW);
                    first.width -= cut;
                    line.totalWidth = std::max(0.0f, line.totalWidth - cut);
                }
            }
        }
        size_t l = line.end;
        while (l > line.start && (!isContent(l - 1) || items[l - 1].dropped ||
                                  items[l - 1].forceBreak))
            --l;
        if (l > line.start) {
            IFCItem& last = items[l - 1];
            if (!last.isElement && !last.preserved) {
                while (!last.text.empty() && last.text.back() == ' ') {
                    last.text.pop_back();
                    float cut = last.text.empty() ? last.width
                                                  : std::min(last.width, last.spaceW);
                    last.width -= cut;
                    line.totalWidth = std::max(0.0f, line.totalWidth - cut);
                }
            }
        }
        const bool firstLine = &line == &lines.front();
        line.hangLeft = features.hangLine(firstLine, &line == &lines.back(), line.start, line.end,
                                          line.avail - lineIndent(static_cast<size_t>(&line - lines.data())),
                                          line.totalWidth);
    }

    // text-box-trim: the first line starts above the content box, and the
    // last ends below it, by what is trimmed.
    TextBoxTrim boxTrim;
    if (!env.anonymous && !lines.empty()) boxTrim = textBoxTrimOf(node, strut, fontSize, metrics);
    if (boxTrim.start) cursorY -= lines.front().above - boxTrim.over;

    // Position items per line with text-align offset.
    const bool rtlBase = (direction == "rtl");
    for (size_t lineIdx = 0; lineIdx < lines.size(); lineIdx++) {
        auto& line = lines[lineIdx];
        const float indent = lineIndent(lineIdx);
        cursorY += line.drop;

        if (env.anonymous && line.totalWidth <= 0 && !line.endsWithBreak && !line.holdsBox) {
            // Nothing on this line (collapsed white space, an empty inline
            // element): no line box. Markers still need a position for the
            // element boxes below.
            for (size_t i = line.start; i < line.end; ++i) {
                items[i].placedX = line.left + indent;
                items[i].placedBaseline = cursorY + line.above;
            }
            continue;
        }

        const std::string& align =
            lineIdx + 1 == lines.size() || line.endsWithBreak ? lastAlign : innerAlign;
        // Preserved white space ending the line hangs: it takes no part in
        // alignment, on a line a forced break ends only as far as it overflows.
        float hang = 0;
        for (size_t k = line.end; k > line.start; --k) {
            if (!isContent(k - 1) || items[k - 1].dropped || items[k - 1].forceBreak) continue;
            hang = items[k - 1].hangW;
            break;
        }
        float extraSpace = line.avail - indent - line.totalWidth;
        const bool softEnd = !line.endsWithBreak && lineIdx + 1 < lines.size();
        extraSpace += softEnd ? hang : std::clamp(-extraSpace, 0.0f, hang);
        float xOffset = 0;
        float gap = 0;
        JustifyPlan plan;
        if (extraSpace > 0) {
            if (align == "center") {
                xOffset = extraSpace / 2.0f;
            } else if (align == "right") {
                xOffset = extraSpace;
            } else if (align == "justify") {
                plan = planJustify(items, line.start, line.end, justifyMode(styleVal(node, Prop::TextJustify)));
                if (plan.gaps > 0) gap = extraSpace / static_cast<float>(plan.gaps);
                else if (direction == "rtl") xOffset = extraSpace;
            }
        } else if (direction == "rtl") {
            xOffset = extraSpace;   // what does not fit reaches out at the end, however aligned
        }
        float cursorX = line.left + indent + xOffset - line.hangLeft;

        float lineBaseline = cursorY + line.above;
        if (lineIdx == 0 && features.styledFirstLine())
            features.placedFirstLine(cursorX, lineBaseline, line.totalWidth);

        // Bidi visual reordering (UAX #9). The line's items are in logical
        // order; reordering turns that into the order they are painted in.
        // Two things decide an item's embedding level: the characters it
        // contains, resolved over the whole line by the metrics consumer, and
        // its own `direction` when that opposes the base.
        std::vector<size_t> order;
        order.reserve(line.end - line.start);
        {
            // Only content takes part in reordering. An element's open and
            // close markers are not characters: handed to bidi as excluded
            // items they would pin logical slots and split one directional
            // run in two. They follow the content they are next to instead,
            // on the side their element's direction puts them: a
            // left-to-right element opens before (left of) its first content
            // and closes after its last; a right-to-left element opens to the
            // right of its first content and closes to the left of its last.
            // Nested markers on one side stack outward.
            std::vector<size_t> content;
            std::vector<BidiItem> bidiItems;
            std::vector<std::vector<size_t>> before, after;
            std::vector<size_t> pendingBefore;   // left of the next content
            std::vector<size_t> pendingAfter;    // right of the next content, outermost first
            for (size_t i = line.start; i < line.end; i++) {
                const IFCItem& it = items[i];
                if (it.isFloat) continue;
                if (it.edge != 0 || it.dropped) {
                    const bool waiting = content.empty() || !pendingBefore.empty() ||
                                         !pendingAfter.empty();
                    if (it.edge == +1 && it.rtlEdge) {
                        pendingAfter.push_back(i);
                    } else if (it.edge == +1) {
                        pendingBefore.push_back(i);
                    } else if (it.edge == -1 && it.rtlEdge && !pendingAfter.empty() &&
                               items[pendingAfter.back()].node == it.node) {
                        // An empty right-to-left element: its end edge left of
                        // its start edge.
                        size_t open = pendingAfter.back();
                        pendingAfter.pop_back();
                        pendingBefore.push_back(i);
                        pendingBefore.push_back(open);
                    } else if (waiting) {
                        pendingBefore.push_back(i);
                    } else if (it.edge == -1 && it.rtlEdge) {
                        before.back().insert(before.back().begin(), i);
                    } else {
                        after.back().push_back(i);
                    }
                    continue;
                }
                content.push_back(i);
                before.push_back(std::move(pendingBefore));
                pendingBefore.clear();
                after.emplace_back(pendingAfter.rbegin(), pendingAfter.rend());
                pendingAfter.clear();
                BidiItem bi;
                bi.excluded = it.forceBreak;
                if (!it.forceBreak && it.node) {
                    if (it.isElement) bi.subtree = it.node;
                    else              bi.text = it.text;
                    bi.opposesBase =
                        ((styleVal(it.node, Prop::Direction) == "rtl") != rtlBase);
                }
                bidiItems.push_back(bi);
            }
            if (content.empty()) {
                order = pendingBefore;
                order.insert(order.end(), pendingAfter.rbegin(), pendingAfter.rend());
            } else {
                for (size_t p : pendingBefore) after.back().push_back(p);
                after.back().insert(after.back().end(), pendingAfter.rbegin(),
                                    pendingAfter.rend());
                for (int v : visualOrderForLine(bidiItems, rtlBase, metrics)) {
                    const size_t c = static_cast<size_t>(v);
                    order.insert(order.end(), before[c].begin(), before[c].end());
                    order.push_back(content[c]);
                    order.insert(order.end(), after[c].begin(), after[c].end());
                }
            }
        }

        for (size_t oi = 0; oi < order.size(); oi++) {
            size_t i = order[oi];
            auto& item = items[i];
            item.placedBaseline = lineBaseline;
            item.placedX = cursorX;
            item.placed = true;
            if (item.forceBreak) {
                if (item.node) {
                    // Position the <br> at line-end x with its natural font
                    // box hung on the line's baseline so its rect matches
                    // Chromium's getBoundingClientRect.
                    float brY = lineBaseline - item.baseline - item.shift;
                    if (brY < cursorY) brY = cursorY;
                    item.node->box.contentRect.x = cursorX;
                    item.node->box.contentRect.y = brY;
                    item.node->box.contentRect.width = 0;
                }
                continue;
            }
            if (item.edge != 0) {
                cursorX += item.width;
                continue;
            }
            if (item.dropped) {
                item.placed = false;
                continue;
            }
            if (item.node) {
                if (item.isElement) {
                    // Vertical position: align baselines by default;
                    // vertical-align top/middle/bottom position the margin
                    // box against the line box instead.
                    float yTop;
                    switch (item.valign) {
                        case 1: yTop = cursorY; break;
                        case 2: yTop = lineBaseline -
                            (item.height * 0.5f + strutXHeight * 0.5f); break;
                        case 3: yTop = cursorY + line.maxHeight - item.height; break;
                        default: yTop = lineBaseline - item.baseline - item.shift; break;
                    }
                    item.node->box.contentRect.x = cursorX + item.node->box.margin.left +
                        item.node->box.padding.left + item.node->box.border.left;
                    if (item.baselineFromContent && item.valign == 0) {
                        // Non-replaced inline laid out whole: `baseline` is
                        // measured from the content top — padding/border sit
                        // outside the line geometry and don't shift it.
                        item.node->box.contentRect.y = yTop;
                    } else {
                        item.node->box.contentRect.y = yTop + item.node->box.margin.top +
                            item.node->box.padding.top + item.node->box.border.top;
                    }
                    moveOnLine(item.node, childAvailable, fontSize);
                } else {
                    // Record the placed run so caret/selection geometry
                    // queries can map DOM offsets back to (x, y, w, h).
                    PlacedTextRun placed;
                    placed.x = cursorX + item.leadW;
                    placed.y = lineBaseline - item.baseline - item.shift;
                    placed.width = item.width - item.leadW - item.trailW;
                    placed.height = item.height;
                    placed.generated = item.generated;
                    if (item.part != 0) {
                        placed.part = item.part;
                        placed.fontSize = item.fontSize;
                        features.placedPart(item, placed);
                    }
                    placed.text = item.text;
                    placed.srcStart = item.srcStart;
                    placed.srcEnd = item.srcEnd;
                    auto& trs = item.node->box.textRuns;
                    auto& cr = item.node->box.contentRect;
                    auto record = [&](PlacedTextRun&& run) {
                        if (trs.empty()) {
                            cr = {run.x, run.y, run.width, run.height};
                        } else {
                            float left = std::min(cr.x, run.x);
                            float top  = std::min(cr.y, run.y);
                            float right = std::max(cr.x + cr.width, run.x + run.width);
                            float bottom = std::max(cr.y + cr.height, run.y + run.height);
                            cr = {left, top, right - left, bottom - top};
                        }
                        trs.push_back(std::move(run));
                    };
                    if (gap != 0 && !plan.items[i - line.start].cuts.empty()) {
                        const auto& cuts = plan.items[i - line.start].cuts;
                        for (auto& run : partRun(placed, item, cuts, gap, metrics)) record(std::move(run));
                        item.width += gap * static_cast<float>(cuts.size());
                    } else {
                        record(std::move(placed));
                    }
                }
            }
            cursorX += item.width;
            if (gap != 0 && plan.items[i - line.start].after) cursorX += gap;
        }
        placeRubyText(items, line.start, line.end);

        // The out-of-flow children among this line's items. An inline-level
        // one starts where the next item does, or at the end of the last line;
        // a block-level one would have broken the line, and starts below what
        // is before it.
        const bool endsHere = lineIdx + 1 == lines.size() && !line.endsWithBreak;
        for (auto& ps : pendingStatic) {
            if (ps.itemIndex == static_cast<size_t>(-1)) continue;
            const bool inLine = !rtlBase && styleVal(ps.node, Prop::WasInline) == "1";
            if (ps.itemIndex >= line.end && !(inLine && endsHere)) continue;
            size_t at = std::max(ps.itemIndex, line.start);
            float x = 0.0f, y = cursorY;
            if (inLine) {
                while (at < line.end && items[at].isFloat) ++at;
                x = at < line.end ? items[at].placedX : cursorX;
            } else {
                while (at > line.start && (!isContent(at - 1) || items[at - 1].dropped)) --at;
                if (at > line.start) y += line.maxHeight;
            }
            ps.node->staticPosX = x;
            ps.node->staticPosY = y;
            ps.node->staticPosPass = currentLayoutPass();
            ps.itemIndex = static_cast<size_t>(-1);   // placed
        }
        node->box.lineBoxes.push_back(
            {cursorY, line.maxHeight, line.left + indent, line.avail - indent});
        cursorY += line.maxHeight;
    }

    // Trailing out-of-flow children — nothing followed them, so they start
    // below the last line.
    for (auto& ps : pendingStatic) {
        if (ps.itemIndex == static_cast<size_t>(-1)) continue;
        ps.node->staticPosX = 0.0f;
        ps.node->staticPosY = cursorY;
        ps.node->staticPosPass = currentLayoutPass();
    }

    // The block's own baseline: the last line box's baseline, measured from
    // the content top (used when this block is an inline-block child of
    // another IFC).
    if (env.anonymous) {
        // (A block between others keeps the first and the last of them all.)
        float top = cursorY;
        bool last = true;
        for (size_t i = lines.size(); i-- > 0;) {
            const LineBounds& line = lines[i];
            if (line.totalWidth <= 0 && !line.endsWithBreak && !line.holdsBox) continue;
            top -= line.maxHeight;
            if (last) node->box.baselineOffset = top + line.above;
            last = false;
            if (i == 0 && !hasBaseline(node->box.firstBaselineOffset)) node->box.firstBaselineOffset = top + line.above;
            top -= line.drop;
        }
    } else if (!lines.empty()) {
        node->box.baselineOffset =
            (cursorY - lines.back().maxHeight) + lines.back().above;
        // And its first line's baseline, the first run that has one: what
        // flex and grid baseline alignment use (css-align-3 §9.1).
        if (!hasBaseline(node->box.firstBaselineOffset)) {
            float firstTop = cursorY;
            for (const auto& l : lines) firstTop -= l.maxHeight;
            node->box.firstBaselineOffset = firstTop + lines.front().above;
        }
    }

    if (boxTrim.end) cursorY -= lines.back().maxHeight - lines.back().above - boxTrim.under;

    if (boxes.empty()) {
        features.finish([](const LayoutNode*, float& ox, float& oy) { ox = oy = 0.0f; }, cursorY);
        return;
    }

    // Each flattened inline element's box: the union of its fragments. Its
    // own font strip on every line it touches (baseline - ascent to baseline
    // + descent — Chromium's inline fragment geometry) spanning from where
    // its content starts to where it ends; content taller than the strip
    // (an inline-block, a bigger font) overflows the box without growing it.
    for (auto& b : boxes) {
        // The marker on the element's left side ends where its content
        // starts; the one on its right side starts where its content ends.
        const IFCItem& leftMark = items[b.rtl ? b.close : b.open];
        const IFCItem& rightMark = items[b.rtl ? b.open : b.close];
        float left = leftMark.placedX + leftMark.width;
        float right = rightMark.placedX;
        float top = std::min(leftMark.placedBaseline, rightMark.placedBaseline) -
                    b.shift - b.ascent;
        float bottom = std::max(leftMark.placedBaseline, rightMark.placedBaseline) -
                       b.shift + b.descent;
        if (right < left) std::swap(left, right);
        for (size_t i = b.open + 1; i < b.close; ++i) {
            const IFCItem& it = items[i];
            if (!it.placed || it.forceBreak || it.isFloat) continue;
            float l = it.placedX;
            float r = l + it.width;
            if (it.edge != 0) { l = r = it.placedX; }
            left = std::min(left, l);
            right = std::max(right, r);
            top = std::min(top, it.placedBaseline - b.shift - b.ascent);
            bottom = std::max(bottom, it.placedBaseline - b.shift + b.descent);
        }
        b.x = left;
        b.y = top;
        b.w = right - left;
        b.h = bottom - top;
    }

    // Rebase everything inside an inline element into that element's content
    // coordinates (and the element itself into its parent's). Positions were
    // all written in the block's content coordinates above.
    std::unordered_map<const LayoutNode*, const InlineBox*> boxOf;
    boxOf.reserve(boxes.size());
    for (const auto& b : boxes) boxOf[b.node] = &b;
    auto originOf = [&](const LayoutNode* owner, float& ox, float& oy) {
        ox = oy = 0.0f;
        if (owner == node) return;
        auto it = boxOf.find(owner);
        if (it == boxOf.end()) return;
        ox = it->second->x;
        oy = it->second->y;
    };
    for (auto& b : boxes) {
        float ox, oy;
        originOf(b.owner, ox, oy);
        b.node->box.contentRect = {b.x - ox, b.y - oy, b.w, b.h};
        // (What is in it is placed from it, and so goes along.)
        moveOnLine(b.node, childAvailable, fontSize);
        // The strip hangs its ascent above the baseline by construction; a
        // parent line aligns this element by it.
        b.node->box.baselineOffset = b.ascent;
    }
    // Text nodes collect several runs; shift each node once.
    std::unordered_map<const LayoutNode*, bool> shifted;
    for (const auto& it : items) {
        if (!it.node || it.edge != 0 || it.owner == node || !it.placed) continue;
        if (shifted.count(it.node)) continue;
        shifted[it.node] = true;
        float ox, oy;
        originOf(it.owner, ox, oy);
        auto& box = it.node->box;
        box.contentRect.x -= ox;
        box.contentRect.y -= oy;
        for (auto& run : box.textRuns) { run.x -= ox; run.y -= oy; }
    }
    for (auto& ps : pendingStatic) {
        if (ps.owner == node) continue;
        float ox, oy;
        originOf(ps.owner, ox, oy);
        ps.node->staticPosX -= ox;
        ps.node->staticPosY -= oy;
    }
    features.finish(originOf, cursorY);
}

} // namespace htmlayout::layout
