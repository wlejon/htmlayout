#include "layout/ruby.h"

#include "layout/flow_axes.h"
#include "layout/formatting_context.h"
#include "layout/style_cache.h"
#include "layout/style_util.h"

#include <algorithm>
#include <string>
#include <utility>

namespace htmlayout::layout {

// Layout reads `ruby` as inline and `ruby-text` as inline-block
// (style_cache.cpp); the style itself says which they are.
bool isRubyText(const LayoutNode* node, const LayoutNode* parent) {
    return node && parent && !node->isTextNode() && styleVal(node->computedStyle(), "display") == "ruby-text" &&
           styleVal(parent->computedStyle(), "display") == "ruby";
}

bool isBesideBase(const LayoutNode* rubyText) {
    return styleVal(rubyText->computedStyle(), "ruby-position") == "inter-character" && crossesFlow(rubyText);
}

namespace ifc {

namespace {

bool isText(const IFCItem& it) {
    return !it.isElement && !it.forceBreak && !it.isFloat && it.edge == 0 && !it.dropped && it.family;
}

// An annotation over or under its base.
bool isOver(const IFCItem& it) { return it.rubyText && it.valign == 0 && !isBesideBase(it.node); }

float outerWidth(const LayoutNode* rt) { return rt->box.fullWidth() + rt->box.margin.left + rt->box.margin.right; }

bool atStart(const LayoutNode* rt) { return styleVal(rt->computedStyle(), "ruby-align") == "start"; }

bool isRtl(const LayoutNode* box) { return styleVal(box, Prop::Direction) == "rtl"; }

// The first item of the pair whose annotation is item `text`, not before `start`.
size_t pairStart(const std::vector<IFCItem>& items, size_t text, size_t start) {
    size_t first = text;
    for (size_t k = text; k-- > start;) {
        if (items[k].ruby == 0 && items[k].edge == 0) break;
        if (items[k].ruby == items[text].ruby) first = k;
        else if (items[k].edge == 0 && items[k].owner == items[text].owner) break;
    }
    return first;
}

// Gives the text of items [from, to) `room` more, on the sides ruby-align says.
// The annotation `text` takes it where there is none.
void widen(std::vector<IFCItem>& items, size_t from, size_t to, float room, IFCItem& text) {
    if (room <= 0) return;
    IFCItem* first = nullptr;
    IFCItem* last = nullptr;
    for (size_t i = from; i < to; ++i) {
        if (!isText(items[i])) continue;
        if (!first) first = &items[i];
        last = &items[i];
    }
    if (!first) {
        text.width += room;
        return;
    }
    const bool rtl = isRtl(text.owner);
    const float left = !atStart(text.node) ? room * 0.5f : rtl ? room : 0.0f;
    if (rtl) std::swap(first, last);
    first->leadW += left;
    first->width += left;
    last->trailW += room - left;
    last->width += room - left;
}

// How far the placed base of annotation `text` reaches.
std::pair<float, float> baseOf(const std::vector<IFCItem>& items, size_t text, size_t start) {
    const IFCItem& own = items[text];
    float left = own.placedX, right = own.placedX + own.width;
    for (size_t k = pairStart(items, text, start); k < text; ++k) {
        const IFCItem& it = items[k];
        if (it.edge != 0 || !it.placed) continue;
        left = std::min(left, it.placedX + it.joinW);
        right = std::max(right, it.placedX + it.width);
    }
    return {left, right};
}

void placeAt(const IFCItem& text, float x) {
    LayoutBox& box = text.node->box;
    box.contentRect.x = x + box.margin.left + box.border.left + box.padding.left;
}

} // namespace

void addRubyText(std::vector<IFCItem>& items, size_t base, LayoutNode* rt, const InlineCtx& c, int id,
                 float available, TextMetrics& metrics) {
    // White space between the base and the annotation is not shown.
    while (items.size() > base && isSpaceItem(items.back())) items.pop_back();

    layoutNode(rt, available, metrics);
    const LayoutBox& box = rt->box;
    const float height = box.fullHeight() + box.margin.top + box.margin.bottom;

    float above = 0, below = 0;
    bool any = false;
    for (size_t i = base; i < items.size(); ++i) {
        IFCItem& it = items[i];
        if (it.ruby == 0) it.ruby = id;
        it.breakMode = 0;
        if (it.edge != 0 || it.isFloat || it.forceBreak || it.height <= 0) continue;
        const float up = (it.isElement ? it.above : it.baseline) + it.shift;
        const float down = (it.isElement ? it.below : it.height - it.baseline) - it.shift;
        above = any ? std::max(above, up) : up;
        below = any ? std::max(below, down) : down;
        any = true;
    }
    if (!any) {
        above = c.strut.ascent + c.shift;
        below = c.strut.descent - c.shift;
    }

    IFCItem item{};
    item.height = height;
    item.node = rt;
    item.owner = c.box;
    item.isElement = true;
    item.ruby = id;
    item.rubyText = true;
    if (isBesideBase(rt)) {
        const float middle = (above - below) * 0.5f;
        item.width = outerWidth(rt);
        item.baseline = item.above = middle + height * 0.5f;
        item.below = height - item.above;
    } else if (styleVal(rt->computedStyle(), "ruby-position").find("under") != std::string::npos) {
        item.baseline = -below;
        item.above = -below;
        item.below = below + height;
    } else {
        item.baseline = above + height;
        item.above = above + height;
        item.below = -above;
    }
    items.push_back(std::move(item));
}

void finishRuby(std::vector<IFCItem>& items, size_t start, const InlineCtx& c) {
    struct Pair { size_t from, text; float room; };
    std::vector<Pair> pairs;
    float room = 0;     // of all the annotations together
    bool fits = true;   // each its own base
    for (size_t i = start; i < items.size(); ++i) {
        if (!isOver(items[i]) || items[i].owner != c.box) continue;
        const size_t from = pairStart(items, i, start);
        float width = 0;
        for (size_t k = from; k < i; ++k) width += items[k].width;
        pairs.push_back({from, i, outerWidth(items[i].node) - width});
        room += pairs.back().room;
        fits = fits && pairs.back().room <= 0;
    }
    if (pairs.empty()) return;
    const std::string& merge = styleVal(c.box->computedStyle(), "ruby-merge");
    if (pairs.size() > 1 && (merge == "merge" || (merge == "auto" && !fits))) {
        for (const Pair& p : pairs) items[p.text].rubyMerged = true;
        widen(items, pairs.front().from, pairs.back().text, room, items[pairs.back().text]);
        return;
    }
    for (const Pair& p : pairs) widen(items, p.from, p.text, p.room, items[p.text]);
}

bool overhangRubies(std::vector<IFCItem>& items) {
    // The text beside item `at` on one side, when an annotation of `base` may
    // stand over it.
    const auto beside = [&](size_t at, int step, const IFCItem& base) -> IFCItem* {
        for (size_t i = at + static_cast<size_t>(step); i < items.size(); i += static_cast<size_t>(step)) {
            IFCItem& it = items[i];
            if ((it.edge != 0 && it.width == 0) || (it.dropped && it.width == 0)) continue;
            const bool under = isText(it) && it.ruby == 0 && it.part == 0 && !it.text.empty() && !isSpaceItem(it) &&
                               it.fontSize <= base.fontSize;
            return under ? &it : nullptr;
        }
        return nullptr;
    };
    bool any = false;
    for (size_t i = 0; i < items.size(); ++i) {
        if (!isOver(items[i])) continue;
        const LayoutNode* rt = items[i].node;
        if (styleVal(rt->computedStyle(), "ruby-overhang") == "none") continue;
        const float most = resolveLength(styleVal(rt, Prop::FontSize), 16.0f, 16.0f) * 0.5f;
        const size_t from = pairStart(items, i, 0);
        IFCItem* first = nullptr;
        IFCItem* last = nullptr;
        for (size_t k = from; k < i; ++k) {
            if (!isText(items[k])) continue;
            if (!first) first = &items[k];
            last = &items[k];
        }
        if (!first) continue;
        if (IFCItem* before = first->leadW > 0 ? beside(from, -1, *first) : nullptr) {
            const float over = std::min({most, first->leadW, before->width * 0.5f});
            first->leadW -= over;
            first->width -= over;
            first->joinW -= over;
            any = true;
        }
        if (IFCItem* after = last->trailW > 0 ? beside(i, 1, *last) : nullptr) {
            const float over = std::min({most, last->trailW, after->width * 0.5f});
            after->leadW -= over;
            after->width -= over;
            after->joinW -= over;
            any = true;
        }
    }
    return any;
}

void placeRubyText(std::vector<IFCItem>& items, size_t start, size_t end) {
    for (size_t i = start; i < end; ++i) {
        const IFCItem& text = items[i];
        if (!text.placed || !isOver(text)) continue;
        auto [left, right] = baseOf(items, i, start);
        float width = outerWidth(text.node);
        // The others of the row on this line.
        std::vector<size_t> row{i};
        if (text.rubyMerged) {
            for (size_t k = i + 1; k < end; ++k) {
                if (!items[k].rubyText || items[k].owner != text.owner) continue;
                if (!items[k].rubyMerged || !items[k].placed) break;
                const auto [l, r] = baseOf(items, k, start);
                left = std::min(left, l);
                right = std::max(right, r);
                width += outerWidth(items[k].node);
                row.push_back(k);
            }
        }
        const bool rtl = isRtl(text.owner);
        float x = left + (right - left - width) * 0.5f;
        if (atStart(text.node)) x = rtl ? right - width : left;
        if (rtl) std::reverse(row.begin(), row.end());
        for (const size_t k : row) {
            placeAt(items[k], x);
            x += outerWidth(items[k].node);
        }
        i = std::max(row.front(), row.back());
    }
}

} // namespace ifc
} // namespace htmlayout::layout
