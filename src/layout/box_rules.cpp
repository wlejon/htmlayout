#include "layout/box_rules.h"
#include "layout/containment.h"
#include "layout/style_cache.h"
#include <cctype>
#include <string>
#include <string_view>

namespace htmlayout::layout {

bool overflowStyleClips(const LayoutNode* node) {
    auto check = [](const std::string& v) {
        return !v.empty() && v != "visible";
    };
    if (check(styleVal(node, Prop::Overflow))) return true;
    if (check(styleVal(node, Prop::OverflowX))) return true;
    if (check(styleVal(node, Prop::OverflowY))) return true;
    return false;
}

// CSS 2.1 §11.1.1: the root element's `overflow` propagates to the viewport,
// and when the root computes to `visible` the <body> donates in its place. The
// donor is left behaving as `visible` itself — the viewport does that clipping,
// not the element.
//
// Hit testing has to honour that, because paint does. A page whose body is
// `overflow: hidden` with absolutely positioned children — the whole three.js
// editor, and every other app laid out that way — gives body a zero-height box,
// so treating body as a clipper rejects the entire document at the first step:
// the UI paints perfectly and swallows every click.
static bool overflowBelongsToViewport(const LayoutNode* node) {
    const LayoutNode* parent = node->parent();
    if (!parent) return true;                   // the root element itself
    if (parent->parent()) return false;         // deeper than <body>

    std::string_view tag = node->tagName();
    if (tag.size() != 4) return false;
    for (size_t i = 0; i < 4; ++i) {
        if (std::tolower(static_cast<unsigned char>(tag[i])) != "body"[i]) return false;
    }

    // The root donates first; <body> only gets to when the root is visible.
    return !overflowStyleClips(parent);
}

bool isPositionedNode(const LayoutNode* node) {
    const std::string& p = styleVal(node, Prop::Position);
    return p == "relative" || p == "absolute" || p == "fixed" || p == "sticky";
}

bool clipsHitTesting(const LayoutNode* node) {
    if (!overflowStyleClips(node)) return false;
    return !overflowBelongsToViewport(node);
}

// CSS Transforms §3 and CSS Containment: a transform, a filter, a perspective,
// or paint containment all take the job away from the viewport. Without one of
// these, a fixed box is positioned against the viewport and no ancestor's
// `overflow` can clip it.
bool establishesFixedContainingBlock(const LayoutNode* node) {
    auto set = [node](Prop p) {
        const std::string& v = styleVal(node, p);
        return !v.empty() && v != "none";
    };
    if (set(Prop::Transform) || set(Prop::Translate) || set(Prop::Rotate) || set(Prop::Scale) || set(Prop::OffsetPath) ||
        set(Prop::Filter) || set(Prop::BackdropFilter) || set(Prop::Perspective) ||
        styleVal(node, Prop::TransformStyle) == "preserve-3d")
        return true;
    if (const std::string& w = styleVal(node, Prop::WillChange); !w.empty() && w != "auto") {
        for (const char* later : {"transform", "translate", "rotate", "scale", "offset-path", "filter", "perspective"})
            if (w.find(later) != std::string::npos) return true;
    }
    const Containment c = containmentOf(node);
    return c.layout || c.paint;
}

}  // namespace htmlayout::layout
