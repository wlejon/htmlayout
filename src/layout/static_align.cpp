// The static position of an out-of-flow child of a flex or grid container:
// where it would stand as the container's only item (Flexbox §4.1, Grid §9.2).
#include "layout/abs_internal.h"
#include "layout/grid_plan.h"
#include "layout/style_cache.h"
#include <string>

namespace htmlayout::layout {

namespace {

// Self-alignment of a box that does not stretch here: normal and stretch start.
Alignment selfOf(const LayoutNode* child, Prop self, const LayoutNode* parent, Prop items) {
    const std::string& own = styleVal(child, self);
    return parseAlignment(own.empty() || own == "auto" ? styleVal(parent, items) : own);
}

}  // namespace

bool staticInContainer(const LayoutNode* child, float& x, float& y) {
    const LayoutNode* parent = child->parent();
    if (!parent) return false;
    const std::string& display = styleVal(parent, Prop::Display);
    const bool flex = display == "flex" || display == "inline-flex";
    if (!flex && display != "grid" && display != "inline-grid") return false;

    const LayoutBox& b = child->box;
    const float freeX = parent->box.contentRect.width - b.fullWidth() - b.margin.left - b.margin.right;
    const float freeY = parent->box.contentRect.height - b.fullHeight() - b.margin.top - b.margin.bottom;
    const bool rtl = styleVal(parent, Prop::Direction) == "rtl";
    if (!flex) {
        x = alignedOffset(selfOf(child, Prop::JustifySelf, parent, Prop::JustifyItems), freeX, rtl);
        y = alignedOffset(selfOf(child, Prop::AlignSelf, parent, Prop::AlignItems), freeY, false);
        if (rtl) x = freeX - x;
        return true;
    }

    const std::string& direction = styleVal(parent, Prop::FlexDirection);
    const bool column = direction.starts_with("column"), reverse = direction.ends_with("-reverse");
    // The flex-start of each axis is its far side in a reversed one; `start`
    // stays with the writing direction.
    const auto offset = [](Alignment a, float free, bool reversed, bool flip) {
        if (reversed) {
            if (a.at.empty() || a.at == "normal" || a.at == "flex-start" || a.at == "stretch" || a.at == "space-between") a.at = "end";
            else if (a.at == "flex-end") a.at = "start";
        }
        return alignedOffset(a, free, flip);
    };
    Alignment main = parseAlignment(styleVal(parent, Prop::JustifyContent));
    // One item: space-around and space-evenly centre it, where it fits.
    if (main.at == "space-around" || main.at == "space-evenly") main = {"center", true};
    if (column && (main.at == "left" || main.at == "right")) main.at = "start";
    Alignment cross = selfOf(child, Prop::AlignSelf, parent, Prop::AlignItems);
    if (cross.at == "left" || cross.at == "right") cross.at = "start";
    const bool wrapReverse = styleVal(parent, Prop::FlexWrap) == "wrap-reverse";
    if (column) {
        y = offset(main, freeY, reverse, false);
        x = offset(cross, freeX, wrapReverse, false);
    } else {
        x = offset(main, freeX, reverse, rtl);
        y = offset(cross, freeY, wrapReverse, false);
    }
    if (rtl) x = freeX - x;
    return true;
}

} // namespace htmlayout::layout
