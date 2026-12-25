#include "layout/ruby.h"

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

namespace ifc {

namespace {

bool isText(const IFCItem& it) {
    return !it.isElement && !it.forceBreak && !it.isFloat && it.edge == 0 && !it.dropped && it.family;
}

} // namespace

void addRubyText(std::vector<IFCItem>& items, size_t base, LayoutNode* rt, const InlineCtx& c, int id,
                 float available, TextMetrics& metrics) {
    // White space between the base and the annotation is not shown.
    while (items.size() > base && isSpaceItem(items.back())) items.pop_back();

    layoutNode(rt, available, metrics);
    const LayoutBox& box = rt->box;
    const float width = box.fullWidth() + box.margin.left + box.margin.right;
    const float height = box.fullHeight() + box.margin.top + box.margin.bottom;

    float baseWidth = 0, above = 0, below = 0;
    bool any = false;
    IFCItem* first = nullptr;
    IFCItem* last = nullptr;
    for (size_t i = base; i < items.size(); ++i) {
        IFCItem& it = items[i];
        baseWidth += it.width;
        if (it.ruby == 0) it.ruby = id;
        it.breakMode = 0;
        if (it.edge != 0 || it.isFloat || it.forceBreak || it.height <= 0) continue;
        const float up = (it.isElement ? it.above : it.baseline) + it.shift;
        const float down = (it.isElement ? it.below : it.height - it.baseline) - it.shift;
        above = any ? std::max(above, up) : up;
        below = any ? std::max(below, down) : down;
        any = true;
        if (!isText(it)) continue;
        if (!first) first = &it;
        last = &it;
    }
    if (!any) {
        above = c.strut.ascent + c.shift;
        below = c.strut.descent - c.shift;
    }

    IFCItem item{};
    if (const float room = width - baseWidth; room > 0) {
        if (first) {
            const bool rtl = styleVal(c.box, Prop::Direction) == "rtl";
            const bool atStart = styleVal(rt->computedStyle(), "ruby-align") == "start";
            const float left = !atStart ? room * 0.5f : rtl ? room : 0.0f;
            if (rtl) std::swap(first, last);
            first->leadW += left;
            first->width += left;
            last->trailW += room - left;
            last->width += room - left;
        } else {
            item.width = room;
        }
    }
    item.height = height;
    item.node = rt;
    item.owner = c.box;
    item.isElement = true;
    item.ruby = id;
    item.rubyText = true;
    if (styleVal(rt->computedStyle(), "ruby-position").find("under") != std::string::npos) {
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

void placeRubyText(std::vector<IFCItem>& items, size_t start, size_t end) {
    for (size_t i = start; i < end; ++i) {
        const IFCItem& text = items[i];
        if (!text.rubyText || !text.placed) continue;
        float left = text.placedX, right = text.placedX + text.width;
        for (size_t k = i; k-- > start;) {
            const IFCItem& it = items[k];
            if (it.ruby == 0 && it.edge == 0) break;
            if (it.ruby != text.ruby || it.edge != 0 || !it.placed) continue;
            left = std::min(left, it.placedX);
            right = std::max(right, it.placedX + it.width);
        }
        LayoutBox& box = text.node->box;
        const float width = box.fullWidth() + box.margin.left + box.margin.right;
        float x = left + (right - left - width) * 0.5f;
        if (styleVal(text.node->computedStyle(), "ruby-align") == "start")
            x = styleVal(text.owner, Prop::Direction) == "rtl" ? right - width : left;
        box.contentRect.x = x + box.margin.left + box.border.left + box.padding.left;
    }
}

} // namespace ifc
} // namespace htmlayout::layout
