#include "test_hittest.h"
#include "test_helpers.h"
#include "layout/box.h"
#include "layout/formatting_context.h"
#include "layout/hit_3d.h"
#include "layout/text_geometry.h"
#include <cmath>
#include <limits>
#include <unordered_map>

using namespace htmlayout::layout;
using namespace htmlayout::css;

struct HitMockNode : public LayoutNode {
    std::string tag;
    bool isText = false;
    std::string text;
    HitMockNode* parentNode = nullptr;
    std::vector<LayoutNode*> childNodes;
    ComputedStyle style;

    std::string_view tagName() const override { return tag; }
    bool isTextNode() const override { return isText; }
    std::string_view textContent() const override { return text; }
    LayoutNode* parent() const override { return parentNode; }
    std::span<LayoutNode* const> children() const override {
        return childNodes;
    }
    const ComputedStyle& computedStyle() const override { return style; }
    void addChild(HitMockNode* c) { c->parentNode = this; childNodes.push_back(c); }
};

struct HitTextMetrics : public TextMetrics {
    float measureWidth(std::string_view t, std::string_view, float, std::string_view) override {
        return static_cast<float>(t.size()) * 10.0f;
    }
    float lineHeight(std::string_view, float, std::string_view) override { return 20.0f; }
};

static void initBlock(HitMockNode& n, const std::string& tagName = "div") {
    n.tag = tagName;
    n.style["display"] = "block";
    n.style["position"] = "static";
    n.style["width"] = "auto"; n.style["height"] = "auto";
    n.style["min-width"] = "0"; n.style["min-height"] = "0";
    n.style["max-width"] = "none"; n.style["max-height"] = "none";
    n.style["margin-top"] = "0"; n.style["margin-right"] = "0";
    n.style["margin-bottom"] = "0"; n.style["margin-left"] = "0";
    n.style["padding-top"] = "0"; n.style["padding-right"] = "0";
    n.style["padding-bottom"] = "0"; n.style["padding-left"] = "0";
    n.style["border-top-width"] = "0"; n.style["border-right-width"] = "0";
    n.style["border-bottom-width"] = "0"; n.style["border-left-width"] = "0";
    n.style["border-top-style"] = "none"; n.style["border-right-style"] = "none";
    n.style["border-bottom-style"] = "none"; n.style["border-left-style"] = "none";
    n.style["box-sizing"] = "content-box";
    n.style["font-size"] = "16px"; n.style["overflow"] = "visible";
}

static void testHitBasic() {
    printf("--- HitTest: basic ---\n");
    HitMockNode root; initBlock(root);
    root.style["width"] = "200px";
    root.style["height"] = "100px";

    HitTextMetrics m;
    layoutTree(&root, 200, m);

    check(hitTest(&root, 50, 50) == &root, "hit inside root");
    check(hitTest(&root, 250, 50) == nullptr, "miss outside root");
    check(hitTest(&root, 50, 150) == nullptr, "miss below root");
}

static void testHitChild() {
    printf("--- HitTest: child ---\n");
    HitMockNode root; initBlock(root);
    HitMockNode child; initBlock(child);
    child.style["height"] = "50px";
    root.addChild(&child);

    HitTextMetrics m;
    layoutTree(&root, 400, m);

    check(hitTest(&root, 100, 25) == &child, "hit child");
    check(hitTest(&root, 100, 60) == nullptr, "miss below child (root has auto height = 50)");
}

static void testHitNestedChildren() {
    printf("--- HitTest: nested children ---\n");
    HitMockNode root; initBlock(root);
    HitMockNode parent; initBlock(parent);
    parent.style["height"] = "100px";
    HitMockNode child; initBlock(child);
    child.style["height"] = "40px";
    parent.addChild(&child);
    root.addChild(&parent);

    HitTextMetrics m;
    layoutTree(&root, 400, m);

    check(hitTest(&root, 100, 20) == &child, "hit deepest child");
    check(hitTest(&root, 100, 60) == &parent, "hit parent (below child)");
}

static void testHitSiblingZOrder() {
    printf("--- HitTest: z-order (later sibling on top) ---\n");
    HitMockNode root; initBlock(root);
    HitMockNode c1; initBlock(c1, "first");
    c1.style["height"] = "80px";
    HitMockNode c2; initBlock(c2, "second");
    c2.style["height"] = "80px";
    root.addChild(&c1);
    root.addChild(&c2);

    HitTextMetrics m;
    layoutTree(&root, 400, m);

    // c1 at y=0..80, c2 at y=80..160
    check(hitTest(&root, 100, 40) == &c1, "hit first child");
    check(hitTest(&root, 100, 120) == &c2, "hit second child");
}

static void testHitDisplayNone() {
    printf("--- HitTest: display none ---\n");
    HitMockNode root; initBlock(root);
    root.style["height"] = "100px";
    HitMockNode hidden; initBlock(hidden);
    hidden.style["display"] = "none";
    hidden.style["height"] = "100px";
    root.addChild(&hidden);

    HitTextMetrics m;
    layoutTree(&root, 400, m);

    // Hidden element should not be hit
    check(hitTest(&root, 100, 50) == &root, "display:none not hit-testable");
}

static void testHitPointerEventsNone() {
    printf("--- HitTest: pointer-events none ---\n");
    HitMockNode root; initBlock(root);
    HitMockNode child; initBlock(child);
    child.style["height"] = "50px";
    child.style["pointer-events"] = "none";
    root.addChild(&child);

    HitTextMetrics m;
    layoutTree(&root, 400, m);

    // pointer-events:none should pass through to parent
    check(hitTest(&root, 100, 25) == &root, "pointer-events:none passes through to parent");
}

static void testHitPointerEventsNoneParent() {
    printf("--- HitTest: pointer-events none on parent, auto on child ---\n");
    // Common overlay pattern: wrapper opts out of hit-testing so siblings
    // underneath stay clickable, and interactive children opt back in.
    HitMockNode root; initBlock(root);
    HitMockNode overlay; initBlock(overlay);
    overlay.style["height"] = "100px";
    overlay.style["pointer-events"] = "none";
    HitMockNode button; initBlock(button);
    button.style["height"] = "30px";
    button.style["pointer-events"] = "auto";
    overlay.addChild(&button);
    root.addChild(&overlay);

    HitTextMetrics m;
    layoutTree(&root, 400, m);

    // Click on the button should reach the button, not stop at the overlay.
    check(hitTest(&root, 100, 15) == &button,
          "pointer-events:auto child is hittable under pointer-events:none parent");
    // Click on the overlay outside the button should fall through to root.
    check(hitTest(&root, 100, 60) == &root,
          "pointer-events:none parent is not itself a hit target");
}

static void testHitWithPadding() {
    printf("--- HitTest: with padding ---\n");
    HitMockNode root; initBlock(root);
    root.style["width"] = "200px";
    root.style["height"] = "100px";
    root.style["padding-top"] = "20px";
    root.style["padding-left"] = "20px";

    HitTextMetrics m;
    layoutTree(&root, 400, m);

    // Root border box starts at (0,0), content at (20,20)
    // Clicking in padding area (10, 10) should hit root
    check(hitTest(&root, 10, 10) == &root, "hit root padding area (no children)");
    check(hitTest(&root, 100, 50) == &root, "hit root content area");
}

static void testHitFixedEscapesScrollingAncestor() {
    printf("--- HitTest: position:fixed escapes an ancestor's overflow ---\n");
    // The submenu pattern: a scrolling menu panel whose rows carry a
    // `position: fixed` flyout positioned to hang beside the panel. A fixed
    // box's containing block is the viewport, so the panel's overflow cannot
    // clip it — and if it does, the flyout neither paints nor takes clicks,
    // which is exactly how the three.js editor's Add > Mesh > Box stopped
    // working.
    HitMockNode root; initBlock(root, "div");
    root.style["width"] = "600px"; root.style["height"] = "600px";

    HitMockNode panel; initBlock(panel, "div");
    panel.style["position"] = "absolute";
    panel.style["left"] = "100px"; panel.style["top"] = "100px";
    panel.style["width"] = "150px"; panel.style["height"] = "150px";
    panel.style["overflow"] = "auto";

    HitMockNode row; initBlock(row, "div");
    row.style["height"] = "35px";

    HitMockNode flyout; initBlock(flyout, "div");
    flyout.style["position"] = "fixed";
    flyout.style["left"] = "300px"; flyout.style["top"] = "100px";
    flyout.style["width"] = "150px"; flyout.style["height"] = "35px";

    row.addChild(&flyout);
    panel.addChild(&row);
    root.addChild(&panel);

    HitTextMetrics m;
    layoutTree(&root, 600, m);

    check(hitTest(&root, 375, 117) == &flyout,
          "a fixed flyout outside its scrolling ancestor is hittable");
    check(hitTest(&root, 175, 117) == &row,
          "and the panel's own content still hits normally");
    // Inside the panel's horizontal span but below its box: still clipped.
    check(hitTest(&root, 175, 400) == &root,
          "content the panel really does clip is still rejected");

    // A transform on the panel makes it the containing block for fixed
    // descendants, so its clip applies after all.
    panel.style["transform"] = "translateX(0px)";
    layoutTree(&root, 600, m);
    check(hitTest(&root, 375, 117) != &flyout,
          "a transformed ancestor becomes the fixed containing block and clips");
    panel.style["transform"] = "none";

    // Same shape with position:absolute. It escapes only while nothing between
    // it and the clipper is positioned — the clipper here is, so it does not.
    flyout.style["position"] = "absolute";
    layoutTree(&root, 600, m);
    check(hitTest(&root, 375, 117) != &flyout,
          "an abspos inside a positioned clipper is clipped by it");

    // Make the clipper static and the abspos escapes, same as the fixed one.
    panel.style["position"] = "static";
    panel.style["margin-left"] = "100px";
    panel.style["margin-top"] = "100px";
    layoutTree(&root, 600, m);
    check(hitTest(&root, 375, 117) == &flyout,
          "an abspos escapes a static clipper, whose box is not its containing block");
}

static void testHitFixedStaysPutWhenViewportScrolls() {
    printf("--- HitTest: a fixed box stays put when the viewport scrolls ---\n");
    // The point is in document space (the viewport scroll added in). A fixed
    // box against the viewport paints at its layout position plus that
    // scroll, so that is where it takes clicks; the page content moves.
    HitMockNode root; initBlock(root, "div");
    root.style["width"] = "600px";

    HitMockNode bar; initBlock(bar, "div");
    bar.style["position"] = "fixed";
    bar.style["left"] = "0px"; bar.style["top"] = "10px";
    bar.style["width"] = "200px"; bar.style["height"] = "30px";

    HitMockNode tall; initBlock(tall, "div");
    tall.style["height"] = "3000px";

    // A fixed box taller than the page: it sits in the viewport, so it must
    // not stretch the page's scrollable overflow.
    HitMockNode pole; initBlock(pole, "div");
    pole.style["position"] = "fixed";
    pole.style["left"] = "590px"; pole.style["top"] = "0px";
    pole.style["width"] = "10px"; pole.style["height"] = "9000px";

    root.addChild(&bar);
    root.addChild(&tall);
    root.addChild(&pole);

    HitTextMetrics m;
    layoutTree(&root, 600, m);

    check(hitTest(&root, 100, 20) == &bar, "unscrolled, the bar is at its top");
    check(hitTest(&root, 100, 520, 0.0f, 500.0f) == &bar,
          "scrolled by 500, the bar is found 500 further down the document");
    check(hitTest(&root, 100, 20, 0.0f, 500.0f) == &tall,
          "and the page content now under its old place is what hits there");

    const Rect& sb = root.box.scrollBounds;
    check(sb.width >= 0.0f && std::abs(sb.y + sb.height - 3000.0f) < 0.5f,
          "the scrollable overflow ends with the page, not the fixed pole");
    const Rect& hb = root.box.hitBounds;
    check(hb.y + hb.height > 8999.0f, "while the hit bounds still cover the pole");
}

// hitTestSubtree: one subtree tested on its own, where layout put it — the
// query for a top-layer box, which no ancestor clips or covers.
static void testHitSubtree() {
    printf("--- HitTest: hitTestSubtree ---\n");
    HitMockNode root; initBlock(root, "div");
    root.style["width"] = "600px"; root.style["height"] = "600px";

    // A clipping, transformed ancestor the subtree must ignore.
    HitMockNode clip; initBlock(clip, "div");
    clip.style["width"] = "40px"; clip.style["height"] = "40px";
    clip.style["overflow"] = "hidden";
    clip.style["transform"] = "translateX(0px)";

    HitMockNode box; initBlock(box, "div");
    box.style["position"] = "fixed";
    box.style["left"] = "200px"; box.style["top"] = "200px";
    box.style["width"] = "100px"; box.style["height"] = "50px";

    HitMockNode inner; initBlock(inner, "div");
    inner.style["height"] = "20px";

    // A sibling painted later, covering the same spot.
    HitMockNode cover; initBlock(cover, "div");
    cover.style["position"] = "absolute";
    cover.style["left"] = "0px"; cover.style["top"] = "0px";
    cover.style["width"] = "600px"; cover.style["height"] = "600px";

    box.addChild(&inner);
    clip.addChild(&box);
    root.addChild(&clip);
    root.addChild(&cover);

    HitTextMetrics m;
    layoutTree(&root, 600, m);

    check(hitTest(&root, 250, 205) == &cover, "the whole-tree hit lands on the cover");
    check(hitTestSubtree(&box, 250, 205) == &inner, "the subtree hit finds its own child");
    check(hitTestSubtree(&box, 250, 240) == &box, "and its own box");
    check(hitTestSubtree(&box, 50, 50) == nullptr, "a point outside the subtree misses");
}

static void testHitBodyOverflowPropagation() {
    printf("--- HitTest: body overflow propagates to the viewport ---\n");
    // CSS 2.1 §11.1.1. `body { overflow: hidden }` with everything inside it
    // out of flow — the layout the three.js editor and countless other apps
    // use. body's own box is then zero-height, so treating it as a clipper
    // rejects the whole document at the first step: the page paints and
    // swallows every click.
    HitMockNode html; initBlock(html, "html");
    HitMockNode body; initBlock(body, "body");
    body.style["overflow"] = "hidden";
    HitMockNode bar; initBlock(bar, "div");
    bar.style["position"] = "absolute";
    bar.style["top"] = "0"; bar.style["left"] = "0";
    bar.style["width"] = "200px"; bar.style["height"] = "32px";
    body.addChild(&bar);
    html.addChild(&body);

    HitTextMetrics m;
    layoutTree(&html, 200, m);

    check(body.box.fullHeight() == 0.0f,
          "body's own box is zero-height (all children out of flow)");
    check(hitTest(&html, 100, 16) == &bar,
          "absolutely positioned child of an overflow:hidden body is hittable");

    // Giving the root a clip of its own stops the donation to <body> — but it
    // changes nothing for `bar`, and that is the point. An ancestor's overflow
    // only clips descendants whose containing block is that ancestor or inside
    // it; `bar` has no positioned ancestor, so its containing block is the
    // initial one, above both boxes. What clips it then is the viewport, which
    // is the engine's window, not a layout box here.
    html.style["overflow"] = "hidden";
    layoutTree(&html, 200, m);
    check(hitTest(&html, 100, 16) == &bar,
          "an abspos with no positioned ancestor escapes both boxes' overflow");

    // Make the clipper the containing block and the clip applies again — this
    // is the half of the rule that still has to bite.
    body.style["position"] = "relative";
    layoutTree(&html, 200, m);
    check(hitTest(&html, 100, 16) == nullptr,
          "a positioned overflow:hidden ancestor IS the containing block, so it clips");
    body.style["position"] = "static";
}

static void testHitBlockInInlineRegrow() {
    printf("--- HitTest: a block inside an inline that grows ---\n");
    // The inline formatting context lays block-in-inline children out itself,
    // by calling the block engine directly rather than through layoutNode().
    // Nothing claimed them for the pass, so the hit-bounds cache read them as
    // "shape unchanged" and kept the bounds they had the first time — every
    // descendant past those stale bounds vanished from hit testing while
    // painting normally. (The three.js editor wraps its whole property sidebar
    // in one <span>; its controls stopped responding as soon as a panel grew.)
    HitMockNode root; initBlock(root);
    root.style["width"] = "300px";
    HitMockNode span; initBlock(span, "span");
    span.style["display"] = "inline";
    HitMockNode panel; initBlock(panel, "div");
    panel.style["height"] = "40px";
    HitMockNode inner; initBlock(inner, "div");
    inner.style["height"] = "40px";
    panel.addChild(&inner);
    span.addChild(&panel);
    root.addChild(&span);

    HitTextMetrics m;
    layoutTree(&root, 300, m);
    check(hitTest(&root, 100, 20) == &inner, "the inner block is hittable to begin with");

    // Grow it, the way a panel does when its contents are rebuilt.
    inner.style["height"] = "400px";
    panel.style["height"] = "400px";
    markSubtreeDirty(&root);
    layoutTree(&root, 300, m);

    check(inner.box.fullHeight() == 400.0f, "the inner block really did grow");
    check(hitTest(&root, 100, 20) == &inner, "still hittable near the top");
    check(hitTest(&root, 100, 300) == &inner,
          "and hittable in the part that only exists after the regrow");
}

// A node that scrolls its content horizontally, as a consumer's scroll
// container does.
struct ScrollMockNode : public HitMockNode {
    float scrollLeft = 0.0f;
    float scrollLeftPx() const override { return scrollLeft; }
};

static void testNaturalWidthWideChild() {
    printf("--- naturalWidth: a wide in-flow child ---\n");
    HitMockNode root; initBlock(root, "div");
    root.style["width"] = "800px";

    ScrollMockNode scroller; initBlock(scroller, "div");
    scroller.style["width"] = "300px"; scroller.style["height"] = "100px";
    scroller.style["overflow-x"] = "auto";
    scroller.style["padding-left"] = "10px"; scroller.style["padding-right"] = "10px";

    HitMockNode wide; initBlock(wide, "div");
    wide.style["width"] = "2000px"; wide.style["height"] = "50px";
    wide.style["margin-left"] = "5px";

    scroller.addChild(&wide);
    root.addChild(&scroller);

    HitTextMetrics m;
    layoutTree(&root, 800, m);
    check(std::abs(scroller.box.naturalWidth - 2005.0f) < 0.5f,
          "the scroller's content reaches the wide child's margin box (5 + 2000)");
    check(std::abs(wide.box.naturalWidth - 2000.0f) < 0.5f,
          "a box with no overflow reports its own content width");
    check(std::abs(root.box.naturalWidth - 800.0f) < 0.5f,
          "the scroller clips, so the wide child does not widen the root");

    // The child goes away: the extent falls back to the scroller's own width.
    wide.style["width"] = "100px";
    markDirty(&wide);
    layoutTree(&root, 800, m);
    check(std::abs(scroller.box.naturalWidth - 300.0f) < 0.5f,
          "content that fits leaves naturalWidth at contentRect.width");

    // A negative margin takes the child into the padding, which has room for it.
    wide.style["width"] = "310px"; wide.style["margin-right"] = "-15px";
    markDirty(&wide);
    layoutTree(&root, 800, m);
    check(std::abs(scroller.box.naturalWidth - 305.0f) < 0.5f,
          "a child in the right padding is overflow only past the padding's edge (5 + 310 - 10)");
    wide.style["margin-right"] = "0";

    // Without a clip the wide child is the root's scrollable overflow too.
    wide.style["width"] = "2000px";
    scroller.style["overflow-x"] = "visible";
    markSubtreeDirty(&root);
    layoutTree(&root, 800, m);
    check(root.box.naturalWidth > 2000.0f,
          "a visible-overflow box passes its wide content up to its ancestor");
}

static void testNaturalWidthAbsoluteCells() {
    printf("--- naturalWidth: absolutely positioned cells in a relative spacer ---\n");
    // The virtual-list shape: a relative spacer sized to the whole content,
    // and absolutely positioned cells placed inside it.
    HitMockNode root; initBlock(root, "div");
    root.style["width"] = "800px";

    ScrollMockNode scroller; initBlock(scroller, "div");
    scroller.style["width"] = "300px"; scroller.style["height"] = "100px";
    scroller.style["overflow"] = "auto";

    HitMockNode spacer; initBlock(spacer, "div");
    spacer.style["position"] = "relative";
    spacer.style["width"] = "1000px"; spacer.style["height"] = "50px";

    HitMockNode cellA; initBlock(cellA, "div");
    cellA.style["position"] = "absolute";
    cellA.style["left"] = "500px"; cellA.style["top"] = "0px";
    cellA.style["width"] = "100px"; cellA.style["height"] = "50px";

    // A cell past the spacer's end still counts: its containing block (the
    // spacer) is inside the scroller.
    HitMockNode cellB; initBlock(cellB, "div");
    cellB.style["position"] = "absolute";
    cellB.style["left"] = "1900px"; cellB.style["top"] = "0px";
    cellB.style["width"] = "100px"; cellB.style["height"] = "50px";

    // A fixed box is placed against the viewport, not the scroller's content.
    HitMockNode pinned; initBlock(pinned, "div");
    pinned.style["position"] = "fixed";
    pinned.style["left"] = "5000px"; pinned.style["top"] = "0px";
    pinned.style["width"] = "10px"; pinned.style["height"] = "10px";

    spacer.addChild(&cellA);
    spacer.addChild(&cellB);
    scroller.addChild(&spacer);
    scroller.addChild(&pinned);
    root.addChild(&scroller);

    HitTextMetrics m;
    layoutTree(&root, 800, m);
    check(std::abs(scroller.box.naturalWidth - 2000.0f) < 0.5f,
          "the scroller's extent covers the abspos cell past the spacer, not the fixed box");

    // Scrolled by 500, the cell at 500 sits at the scroller's left edge, and
    // hit testing maps the point through the scroll offset.
    scroller.scrollLeft = 500.0f;
    layoutTree(&root, 800, m);
    check(hitTest(&root, 50, 25) == &cellA, "scrollLeft 500 brings the 500px cell under x=50");
    check(hitTest(&root, 150, 25) == &spacer, "and the spacer past it");

    // The scroller itself positioned: the cells' containing block is the
    // scroller, which absorbs them directly.
    scroller.scrollLeft = 0.0f;
    scroller.style["position"] = "relative";
    spacer.style["position"] = "static";
    markSubtreeDirty(&root);
    layoutTree(&root, 800, m);
    check(std::abs(scroller.box.naturalWidth - 2000.0f) < 0.5f,
          "cells positioned against the scroller itself count too");
}

// Two sentences in one paragraph, the second wrapping: its box spans both
// lines and so covers the first, but the first line's start is still the first.
static void testHitWrappedInline() {
    printf("--- HitTest: wrapped inline siblings ---\n");
    HitMockNode root; initBlock(root);
    root.style["width"] = "200px";   // 20 characters of 10px
    HitMockNode a, b, ta, tb;
    initBlock(a, "span"); initBlock(b, "span");
    a.style["display"] = "inline"; b.style["display"] = "inline";
    ta.isText = tb.isText = true;
    ta.text = "aaaa aaaa ";
    tb.text = "bbbb bbbb bbbb bbbb bbbb";
    a.addChild(&ta); b.addChild(&tb);
    root.addChild(&a); root.addChild(&b);

    HitTextMetrics m;
    layoutTree(&root, 800, m);
    auto owner = [](LayoutNode* n) { return n && n->isTextNode() ? n->parent() : n; };
    check(owner(hitTest(&root, 15, 10)) == &a, "the first line's start is the first span");
    check(owner(hitTest(&root, 130, 10)) == &b, "its end is where the second begins");
    check(owner(hitTest(&root, 15, 30)) == &b, "the second line is the second span");
    check(owner(hitTest(&root, 190, 30)) != &a, "and nothing of the first is there");
}

// A box turned out of the plane is hit where its projection is seen.
static void testHit3D() {
    printf("--- HitTest: 3D transforms ---\n");
    HitMockNode root; initBlock(root);
    root.style["width"] = "200px"; root.style["height"] = "200px";
    HitMockNode card; initBlock(card);
    card.style["width"] = "200px"; card.style["height"] = "100px";
    root.addChild(&card);
    HitTextMetrics m;
    const auto at = [&](float x, float y) { return hitTest(&root, x, y); };
    const auto as = [&](const char* perspective, const char* transform) {
        root.style["perspective"] = perspective;
        card.style["transform"] = transform;
        markSubtreeDirty(&root);
        layoutTree(&root, 200, m);
    };

    as("none", "translate3d(0, 50px, 0)");
    check(at(100, 20) == &root && at(100, 120) == &card, "translate3d moves it");

    as("none", "rotateY(60deg)");   // half as wide, about x = 100
    check(at(60, 50) == &card && at(40, 50) == &root, "narrower turned about y");

    as("100px", "translateZ(-100px)");   // half the size, towards the root's middle
    check(at(100, 75) == &card && at(100, 40) == &root, "smaller further away");

    as("100px", "translateZ(150px)");
    check(at(100, 50) == &root, "nothing of what is behind the eye");

    as("none", "scale(0)");
    check(at(100, 50) == &root, "nor of a box of no size");
}

// A 100px box at (50, 50) that keeps what is in it in depth, and planes of its
// own size in it.
struct HitDepthScene {
    HitMockNode root, solid;
    HitTextMetrics metrics;

    HitDepthScene() {
        initBlock(root);
        for (const char* side : {"padding-top", "padding-right", "padding-bottom", "padding-left"})
            root.style[side] = "50px";
        initBlock(solid);
        for (HitMockNode* n : {&root, &solid}) n->style["width"] = n->style["height"] = "100px";
        solid.style["transform-style"] = "preserve-3d";
        solid.style["position"] = "relative";   // holds the planes when flat too
        root.addChild(&solid);
    }
    void plane(HitMockNode& n, const char* transform) {
        initBlock(n);
        n.style["position"] = "absolute";
        n.style["left"] = n.style["top"] = "0px";
        n.style["width"] = n.style["height"] = "100px";
        n.style["transform"] = transform;
        solid.addChild(&n);
    }
    void turn(const char* transform) {
        solid.style["transform"] = transform;
        markSubtreeDirty(&root);
        layoutTree(&root, 200, metrics);
    }
    LayoutNode* at(float x, float y) { return hitTest(&root, x, y); }
};

// The nearest face of a cube is hit, and its hidden ones are not.
static void testHitCube() {
    printf("--- HitTest: a cube ---\n");
    HitDepthScene s;
    HitMockNode front, back, left, right, top, bottom;
    s.plane(front, "translateZ(50px)");
    s.plane(back, "rotateY(180deg) translateZ(50px)");
    s.plane(right, "rotateY(90deg) translateZ(50px)");
    s.plane(left, "rotateY(-90deg) translateZ(50px)");
    s.plane(top, "rotateX(90deg) translateZ(50px)");
    s.plane(bottom, "rotateX(-90deg) translateZ(50px)");

    s.turn("none");
    check(s.at(100, 100) == &front, "from the front, its front");
    check(s.at(45, 100) == &s.root, "and nothing beside it");
    s.turn("rotateY(180deg)");
    check(s.at(100, 100) == &back, "from behind, its back");
    s.turn("rotateY(30deg)");
    check(s.at(120, 100) == &front && s.at(55, 100) == &left, "turned right, the front and the left");
    s.turn("rotateX(-45deg)");
    check(s.at(100, 130) == &front && s.at(100, 70) == &top, "tipped forward, the front and the top");

    s.root.style["perspective"] = "200px";
    s.turn("none");   // the front face, 50px nearer an eye 200px away, is 133px wide
    check(s.at(40, 100) == &front && s.at(30, 100) == &s.root, "larger in perspective");
}

// Two sides of a card back to back, each seen from its own.
static void testHitCardFlip() {
    printf("--- HitTest: a card's sides ---\n");
    HitDepthScene s;
    HitMockNode front, back, label;
    s.plane(front, "none");
    s.plane(back, "rotateY(180deg)");
    front.style["backface-visibility"] = back.style["backface-visibility"] = "hidden";
    initBlock(label);
    label.style["height"] = "40px";
    back.addChild(&label);

    s.turn("none");
    check(s.at(100, 100) == &front, "its front");
    s.turn("rotateY(180deg)");
    check(s.at(100, 120) == &back && s.at(100, 70) == &label, "turned over, its back and what is on it");

    s.solid.style["backface-visibility"] = "hidden";
    front.style["transform"] = "translateX(200px)";
    check((s.turn("rotateY(180deg)"), s.at(100, 120)) == &back, "the card's own hidden back hides no side");
}

// A grouping property on the box makes one plane of what is in it.
static void testHitFlattened() {
    printf("--- HitTest: a flattened group ---\n");
    HitDepthScene s;
    HitMockNode nearer, farther;
    s.plane(nearer, "translateZ(10px)");
    s.plane(farther, "translateZ(-10px)");
    s.turn("none");
    check(s.at(100, 100) == &nearer, "the nearer one, though painted first");
    for (const auto& [property, value] : {std::pair{"opacity", "0.5"}, std::pair{"overflow", "hidden"},
                                          std::pair{"filter", "blur(1px)"}, std::pair{"isolation", "isolate"}}) {
        const std::string was = s.solid.style[property];
        s.solid.style[property] = value;
        s.turn("none");
        check(s.at(100, 100) == &farther, "flattened, the later one");
        if (was.empty()) s.solid.style.erase(std::string(property));
        else s.solid.style[property] = was;
    }
    s.solid.style["transform-style"] = "flat";
    s.turn("none");
    check(s.at(100, 100) == &farther, "and without preserve-3d");
}

static void testHitNull() {
    printf("--- HitTest: null ---\n");
    check(hitTest(nullptr, 50, 50) == nullptr, "null root returns null");
}

// The rects of one text among many read that text and what it is in, not the
// others: a page asks for each word of a long one in turn.
struct CountedNode : public HitMockNode {
    static inline int reads = 0;
    const ComputedStyle& computedStyle() const override { ++reads; return style; }
};

static void testSelectionRectsLocal() {
    printf("--- Selection rects: only what is between the ends is read ---\n");
    constexpr int kSpans = 200;
    CountedNode root; initBlock(root);
    root.style["width"] = "50000px";
    std::vector<CountedNode> spans(kSpans), texts(kSpans);
    for (int i = 0; i < kSpans; ++i) {
        spans[i].tag = "span";
        spans[i].style["display"] = "inline";
        spans[i].style["font-size"] = "16px";
        texts[i].isText = true;
        texts[i].text = "word ";
        texts[i].style = spans[i].style;
        spans[i].addChild(&texts[i]);
        root.addChild(&spans[i]);
    }
    HitTextMetrics tm;
    layoutTree(&root, 50000.0f, tm);

    CountedNode::reads = 0;
    const auto one = getSelectionRects(&root, &texts[150], 0, &texts[150], 4, tm);
    check(one.size() == 1 && one[0].x == 150 * 50.0f && one[0].width == 40.0f, "the word's rect");
    check(CountedNode::reads < 20, "the other words are not read for it");
    const auto more = getSelectionRects(&root, &texts[3], 2, &texts[5], 1, tm);
    check(more.size() == 1 && more[0].x == 170.0f && more[0].width == 90.0f, "from one word into another");
    float x = 0, y = 0, h = 0;
    CountedNode::reads = 0;
    check(getCaretRect(&root, &texts[150], 2, tm, x, y, h) && x == 7520.0f && CountedNode::reads < 20, "nor for a caret");
    spans[150].style["display"] = "none";
    check(getSelectionRects(&root, &texts[150], 0, &texts[150], 4, tm).empty(), "none in what is not displayed");
    HitMockNode elsewhere; elsewhere.isText = true;
    check(getSelectionRects(&root, &elsewhere, 0, &elsewhere, 1, tm).empty(), "none outside the tree");
}

// Who is hit is who is painted on top, whatever box they stand in.
static void testHitPaintingOrder() {
    printf("--- HitTest: painting order across boxes ---\n");
    const auto at = [](HitMockNode& n, const char* position, const char* z, const char* top) {
        n.style["position"] = position;
        n.style["z-index"] = z;
        n.style["top"] = top;
        n.style["left"] = "0px";
        n.style["width"] = "100px";
        n.style["height"] = "100px";
    };
    HitTextMetrics m;
    {
        // A fixed box in one that is not positioned, after a fixed canvas.
        HitMockNode root, canvas, plain, sign;
        initBlock(root); initBlock(canvas, "canvas"); initBlock(plain); initBlock(sign, "span");
        root.style["height"] = "400px";
        at(canvas, "fixed", "auto", "0px");
        at(sign, "fixed", "auto", "20px");
        sign.style["height"] = "20px";
        plain.addChild(&sign);
        root.addChild(&canvas);
        root.addChild(&plain);
        layoutTree(&root, 400, m);
        check(hitTest(&root, 50, 30) == &sign, "a fixed box in a plain one lies over an earlier canvas");
        check(hitTest(&root, 50, 60) == &canvas, "beside it the canvas");
        sign.style["pointer-events"] = "none";
        check(hitTest(&root, 50, 30) == &canvas, "and through it, when it lets the pointer through");
    }
    {
        // z-index counts in the stacking context, not among siblings.
        HitMockNode root, first, high, second, low;
        initBlock(root); initBlock(first); initBlock(high); initBlock(second); initBlock(low);
        root.style["height"] = "400px";
        at(first, "absolute", "auto", "0px");
        at(high, "absolute", "5", "0px");
        at(second, "absolute", "auto", "0px");
        at(low, "absolute", "-1", "0px");
        first.addChild(&high);
        second.addChild(&low);
        root.addChild(&first);
        root.addChild(&second);
        layoutTree(&root, 400, m);
        check(hitTest(&root, 50, 50) == &high, "a higher one in an earlier box lies on top");
        high.style["pointer-events"] = "none";
        check(hitTest(&root, 50, 50) == &second, "one below zero lies under the box it is in");
        first.style["z-index"] = "1";
        high.style["pointer-events"] = "auto";
        second.style["z-index"] = "2";
        check(hitTest(&root, 50, 50) == &low, "in a stacking context it lies over its root, and 5 in 1 is under 2");
    }
    {
        // Something see-through is over the flow after it, and a clip holds what is lifted out of it.
        HitMockNode root, faint, next, frame, inner;
        initBlock(root); initBlock(faint); initBlock(next); initBlock(frame); initBlock(inner);
        root.style["height"] = "400px";
        faint.style["height"] = "50px";
        faint.style["opacity"] = "0.5";
        next.style["height"] = "50px";
        next.style["margin-top"] = "-50px";
        frame.style["height"] = "20px";
        frame.style["overflow"] = frame.style["overflow-x"] = frame.style["overflow-y"] = "hidden";
        at(inner, "relative", "auto", "0px");
        frame.addChild(&inner);
        root.addChild(&faint);
        root.addChild(&next);
        root.addChild(&frame);
        layoutTree(&root, 400, m);
        check(hitTest(&root, 50, 25) == &faint, "see-through lies over later flow");
        check(hitTest(&root, 50, 60) == &inner, "in the frame");
        check(hitTest(&root, 50, 90) == &root, "cut off by it");
    }
}

static void testHit3DNonFiniteZ() {
    std::vector<HitPlane> planes;
    HitMockNode n1, n2, n3;
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    for (int i = 0; i < 20; ++i) {
        HitPlane p;
        p.node = (i % 3 == 0) ? &n1 : (i % 3 == 1) ? &n2 : &n3;
        p.z = (i == 3 || i == 11) ? nan : (i == 7) ? inf : static_cast<float>(i);
        planes.push_back(p);
    }
    sortNearestFirst(planes);
    check(planes.size() == 17, "sortNearestFirst drops NaN/Inf planes");
    for (size_t i = 1; i < planes.size(); ++i) {
        check(std::isfinite(planes[i].z) && planes[i - 1].z >= planes[i].z,
              "sortNearestFirst keeps finite planes descending");
    }
}

void testHitTest() {
    testHitPaintingOrder();
    testSelectionRectsLocal();
    testHitBasic();
    testHitChild();
    testHitNestedChildren();
    testHitSiblingZOrder();
    testHitDisplayNone();
    testHitPointerEventsNone();
    testHitPointerEventsNoneParent();
    testHitWithPadding();
    testHitBodyOverflowPropagation();
    testHitFixedEscapesScrollingAncestor();
    testHitFixedStaysPutWhenViewportScrolls();
    testHitSubtree();
    testHitBlockInInlineRegrow();
    testNaturalWidthWideChild();
    testNaturalWidthAbsoluteCells();
    testHitWrappedInline();
    testHit3D();
    testHitCube();
    testHitCardFlip();
    testHitFlattened();
    testHit3DNonFiniteZ();
    testHitNull();
}
