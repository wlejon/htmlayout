#include "layout/anchor.h"
#include "layout/box_rules.h"
#include "layout/style_cache.h"
#include <algorithm>
#include <vector>

namespace htmlayout::layout {

namespace {

// Sums the plain content origins of a node and its ancestors: where the
// absolute pass counts from.
PaintShift plainOrigin(const LayoutNode* node) {
    PaintShift at;
    for (const LayoutNode* p = node; p; p = p->parent()) {
        at.x += p->box.contentRect.x;
        at.y += p->box.contentRect.y;
    }
    return at;
}

bool holdsAbsolute(const LayoutNode* node) {
    const std::string& pos = styleVal(node, Prop::Position);
    return pos == "relative" || pos == "absolute" || pos == "fixed" || pos == "sticky" ||
           establishesFixedContainingBlock(node);
}

// Is the anchor out of sight: hidden itself, or wholly clipped by a box between
// it and `block`, the containing block of what hangs on it?
bool anchorOutOfSight(const LayoutNode* anchor, const LayoutNode* block) {
    if (styleVal(anchor, Prop::Visibility) != "visible") return true;
    for (const LayoutNode* p = anchor; p; p = p->parent())
        if (p->box.anchor && p->box.anchor->hidden) return true;

    std::vector<const LayoutNode*> above;   // the containing block and up: they clip both
    for (const LayoutNode* p = block; p; p = p->parent()) above.push_back(p);

    const PaintShift at = plainOrigin(anchor), moved = paintShift(anchor, true);
    const LayoutBox& ab = anchor->box;
    Rect r{at.x + moved.x - ab.padding.left - ab.border.left, at.y + moved.y - ab.padding.top - ab.border.top,
           ab.fullWidth(), ab.fullHeight()};

    // An out-of-flow box is not clipped by what is between it and its own
    // containing block.
    enum class Seeking { None, Absolute, Fixed } seeking = Seeking::None;
    for (const LayoutNode* p = anchor; p; p = p->parent()) {
        if (p != anchor) {
            if (std::find(above.begin(), above.end(), p) != above.end()) return false;
            const bool found = seeking == Seeking::None ||
                               (seeking == Seeking::Fixed ? establishesFixedContainingBlock(p) : holdsAbsolute(p));
            if (!found) continue;
            seeking = Seeking::None;
            if (clipsHitTesting(p)) {
                const PaintShift o = plainOrigin(p), s = paintShift(p, true);
                const LayoutBox& b = p->box;
                const float left = o.x + s.x - b.padding.left, top = o.y + s.y - b.padding.top;
                const float right = left + b.contentRect.width + b.padding.left + b.padding.right;
                const float bottom = top + b.contentRect.height + b.padding.top + b.padding.bottom;
                const float x0 = std::max(r.x, left), x1 = std::min(r.x + r.width, right);
                const float y0 = std::max(r.y, top), y1 = std::min(r.y + r.height, bottom);
                if (x1 < x0 || y1 < y0 || (x1 == x0 && r.width > 0.0f) || (y1 == y0 && r.height > 0.0f)) return true;
                r = {x0, y0, x1 - x0, y1 - y0};
            }
        }
        if (p->paintsInTopLayer()) return false;
        const std::string& pos = styleVal(p, Prop::Position);
        if (pos == "fixed") seeking = Seeking::Fixed;
        else if (pos == "absolute") seeking = Seeking::Absolute;
    }
    return false;
}

}  // namespace

PaintShift paintShift(const LayoutNode* node, bool own) {
    std::vector<const LayoutNode*> path;
    for (const LayoutNode* p = node; p; p = p->parent()) path.push_back(p);
    PaintShift view;
    if (!path.empty()) path.back()->viewportScrollPx(view.x, view.y);
    PaintShift at{-view.x, -view.y};
    bool underFixedBlock = false;
    for (size_t i = path.size(); i-- > 0;) {
        const LayoutNode* p = path[i];
        const std::string& pos = styleVal(p, Prop::Position);
        // A fixed box and the top layer paint at the plain sum, whatever has
        // scrolled round them.
        if (p->paintsInTopLayer()) {
            at = pos == "fixed" ? PaintShift{} : PaintShift{-view.x, -view.y};
            underFixedBlock = false;
        } else if (pos == "fixed" && !underFixedBlock) {
            at = {};
        }
        if (pos == "sticky") {
            float dx = 0.0f, dy = 0.0f;
            p->stickyOffsetPx(dx, dy);
            at.x += dx;
            at.y += dy;
        }
        if (p->box.anchor && (own || p != node)) {
            at.x += p->box.anchor->dx;
            at.y += p->box.anchor->dy;
        }
        if (p == node) break;
        underFixedBlock = underFixedBlock || establishesFixedContainingBlock(p);
        at.x -= p->scrollLeftPx();
        at.y -= p->scrollTopPx();
    }
    return at;
}

AnchorFollow followAnchor(LayoutNode* node) {
    AnchorFollow out;
    AnchorPlacement* a = node->box.anchor.get();
    if (!a) return out;

    const PaintShift own = paintShift(node, false);
    const auto offsetOf = [&own](const AnchorStance& s) {
        PaintShift d;
        if (!s.anchor || (!s.followX && !s.followY)) return d;
        const PaintShift at = paintShift(s.anchor, true);
        if (s.followX) d.x = at.x - own.x - s.snapX;
        if (s.followY) d.y = at.y - own.y - s.snapY;
        return d;
    };
    const PaintShift d = offsetOf(a->stance);
    const bool fits = a->stance.fits(d.x, d.y);
    const bool hidden = a->missing || (a->hideOnOverflow && !fits) ||
                        (a->hideWithAnchor && a->stance.anchor && anchorOutOfSight(a->stance.anchor, a->block));
    if (a->hasOptions) {
        out.relayout = a->fitted && !fits;
        for (const AnchorStance& s : a->refused) {
            if (out.relayout) break;
            const PaintShift o = offsetOf(s);
            out.relayout = s.fits(o.x, o.y);
        }
    }
    if (d.x == a->dx && d.y == a->dy && hidden == a->hidden) return out;
    out.changed = true;
    if (d.x != a->dx || d.y != a->dy) {
        // It is hit elsewhere than its bounds say: nothing above it may be
        // pruned by them until a layout derives them again.
        for (LayoutNode* p = node->parent(); p; p = p->parent()) p->box.hitBounds.width = -1.0f;
    }
    a->dx = d.x;
    a->dy = d.y;
    a->hidden = hidden;
    return out;
}

}  // namespace htmlayout::layout
