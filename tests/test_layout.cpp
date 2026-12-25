#include "test_layout.h"
#include "test_helpers.h"
#include "layout/box.h"
#include "layout/formatting_context.h"
#include <cmath>
#include <unordered_map>

using namespace htmlayout::layout;
using namespace htmlayout::css;

// ---- Mock LayoutNode for testing ----

struct MockLayoutNode : public LayoutNode {
    std::string tag;
    bool isText = false;
    std::string text;
    MockLayoutNode* parentNode = nullptr;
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

    void addChild(MockLayoutNode* child) {
        child->parentNode = this;
        childNodes.push_back(child);
    }

    void setDisplay(const std::string& val) { style["display"] = val; }
    void setWidth(const std::string& val) { style["width"] = val; }
    void setHeight(const std::string& val) { style["height"] = val; }
    void setMargin(const std::string& val) {
        style["margin-top"] = val; style["margin-right"] = val;
        style["margin-bottom"] = val; style["margin-left"] = val;
    }
    void setPadding(const std::string& val) {
        style["padding-top"] = val; style["padding-right"] = val;
        style["padding-bottom"] = val; style["padding-left"] = val;
    }
};

// ---- Mock TextMetrics (simple fixed-width) ----

struct MockTextMetrics : public TextMetrics {
    float measureWidth(std::string_view text,
                       std::string_view, float fontSize,
                       std::string_view) override {
        return static_cast<float>(text.size()) * fontSize * 0.6f;
    }
    float lineHeight(std::string_view, float fontSize,
                     std::string_view) override {
        return fontSize * 1.2f;
    }
};

static bool approx(float a, float b, float tol = 0.01f) {
    return std::abs(a - b) < tol;
}

// Helper to set up a block node with all default styles
static void initBlock(MockLayoutNode& node, const std::string& tagName = "div") {
    node.tag = tagName;
    node.setDisplay("block");
    node.style["position"] = "static";
    node.style["width"] = "auto";
    node.style["height"] = "auto";
    node.style["min-width"] = "0";
    node.style["min-height"] = "0";
    node.style["max-width"] = "none";
    node.style["max-height"] = "none";
    node.style["margin-top"] = "0";
    node.style["margin-right"] = "0";
    node.style["margin-bottom"] = "0";
    node.style["margin-left"] = "0";
    node.style["padding-top"] = "0";
    node.style["padding-right"] = "0";
    node.style["padding-bottom"] = "0";
    node.style["padding-left"] = "0";
    node.style["border-top-width"] = "0";
    node.style["border-right-width"] = "0";
    node.style["border-bottom-width"] = "0";
    node.style["border-left-width"] = "0";
    node.style["border-top-style"] = "none";
    node.style["border-right-style"] = "none";
    node.style["border-bottom-style"] = "none";
    node.style["border-left-style"] = "none";
    node.style["box-sizing"] = "content-box";
    node.style["font-size"] = "16px";
    node.style["overflow"] = "visible";
}

// ========== Length Resolution Tests ==========

static void testResolveLengthPx() {
    printf("--- Layout: resolveLength px ---\n");
    check(approx(resolveLength("10px", 100, 16), 10.0f), "10px = 10");
    check(approx(resolveLength("0px", 100, 16), 0.0f), "0px = 0");
    check(approx(resolveLength("100px", 200, 16), 100.0f), "100px = 100");
    check(approx(resolveLength("3.5px", 100, 16), 3.5f), "3.5px = 3.5");
}

static void testResolveLengthEm() {
    printf("--- Layout: resolveLength em ---\n");
    check(approx(resolveLength("1em", 100, 16), 16.0f), "1em at 16px = 16");
    check(approx(resolveLength("2em", 100, 20), 40.0f), "2em at 20px = 40");
    check(approx(resolveLength("0.5em", 100, 16), 8.0f), "0.5em at 16px = 8");
}

static void testResolveLengthPercent() {
    printf("--- Layout: resolveLength % ---\n");
    check(approx(resolveLength("50%", 200, 16), 100.0f), "50% of 200 = 100");
    check(approx(resolveLength("100%", 800, 16), 800.0f), "100% of 800 = 800");
    check(approx(resolveLength("25%", 400, 16), 100.0f), "25% of 400 = 100");
}

static void testResolveLengthAuto() {
    printf("--- Layout: resolveLength auto/none ---\n");
    check(approx(resolveLength("auto", 100, 16), 0.0f), "auto = 0");
    check(approx(resolveLength("none", 100, 16), 0.0f), "none = 0");
    check(approx(resolveLength("", 100, 16), 0.0f), "empty = 0");
}

static void testResolveLengthNamed() {
    printf("--- Layout: resolveLength named ---\n");
    check(approx(resolveLength("thin", 100, 16), 1.0f), "thin = 1");
    check(approx(resolveLength("medium", 100, 16), 3.0f), "medium = 3");
    check(approx(resolveLength("thick", 100, 16), 5.0f), "thick = 5");
}

static void testResolveLengthUnitless() {
    printf("--- Layout: resolveLength unitless ---\n");
    check(approx(resolveLength("42", 100, 16), 42.0f), "42 (unitless) = 42");
}

static void testResolveLengthAdditionalUnits() {
    printf("--- Layout: resolveLength additional units ---\n");
    // ch ≈ 0.5em
    check(approx(resolveLength("2ch", 100, 16), 16.0f), "2ch at 16px = 16 (0.5em each)");
    check(approx(resolveLength("4ch", 100, 20), 40.0f), "4ch at 20px = 40");
    // ex ≈ 0.5em
    check(approx(resolveLength("1ex", 100, 16), 8.0f), "1ex at 16px = 8");
    // Viewport units fall back to the percentage reference when no viewport is set
    // (resolveLength called outside a layout pass). Reset first so a prior test's
    // layoutTree() can't leave a stale viewport in the resolver.
    setLayoutViewport(0.0f, 0.0f);
    check(approx(resolveLength("100vh", 800, 16), 800.0f), "100vh (no viewport) = referenceSize");
    check(approx(resolveLength("50vh", 600, 16), 300.0f), "50vh (no viewport) = 300");
    check(approx(resolveLength("100vmin", 400, 16), 400.0f), "100vmin (no viewport) = referenceSize");
    check(approx(resolveLength("100vmax", 400, 16), 400.0f), "100vmax (no viewport) = referenceSize");
    // With a viewport set, vw/vh/vmin/vmax resolve against it, NOT the reference.
    setLayoutViewport(1000.0f, 500.0f);
    check(approx(resolveLength("100vw", 7, 16), 1000.0f), "100vw = viewport width");
    check(approx(resolveLength("100vh", 7, 16), 500.0f),  "100vh = viewport height");
    check(approx(resolveLength("50vh", 7, 16), 250.0f),   "50vh = half viewport height");
    check(approx(resolveLength("100vmin", 7, 16), 500.0f), "100vmin = min(w,h)");
    check(approx(resolveLength("100vmax", 7, 16), 1000.0f), "100vmax = max(w,h)");
    setLayoutViewport(0.0f, 0.0f);   // leave the resolver clean for later tests
    // cm/mm/in/pc
    check(approx(resolveLength("1in", 100, 16), 96.0f), "1in = 96px");
    check(approx(resolveLength("1cm", 100, 16), 96.0f / 2.54f), "1cm = 37.8px");
    check(approx(resolveLength("10mm", 100, 16), 96.0f / 2.54f), "10mm = 37.8px");
    check(approx(resolveLength("1pc", 100, 16), 16.0f), "1pc = 16px");
}

// ========== Block Layout Tests ==========

static void testBlockSingleChild() {
    printf("--- Layout: block single child ---\n");
    MockLayoutNode root;
    initBlock(root);

    MockLayoutNode child;
    initBlock(child);
    child.setHeight("50px");

    root.addChild(&child);

    MockTextMetrics metrics;
    layoutTree(&root, 800.0f, metrics);

    check(approx(root.box.contentRect.width, 800.0f), "root width fills viewport");
    check(approx(root.box.contentRect.height, 50.0f), "root height shrinks to child");
    check(approx(child.box.contentRect.width, 800.0f), "child fills parent width");
    check(approx(child.box.contentRect.height, 50.0f), "child has explicit height");
}

static void testBlockMultipleChildren() {
    printf("--- Layout: block multiple children ---\n");
    MockLayoutNode root;
    initBlock(root);

    MockLayoutNode c1, c2, c3;
    initBlock(c1); c1.setHeight("30px");
    initBlock(c2); c2.setHeight("40px");
    initBlock(c3); c3.setHeight("50px");

    root.addChild(&c1);
    root.addChild(&c2);
    root.addChild(&c3);

    MockTextMetrics metrics;
    layoutTree(&root, 600.0f, metrics);

    check(approx(root.box.contentRect.height, 120.0f), "root height = sum of children (30+40+50)");
    check(approx(c1.box.contentRect.y, 0.0f), "child1 y = 0");
    check(approx(c2.box.contentRect.y, 30.0f), "child2 y = 30");
    check(approx(c3.box.contentRect.y, 70.0f), "child3 y = 70");
}

static void testBlockExplicitWidth() {
    printf("--- Layout: block explicit width ---\n");
    MockLayoutNode root;
    initBlock(root);

    MockLayoutNode child;
    initBlock(child);
    child.setWidth("400px");
    child.setHeight("50px");

    root.addChild(&child);

    MockTextMetrics metrics;
    layoutTree(&root, 800.0f, metrics);

    check(approx(child.box.contentRect.width, 400.0f), "child has explicit 400px width");
}

static void testBlockExplicitHeight() {
    printf("--- Layout: block explicit height ---\n");
    MockLayoutNode root;
    initBlock(root);
    root.setHeight("200px");

    MockLayoutNode child;
    initBlock(child);
    child.setHeight("50px");

    root.addChild(&child);

    MockTextMetrics metrics;
    layoutTree(&root, 800.0f, metrics);

    check(approx(root.box.contentRect.height, 200.0f), "root has explicit 200px height (not shrink-wrapped)");
}

static void testBlockMargin() {
    printf("--- Layout: block with margin ---\n");
    MockLayoutNode root;
    initBlock(root);

    MockLayoutNode child;
    initBlock(child);
    child.setHeight("50px");
    child.style["margin-top"] = "10px";
    child.style["margin-bottom"] = "20px";
    child.style["margin-left"] = "15px";

    root.addChild(&child);

    MockTextMetrics metrics;
    layoutTree(&root, 800.0f, metrics);

    check(approx(child.box.margin.top, 10.0f), "child margin-top = 10");
    check(approx(child.box.margin.bottom, 20.0f), "child margin-bottom = 20");
    check(approx(child.box.margin.left, 15.0f), "child margin-left = 15");
    // Root height should include child margins
    check(approx(root.box.contentRect.height, 80.0f), "root height = 10 + 50 + 20 = 80");
}

static void testBlockMarginCollapsing() {
    printf("--- Layout: margin collapsing ---\n");
    MockLayoutNode root;
    initBlock(root);

    MockLayoutNode c1, c2;
    initBlock(c1); c1.setHeight("30px");
    c1.style["margin-bottom"] = "20px";

    initBlock(c2); c2.setHeight("40px");
    c2.style["margin-top"] = "30px";

    root.addChild(&c1);
    root.addChild(&c2);

    MockTextMetrics metrics;
    layoutTree(&root, 600.0f, metrics);

    // Margins collapse: max(20, 30) = 30px gap between boxes
    // c1: y=0, h=30; gap=30; c2: y=60, h=40
    check(approx(c2.box.contentRect.y, 60.0f), "collapsed margin: c2 y = 30 + max(20,30) = 60");
    // Total height: 30 + 30(collapsed) + 40 + 0(c1 has no top margin, c2 has no bottom margin)
    // Actually: c1 top margin (0) + c1 (30) + collapsed(30) + c2 (40) + c2 bottom margin (0) = 100
    check(approx(root.box.contentRect.height, 100.0f), "root height with collapsed margins = 100");
}

static void testBlockPadding() {
    printf("--- Layout: block with padding ---\n");
    MockLayoutNode root;
    initBlock(root);
    root.setPadding("10px");

    MockLayoutNode child;
    initBlock(child);
    child.setHeight("50px");

    root.addChild(&child);

    MockTextMetrics metrics;
    layoutTree(&root, 800.0f, metrics);

    check(approx(root.box.padding.top, 10.0f), "root padding-top = 10");
    check(approx(root.box.padding.left, 10.0f), "root padding-left = 10");
    // Content width = 800 - 10 - 10 = 780 (padding eats into available)
    check(approx(root.box.contentRect.width, 780.0f), "root content width = 800 - 20 padding");
    // Child fills content area
    check(approx(child.box.contentRect.width, 780.0f), "child fills parent content width");
}

static void testBlockBorder() {
    printf("--- Layout: block with border ---\n");
    MockLayoutNode root;
    initBlock(root);
    root.style["border-top-style"] = "solid";
    root.style["border-top-width"] = "2px";
    root.style["border-bottom-style"] = "solid";
    root.style["border-bottom-width"] = "2px";
    root.style["border-left-style"] = "solid";
    root.style["border-left-width"] = "3px";
    root.style["border-right-style"] = "solid";
    root.style["border-right-width"] = "3px";

    MockLayoutNode child;
    initBlock(child);
    child.setHeight("50px");

    root.addChild(&child);

    MockTextMetrics metrics;
    layoutTree(&root, 800.0f, metrics);

    check(approx(root.box.border.top, 2.0f), "root border-top = 2");
    check(approx(root.box.border.left, 3.0f), "root border-left = 3");
    check(approx(root.box.contentRect.width, 794.0f), "content width = 800 - 3 - 3 = 794");
}

static void testBlockPercentWidth() {
    printf("--- Layout: block percent width ---\n");
    MockLayoutNode root;
    initBlock(root);

    MockLayoutNode child;
    initBlock(child);
    child.setWidth("50%");
    child.setHeight("30px");

    root.addChild(&child);

    MockTextMetrics metrics;
    layoutTree(&root, 800.0f, metrics);

    check(approx(child.box.contentRect.width, 400.0f), "50% of 800 = 400");
}

static void testBlockDisplayNone() {
    printf("--- Layout: display none ---\n");
    MockLayoutNode root;
    initBlock(root);

    MockLayoutNode c1, c2;
    initBlock(c1); c1.setHeight("30px");
    initBlock(c2); c2.setHeight("40px");
    c2.setDisplay("none");

    root.addChild(&c1);
    root.addChild(&c2);

    MockTextMetrics metrics;
    layoutTree(&root, 600.0f, metrics);

    check(approx(root.box.contentRect.height, 30.0f), "root height only includes visible child");
    check(approx(c2.box.contentRect.width, 0.0f), "hidden child has zero width");
    check(approx(c2.box.contentRect.height, 0.0f), "hidden child has zero height");
}

static void testBlockBoxSizing() {
    printf("--- Layout: border-box sizing ---\n");
    MockLayoutNode root;
    initBlock(root);

    MockLayoutNode child;
    initBlock(child);
    child.setWidth("200px");
    child.setHeight("100px");
    child.setPadding("10px");
    child.style["border-top-style"] = "solid";
    child.style["border-top-width"] = "5px";
    child.style["border-bottom-style"] = "solid";
    child.style["border-bottom-width"] = "5px";
    child.style["border-left-style"] = "solid";
    child.style["border-left-width"] = "5px";
    child.style["border-right-style"] = "solid";
    child.style["border-right-width"] = "5px";
    child.style["box-sizing"] = "border-box";

    root.addChild(&child);

    MockTextMetrics metrics;
    layoutTree(&root, 800.0f, metrics);

    // border-box: 200px total = content + padding + border
    // content = 200 - 10 - 10 - 5 - 5 = 170
    check(approx(child.box.contentRect.width, 170.0f), "border-box: content width = 200 - 30 = 170");
    // height: 100 - 10 - 10 - 5 - 5 = 70
    check(approx(child.box.contentRect.height, 70.0f), "border-box: content height = 100 - 30 = 70");
}

static void testBlockMinMaxWidth() {
    printf("--- Layout: min/max width ---\n");
    MockLayoutNode root;
    initBlock(root);

    MockLayoutNode child;
    initBlock(child);
    child.setWidth("50px");
    child.setHeight("30px");
    child.style["min-width"] = "100px";

    root.addChild(&child);

    MockTextMetrics metrics;
    layoutTree(&root, 800.0f, metrics);

    check(approx(child.box.contentRect.width, 100.0f), "min-width constrains: 50px -> 100px");
}

static void testBlockNested() {
    printf("--- Layout: nested blocks ---\n");
    MockLayoutNode root;
    initBlock(root);

    MockLayoutNode outer;
    initBlock(outer);
    outer.setPadding("20px");

    MockLayoutNode inner;
    initBlock(inner);
    inner.setHeight("40px");

    outer.addChild(&inner);
    root.addChild(&outer);

    MockTextMetrics metrics;
    layoutTree(&root, 600.0f, metrics);

    // outer: content width = 600 - 40 padding = 560
    check(approx(outer.box.contentRect.width, 560.0f), "outer content = 600 - 40 padding");
    // inner: fills outer content area
    check(approx(inner.box.contentRect.width, 560.0f), "inner fills outer content area");
    // outer height: padding (20) + inner (40) + padding (20) = auto shrinks to 40
    // (the content height is just the inner's area, padding is separate)
    check(approx(outer.box.contentRect.height, 40.0f), "outer content height = inner 40px");
}

static void testBlockEmResolution() {
    printf("--- Layout: em-based dimensions ---\n");
    MockLayoutNode root;
    initBlock(root);

    MockLayoutNode child;
    initBlock(child);
    child.style["font-size"] = "20px";
    child.setWidth("10em");
    child.setHeight("5em");

    root.addChild(&child);

    MockTextMetrics metrics;
    layoutTree(&root, 800.0f, metrics);

    check(approx(child.box.contentRect.width, 200.0f), "10em at 20px font-size = 200px");
    check(approx(child.box.contentRect.height, 100.0f), "5em at 20px font-size = 100px");
}

// ========== Positioned Layout Tests ==========

static void testPositionRelative() {
    printf("--- Layout: position relative ---\n");
    MockLayoutNode root;
    initBlock(root);

    MockLayoutNode child;
    initBlock(child);
    child.setHeight("50px");
    child.style["position"] = "relative";
    child.style["top"] = "10px";
    child.style["left"] = "20px";

    root.addChild(&child);

    MockTextMetrics metrics;
    layoutTree(&root, 800.0f, metrics);

    // Relative: offset from normal position. Normal x=0, y=0.
    check(approx(child.box.contentRect.x, 20.0f), "relative: x offset by left:20px");
    check(approx(child.box.contentRect.y, 10.0f), "relative: y offset by top:10px");
    // Root height is not affected by relative offset
    check(approx(root.box.contentRect.height, 50.0f), "relative: doesn't affect parent height");
}

static void testPositionRelativeBottom() {
    printf("--- Layout: position relative bottom/right ---\n");
    MockLayoutNode root;
    initBlock(root);

    MockLayoutNode child;
    initBlock(child);
    child.setHeight("50px");
    child.style["position"] = "relative";
    child.style["bottom"] = "15px";
    child.style["right"] = "25px";

    root.addChild(&child);

    MockTextMetrics metrics;
    layoutTree(&root, 800.0f, metrics);

    // bottom:15 means move UP by 15; right:25 means move LEFT by 25
    check(approx(child.box.contentRect.y, -15.0f), "relative bottom: y offset up by 15px");
    check(approx(child.box.contentRect.x, -25.0f), "relative right: x offset left by 25px");
}

static void testPositionAbsolute() {
    printf("--- Layout: position absolute ---\n");
    MockLayoutNode root;
    initBlock(root);
    root.style["position"] = "relative";
    root.setHeight("400px");

    MockLayoutNode inflow;
    initBlock(inflow);
    inflow.setHeight("50px");

    MockLayoutNode absChild;
    initBlock(absChild);
    absChild.setWidth("100px");
    absChild.setHeight("60px");
    absChild.style["position"] = "absolute";
    absChild.style["top"] = "20px";
    absChild.style["left"] = "30px";

    root.addChild(&inflow);
    root.addChild(&absChild);

    MockTextMetrics metrics;
    layoutTree(&root, 800.0f, metrics);

    // Absolute child positioned at top:20, left:30 relative to containing block
    check(approx(absChild.box.contentRect.x, 30.0f), "absolute: x = left:30px");
    check(approx(absChild.box.contentRect.y, 20.0f), "absolute: y = top:20px");
    check(approx(absChild.box.contentRect.width, 100.0f), "absolute: explicit width preserved");
    check(approx(absChild.box.contentRect.height, 60.0f), "absolute: explicit height preserved");
    // Absolute doesn't affect in-flow height — root keeps explicit 400px
    check(approx(root.box.contentRect.height, 400.0f), "absolute: doesn't affect parent height");
    // In-flow child is at y=0
    check(approx(inflow.box.contentRect.y, 0.0f), "absolute: in-flow child unaffected");
}

static void testPositionAbsoluteBottomRight() {
    printf("--- Layout: position absolute bottom/right ---\n");
    MockLayoutNode root;
    initBlock(root);
    root.style["position"] = "relative";
    root.setWidth("600px");
    root.setHeight("400px");

    MockLayoutNode absChild;
    initBlock(absChild);
    absChild.setWidth("100px");
    absChild.setHeight("50px");
    absChild.style["position"] = "absolute";
    absChild.style["bottom"] = "10px";
    absChild.style["right"] = "20px";

    root.addChild(&absChild);

    MockTextMetrics metrics;
    layoutTree(&root, 800.0f, metrics);

    // bottom:10 -> y = cbHeight - bottom - height = 400 - 10 - 50 = 340
    check(approx(absChild.box.contentRect.y, 340.0f), "absolute bottom: y = 400-10-50 = 340");
    // right:20 -> x = cbWidth - right - width = 600 - 20 - 100 = 480
    check(approx(absChild.box.contentRect.x, 480.0f), "absolute right: x = 600-20-100 = 480");
}

// A shrink-to-fit absolute box's percentage max-width is of its containing
// block, not of its own fitted width: short text keeps its width, long text
// stops at the percentage.
static void testPositionAbsoluteShrinkMaxWidthPercent() {
    printf("--- Layout: absolute shrink-to-fit with max-width %% ---\n");
    MockLayoutNode root;
    initBlock(root);
    root.style["position"] = "relative";
    root.setWidth("800px");
    root.setHeight("400px");

    MockLayoutNode shortBox, shortText, longBox, longText;
    for (MockLayoutNode* b : {&shortBox, &longBox}) {
        initBlock(*b);
        b->style["position"] = "absolute";
        b->style["left"] = "10px";
        b->style["top"] = "0px";
        b->style["max-width"] = "46%";
    }
    shortText.isText = true;
    shortText.text = "hello world";                  // 11 * 16 * 0.6 = 105.6
    longText.isText = true;
    longText.text = std::string(100, 'x') + " " + std::string(10, 'y');
    shortBox.addChild(&shortText);
    longBox.addChild(&longText);
    root.addChild(&shortBox);
    root.addChild(&longBox);

    MockTextMetrics metrics;
    layoutTree(&root, 800.0f, metrics);

    check(approx(shortBox.box.contentRect.width, 105.6f), "abs max-width %: short text keeps its own width");
    check(approx(longBox.box.contentRect.width, 368.0f), "abs max-width %: long text stops at 46% of the containing block");
}

static void testFloatLeft() {
    printf("--- Layout: float left ---\n");
    MockLayoutNode root;
    initBlock(root);
    root.setWidth("400px");

    MockLayoutNode floater;
    initBlock(floater);
    floater.setWidth("100px");
    floater.setHeight("80px");
    floater.style["float"] = "left";

    MockLayoutNode content;
    initBlock(content);
    content.setHeight("50px");

    root.addChild(&floater);
    root.addChild(&content);

    MockTextMetrics metrics;
    layoutTree(&root, 800.0f, metrics);

    // Float is at top-left
    check(approx(floater.box.contentRect.x, 0.0f), "float left: x=0");
    check(approx(floater.box.contentRect.y, 0.0f), "float left: y=0");
    // An in-flow block box keeps the containing block's full width — its
    // border box may overlap the float; only line boxes shorten (CSS2 §9.5)
    check(approx(content.box.contentRect.x, 0.0f), "float left: block box keeps x=0");
    check(approx(content.box.contentRect.width, 400.0f), "float left: block box keeps full width");
}

static void testFloatRight() {
    printf("--- Layout: float right ---\n");
    MockLayoutNode root;
    initBlock(root);
    root.setWidth("400px");

    MockLayoutNode floater;
    initBlock(floater);
    floater.setWidth("100px");
    floater.setHeight("80px");
    floater.style["float"] = "right";

    MockLayoutNode content;
    initBlock(content);
    content.setHeight("50px");

    root.addChild(&floater);
    root.addChild(&content);

    MockTextMetrics metrics;
    layoutTree(&root, 800.0f, metrics);

    // Float is at top-right
    check(approx(floater.box.contentRect.x, 300.0f), "float right: x=300");
    check(approx(floater.box.contentRect.y, 0.0f), "float right: y=0");
    // In-flow block box keeps the full width (only line boxes shorten)
    check(approx(content.box.contentRect.x, 0.0f), "float right: content at x=0");
    check(approx(content.box.contentRect.width, 400.0f), "float right: block box keeps full width");
}

static void testClearBoth() {
    printf("--- Layout: clear both ---\n");
    MockLayoutNode root;
    initBlock(root);
    root.setWidth("400px");

    MockLayoutNode floater;
    initBlock(floater);
    floater.setWidth("100px");
    floater.setHeight("80px");
    floater.style["float"] = "left";

    MockLayoutNode cleared;
    initBlock(cleared);
    cleared.setHeight("30px");
    cleared.style["clear"] = "both";

    root.addChild(&floater);
    root.addChild(&cleared);

    MockTextMetrics metrics;
    layoutTree(&root, 800.0f, metrics);

    // Cleared element moves below the float
    check(approx(cleared.box.contentRect.y, 80.0f), "clear both: moved below float at y=80");
    // Root height includes both float and cleared element
    check(approx(root.box.contentRect.height, 110.0f), "clear both: root height = 80 + 30 = 110");
}

static void testFloatContainment() {
    printf("--- Layout: float containment ---\n");
    MockLayoutNode root;
    initBlock(root);
    root.setWidth("400px");

    MockLayoutNode floater;
    initBlock(floater);
    floater.setWidth("100px");
    floater.setHeight("200px");
    floater.style["float"] = "left";

    root.addChild(&floater);

    MockTextMetrics metrics;
    layoutTree(&root, 800.0f, metrics);

    // Container auto-height should contain the float
    check(approx(root.box.contentRect.height, 200.0f), "float containment: root height includes float");
}

static void testOverflowClipping() {
    printf("--- Layout: overflow clipping ---\n");
    MockLayoutNode root;
    initBlock(root);
    root.setWidth("200px");
    root.setHeight("100px");
    root.style["overflow"] = "hidden";

    // Child extends beyond parent
    MockLayoutNode child;
    initBlock(child);
    child.setWidth("300px");  // wider than parent
    child.setHeight("150px"); // taller than parent

    root.addChild(&child);

    MockTextMetrics metrics;
    layoutTree(&root, 800.0f, metrics);
    applyOverflowClipping(&root);

    // Child should be clipped to parent's content area
    check(approx(child.box.contentRect.width, 200.0f), "overflow clip: width clipped to parent 200px");
    check(approx(child.box.contentRect.height, 100.0f), "overflow clip: height clipped to parent 100px");
}

static void testOverflowVisible() {
    printf("--- Layout: overflow visible (no clipping) ---\n");
    MockLayoutNode root;
    initBlock(root);
    root.setWidth("200px");
    root.setHeight("100px");
    root.style["overflow"] = "visible";

    MockLayoutNode child;
    initBlock(child);
    child.setWidth("300px");
    child.setHeight("150px");

    root.addChild(&child);

    MockTextMetrics metrics;
    layoutTree(&root, 800.0f, metrics);
    applyOverflowClipping(&root);

    // overflow:visible -> no clipping
    check(approx(child.box.contentRect.width, 300.0f), "overflow visible: width not clipped");
    check(approx(child.box.contentRect.height, 150.0f), "overflow visible: height not clipped");
}

static void testPositionAbsoluteStretch() {
    printf("--- Layout: position absolute stretch ---\n");
    MockLayoutNode root;
    initBlock(root);
    root.style["position"] = "relative";
    root.setWidth("600px");
    root.setHeight("400px");

    MockLayoutNode absChild;
    initBlock(absChild);
    absChild.style["position"] = "absolute";
    absChild.style["top"] = "10px";
    absChild.style["bottom"] = "20px";
    absChild.style["left"] = "30px";
    absChild.style["right"] = "40px";
    // width/height = auto, so stretch between offsets

    root.addChild(&absChild);

    MockTextMetrics metrics;
    layoutTree(&root, 800.0f, metrics);

    // width = 600 - 30 - 40 = 530
    check(approx(absChild.box.contentRect.width, 530.0f), "absolute stretch: width = 600-30-40 = 530");
    // height = 400 - 10 - 20 = 370
    check(approx(absChild.box.contentRect.height, 370.0f), "absolute stretch: height = 400-10-20 = 370");
}

static void testPositionAbsoluteInTable() {
    printf("--- Layout: absolute positioning in table ---\n");
    MockLayoutNode root;
    initBlock(root);
    root.setDisplay("table");
    root.style["position"] = "relative";
    root.setWidth("500px");
    root.setHeight("300px");
    root.style["border-collapse"] = "separate";
    root.style["border-spacing"] = "0";

    MockLayoutNode absChild;
    initBlock(absChild);
    absChild.style["position"] = "absolute";
    absChild.setWidth("80px");
    absChild.setHeight("40px");
    absChild.style["top"] = "10px";
    absChild.style["left"] = "20px";

    root.addChild(&absChild);

    MockTextMetrics metrics;
    layoutTree(&root, 800.0f, metrics);

    check(approx(absChild.box.contentRect.x, 20.0f), "table abs: x = left:20");
    check(approx(absChild.box.contentRect.y, 10.0f), "table abs: y = top:10");
    check(approx(absChild.box.contentRect.width, 80.0f), "table abs: width preserved");
    check(approx(absChild.box.contentRect.height, 40.0f), "table abs: height preserved");
}

static void testPositionAbsoluteInTableBottomRight() {
    printf("--- Layout: absolute in table bottom/right ---\n");
    MockLayoutNode root;
    initBlock(root);
    root.setDisplay("table");
    root.style["position"] = "relative";
    root.setWidth("500px");
    root.setHeight("300px");
    root.style["border-collapse"] = "separate";
    root.style["border-spacing"] = "0";

    MockLayoutNode absChild;
    initBlock(absChild);
    absChild.style["position"] = "absolute";
    absChild.setWidth("100px");
    absChild.setHeight("50px");
    absChild.style["bottom"] = "10px";
    absChild.style["right"] = "20px";

    root.addChild(&absChild);

    MockTextMetrics metrics;
    layoutTree(&root, 800.0f, metrics);

    // x = 500 - 20 - 100 = 380
    check(approx(absChild.box.contentRect.x, 380.0f), "table abs bottom/right: x = 380");
    // y = 300 - 10 - 50 = 240
    check(approx(absChild.box.contentRect.y, 240.0f), "table abs bottom/right: y = 240");
}

// ========== Containing block walk tests ==========

static void testAbsoluteContainingBlockWalk() {
    printf("--- Layout: absolute containing block walk ---\n");
    // Absolute child should skip static parent and position against positioned grandparent
    MockLayoutNode grandparent;
    initBlock(grandparent);
    grandparent.style["position"] = "relative";
    grandparent.setWidth("600px");
    grandparent.setHeight("400px");

    MockLayoutNode parent;
    initBlock(parent);
    // parent is position: static (default from initBlock)
    parent.setWidth("300px");
    parent.setHeight("200px");

    MockLayoutNode absChild;
    initBlock(absChild);
    absChild.style["position"] = "absolute";
    absChild.setWidth("100px");
    absChild.setHeight("50px");
    absChild.style["bottom"] = "10px";
    absChild.style["right"] = "20px";

    grandparent.addChild(&parent);
    parent.addChild(&absChild);

    MockTextMetrics metrics;
    layoutTree(&grandparent, 800.0f, metrics);

    // Containing block is grandparent (600x400), not parent (300x200)
    // CB position in abs space: grandparent is at its own contentRect position
    // absChild should be at bottom:10 right:20 of 600x400 = (480, 340) in CB space
    // But contentRect is DOM-parent-relative, so we need to account for the
    // parent's position within the grandparent
    float parentAbsX = parent.box.contentRect.x;
    float parentAbsY = parent.box.contentRect.y;

    // In CB space: x = 600 - 20 - 100 = 480, y = 400 - 10 - 50 = 340
    // In DOM-parent-relative space: subtract parent's position in grandparent
    float expectedX = 480.0f - parentAbsX;
    float expectedY = 340.0f - parentAbsY;

    check(approx(absChild.box.contentRect.x, expectedX),
          "CB walk: absolute child positioned against grandparent, not parent (x)");
    check(approx(absChild.box.contentRect.y, expectedY),
          "CB walk: absolute child positioned against grandparent, not parent (y)");
    check(approx(absChild.box.contentRect.width, 100.0f), "CB walk: width preserved");
}

static void testPositionFixed() {
    printf("--- Layout: position fixed uses viewport ---\n");
    MockLayoutNode root;
    initBlock(root);
    root.style["position"] = "relative";
    root.setWidth("600px");
    root.setHeight("400px");

    MockLayoutNode fixedChild;
    initBlock(fixedChild);
    fixedChild.style["position"] = "fixed";
    fixedChild.setWidth("200px");
    fixedChild.setHeight("100px");
    fixedChild.style["top"] = "0px";
    fixedChild.style["left"] = "0px";

    root.addChild(&fixedChild);

    MockTextMetrics metrics;
    Viewport vp{800.0f, 600.0f};
    layoutTree(&root, vp, metrics);

    // Fixed element ignores positioned parent, uses viewport
    check(approx(fixedChild.box.contentRect.width, 200.0f), "fixed: width preserved");
    check(approx(fixedChild.box.contentRect.height, 100.0f), "fixed: height preserved");
    // top:0 left:0 relative to viewport, but stored as DOM-parent-relative
    // root.contentRect = some position, fixedChild should be at (0,0) in viewport
    // minus root's absolute position
    float rootAbsX = root.box.contentRect.x;
    float rootAbsY = root.box.contentRect.y;
    check(approx(fixedChild.box.contentRect.x, -rootAbsX),
          "fixed: x positioned at viewport left");
    check(approx(fixedChild.box.contentRect.y, -rootAbsY),
          "fixed: y positioned at viewport top");
}

static void testFixedStretchToViewport() {
    printf("--- Layout: fixed element stretches to viewport ---\n");
    MockLayoutNode root;
    initBlock(root);
    root.setWidth("400px");
    root.setHeight("300px");

    MockLayoutNode fixedChild;
    initBlock(fixedChild);
    fixedChild.style["position"] = "fixed";
    fixedChild.style["top"] = "0px";
    fixedChild.style["bottom"] = "0px";
    fixedChild.style["left"] = "0px";
    fixedChild.style["right"] = "0px";

    root.addChild(&fixedChild);

    MockTextMetrics metrics;
    Viewport vp{1024.0f, 768.0f};
    layoutTree(&root, vp, metrics);

    // Fixed with inset:0 should stretch to viewport, not parent
    check(approx(fixedChild.box.contentRect.width, 1024.0f),
          "fixed stretch: width = viewport width");
    check(approx(fixedChild.box.contentRect.height, 768.0f),
          "fixed stretch: height = viewport height");
}

// CSS 2.1 §10.3.7 / §10.6.4: offsets pinned on both sides, a definite size,
// and auto margins — the leftover space is split between the margins, which
// centres the box (the modal-dialog UA style).
static void testFixedAutoMarginsCentre() {
    printf("--- Layout: fixed inset:0 + margin:auto centres ---\n");
    MockLayoutNode root;
    initBlock(root);
    root.setWidth("400px");
    root.setHeight("300px");

    MockLayoutNode box;
    initBlock(box);
    box.style["position"] = "fixed";
    box.style["top"] = "0px";
    box.style["bottom"] = "0px";
    box.style["left"] = "0px";
    box.style["right"] = "0px";
    box.setWidth("200px");
    box.setHeight("100px");
    box.style["margin-top"] = "auto";
    box.style["margin-bottom"] = "auto";
    box.style["margin-left"] = "auto";
    box.style["margin-right"] = "auto";

    // Only the start margin auto: the box goes to the end edge.
    MockLayoutNode end;
    initBlock(end);
    end.style["position"] = "fixed";
    end.style["left"] = "0px";
    end.style["right"] = "10px";
    end.style["top"] = "0px";
    end.setWidth("100px");
    end.setHeight("20px");
    end.style["margin-left"] = "auto";

    root.addChild(&box);
    root.addChild(&end);

    MockTextMetrics metrics;
    Viewport vp{1000.0f, 800.0f};
    layoutTree(&root, vp, metrics);

    const float ax = root.box.contentRect.x + box.box.contentRect.x;
    const float ay = root.box.contentRect.y + box.box.contentRect.y;
    check(approx(box.box.contentRect.width, 200.0f), "auto margins: width kept");
    check(approx(box.box.contentRect.height, 100.0f), "auto margins: height kept");
    check(approx(ax, 400.0f), "auto margins: centred horizontally in the viewport (x = 400)");
    check(approx(ay, 350.0f), "auto margins: centred vertically in the viewport (y = 350)");
    check(approx(box.box.margin.left, 400.0f) && approx(box.box.margin.bottom, 350.0f),
          "auto margins: used values are the split leftover");
    const float ex = root.box.contentRect.x + end.box.contentRect.x;
    check(approx(ex, 890.0f), "one auto margin takes all the leftover (x = 1000-10-100)");
}

// width/height: fit-content between two pinned offsets is content-sized, not
// stretched (the dialog UA style).
static void testAbsoluteFitContentNotStretched() {
    printf("--- Layout: fit-content absolute box is not stretched ---\n");
    MockLayoutNode root;
    initBlock(root);
    root.style["position"] = "relative";
    root.setWidth("600px");
    root.setHeight("400px");

    MockLayoutNode box;
    initBlock(box);
    box.style["position"] = "absolute";
    box.style["top"] = "0px";
    box.style["bottom"] = "0px";
    box.style["left"] = "0px";
    box.style["right"] = "0px";
    box.setWidth("fit-content");
    box.setHeight("fit-content");

    MockLayoutNode inner;
    initBlock(inner);
    inner.setWidth("120px");
    inner.setHeight("30px");
    box.addChild(&inner);
    root.addChild(&box);

    MockTextMetrics metrics;
    layoutTree(&root, 800.0f, metrics);

    check(approx(box.box.contentRect.width, 120.0f),
          "fit-content: width is the content's, not 600");
    check(approx(box.box.contentRect.height, 30.0f),
          "fit-content: height is the content's, not 400");
}

static void testAbsoluteNoPositionedAncestor() {
    printf("--- Layout: absolute with no positioned ancestor uses viewport ---\n");
    MockLayoutNode root;
    initBlock(root);
    // root is position: static
    root.setWidth("400px");
    root.setHeight("300px");

    MockLayoutNode absChild;
    initBlock(absChild);
    absChild.style["position"] = "absolute";
    absChild.style["top"] = "0px";
    absChild.style["bottom"] = "0px";
    absChild.style["left"] = "0px";
    absChild.style["right"] = "0px";

    root.addChild(&absChild);

    MockTextMetrics metrics;
    Viewport vp{800.0f, 600.0f};
    layoutTree(&root, vp, metrics);

    // No positioned ancestor: uses viewport as initial containing block
    check(approx(absChild.box.contentRect.width, 800.0f),
          "no CB: absolute stretches to viewport width");
    check(approx(absChild.box.contentRect.height, 600.0f),
          "no CB: absolute stretches to viewport height");
}

static void testNestedAbsolute() {
    printf("--- Layout: nested absolute elements ---\n");
    MockLayoutNode root;
    initBlock(root);
    root.style["position"] = "relative";
    root.setWidth("600px");
    root.setHeight("400px");

    MockLayoutNode outer;
    initBlock(outer);
    outer.style["position"] = "absolute";
    outer.setWidth("300px");
    outer.setHeight("200px");
    outer.style["top"] = "50px";
    outer.style["left"] = "50px";

    MockLayoutNode inner;
    initBlock(inner);
    inner.style["position"] = "absolute";
    inner.setWidth("100px");
    inner.setHeight("80px");
    inner.style["top"] = "10px";
    inner.style["left"] = "10px";

    root.addChild(&outer);
    outer.addChild(&inner);

    MockTextMetrics metrics;
    layoutTree(&root, 800.0f, metrics);

    // Outer positioned at (50, 50) relative to root
    check(approx(outer.box.contentRect.x, 50.0f), "nested abs: outer x = 50");
    check(approx(outer.box.contentRect.y, 50.0f), "nested abs: outer y = 50");
    // Inner positioned at (10, 10) relative to outer (its containing block)
    check(approx(inner.box.contentRect.x, 10.0f), "nested abs: inner x = 10");
    check(approx(inner.box.contentRect.y, 10.0f), "nested abs: inner y = 10");
}

// CSS 2.1 §10.3.7 / §10.6.4: with both offsets on an axis `auto`, an
// out-of-flow box goes at its static position — where its hypothetical in-flow
// box would have started — not at the containing block's origin. Three flows
// reach an out-of-flow child by three different code paths, so all three are
// checked: a pure block run, an inline formatting context (the block's own IFC
// branch), and an inline run inside a block formatting context.
static void testStaticPositionAfterBlock() {
    printf("--- Layout: static position after a block sibling ---\n");
    MockLayoutNode root;
    initBlock(root);
    root.style["position"] = "relative";
    root.setWidth("300px");
    root.setHeight("100px");

    MockLayoutNode spacer;
    initBlock(spacer);
    spacer.setHeight("20px");

    MockLayoutNode abs;
    initBlock(abs);
    abs.style["position"] = "absolute";
    abs.setWidth("50px");
    abs.setHeight("10px");

    root.addChild(&spacer);
    root.addChild(&abs);

    MockTextMetrics metrics;
    layoutTree(&root, 800.0f, metrics);

    check(approx(abs.box.contentRect.x, 0.0f), "static pos (block): x = 0");
    check(approx(abs.box.contentRect.y, 20.0f),
          "static pos (block): y below the 20px sibling");
}

static void testStaticPositionAfterInlineBlock() {
    printf("--- Layout: static position after an inline-block sibling ---\n");
    MockLayoutNode root;
    initBlock(root);
    root.style["position"] = "relative";
    root.setWidth("300px");
    root.setHeight("100px");

    // An inline-block sibling makes the parent run its inline formatting
    // context instead of the block one.
    MockLayoutNode title;
    initBlock(title, "span");
    title.setDisplay("inline-block");
    title.setHeight("30px");
    title.setWidth("40px");

    MockLayoutNode abs;
    initBlock(abs);
    abs.style["position"] = "absolute";
    abs.setWidth("50px");
    abs.setHeight("10px");

    root.addChild(&title);
    root.addChild(&abs);

    MockTextMetrics metrics;
    layoutTree(&root, 800.0f, metrics);

    check(approx(abs.box.contentRect.x, 0.0f),
          "static pos (inline-block): x = 0");
    // The line box is the inline-block's height plus the strut's descent
    // below the baseline it sits on, so the static position is just below the
    // sibling — the point being that it is not 0.
    check(abs.box.contentRect.y >= title.box.contentRect.height &&
          abs.box.contentRect.y < title.box.contentRect.height + 8.0f,
          "static pos (inline-block): y below the line the sibling made");
}

static void testStaticPositionAfterText() {
    printf("--- Layout: static position after inline text ---\n");
    MockLayoutNode root;
    initBlock(root);
    root.style["position"] = "relative";
    root.setWidth("300px");
    root.setHeight("100px");

    MockLayoutNode text;
    text.isText = true;
    text.text = "hello";

    MockLayoutNode abs;
    initBlock(abs);
    abs.style["position"] = "absolute";
    abs.setWidth("50px");
    abs.setHeight("10px");

    root.addChild(&text);
    root.addChild(&abs);

    MockTextMetrics metrics;
    layoutTree(&root, 800.0f, metrics);

    // MockTextMetrics reports 16 * 1.2 = 19.2px for a line of 16px text.
    check(approx(abs.box.contentRect.x, 0.0f), "static pos (text): x = 0");
    check(abs.box.contentRect.y > 0.0f,
          "static pos (text): y below the text line");

    // One the cascade made a block of an inline: where the text ends.
    abs.style["-hl-was-inline"] = "1";
    markDirty(&abs);
    layoutTree(&root, 800.0f, metrics);
    const auto& runs = text.box.textRuns;
    check(!runs.empty() && approx(abs.box.contentRect.x, runs.back().x + runs.back().width) && runs.back().width > 0.0f,
          "static pos (text): an inline-level box after the text");
    check(approx(abs.box.contentRect.y, 0.0f), "static pos (text): and on its line");

    // Beside a block, the text is an anonymous block's.
    MockLayoutNode below;
    initBlock(below);
    below.setHeight("20px");
    root.addChild(&below);
    markDirty(&root);
    layoutTree(&root, 800.0f, metrics);
    check(!runs.empty() && approx(abs.box.contentRect.x, runs.back().x + runs.back().width) && approx(abs.box.contentRect.y, 0.0f),
          "static pos (text): the same in an anonymous block");
}

static void testStaticPositionFixedDropdown() {
    printf("--- Layout: fixed dropdown lands under its trigger ---\n");
    // The shape every menu bar has: a floated menu whose title is inline-block
    // and whose options panel is position:fixed with no offsets. Both menus
    // must get their own position, not the viewport corner.
    MockLayoutNode bar;
    initBlock(bar);
    bar.setWidth("400px");
    bar.setHeight("32px");

    MockLayoutNode menu1, title1, opts1;
    initBlock(menu1);
    menu1.style["float"] = "left";
    initBlock(title1);
    title1.setDisplay("inline-block");
    title1.setWidth("40px");
    title1.setHeight("32px");
    initBlock(opts1);
    opts1.style["position"] = "fixed";
    opts1.setWidth("150px");
    opts1.setHeight("18px");
    menu1.addChild(&title1);
    menu1.addChild(&opts1);

    MockLayoutNode menu2, title2, opts2;
    initBlock(menu2);
    menu2.style["float"] = "left";
    initBlock(title2);
    title2.setDisplay("inline-block");
    title2.setWidth("60px");
    title2.setHeight("32px");
    initBlock(opts2);
    opts2.style["position"] = "fixed";
    opts2.setWidth("150px");
    opts2.setHeight("18px");
    menu2.addChild(&title2);
    menu2.addChild(&opts2);

    bar.addChild(&menu1);
    bar.addChild(&menu2);

    MockTextMetrics metrics;
    Viewport vp{800.0f, 600.0f};
    layoutTree(&bar, vp, metrics);

    // Boxes are stored relative to their DOM parent, so "under my own title"
    // is y past the title's line and x at the menu's own content edge. Before
    // the static position existed both panels landed at (0, 0) — the viewport
    // corner — on top of each other and of the menu bar.
    check(opts1.box.contentRect.y >= 32.0f, "dropdown 1: y under its title");
    check(opts2.box.contentRect.y >= 32.0f, "dropdown 2: y under its title");
    check(approx(opts1.box.contentRect.y, opts2.box.contentRect.y),
          "both dropdowns hang off the same menu-bar row");
    check(approx(opts1.box.contentRect.x, 0.0f),
          "dropdown 1: x at its own menu's content edge");
    check(approx(opts2.box.contentRect.x, 0.0f),
          "dropdown 2: x at its own menu's content edge");
    // The second menu is floated past the first, so the same parent-relative x
    // is a different place on screen: the panels do not stack.
    check(menu2.box.contentRect.x > menu1.box.contentRect.x,
          "the two menus (and so their panels) sit side by side");
}

// ========== Entry point ==========

void testLayout() {
    // Length resolution
    testResolveLengthPx();
    testResolveLengthEm();
    testResolveLengthPercent();
    testResolveLengthAuto();
    testResolveLengthNamed();
    testResolveLengthUnitless();
    testResolveLengthAdditionalUnits();

    // Block layout
    testBlockSingleChild();
    testBlockMultipleChildren();
    testBlockExplicitWidth();
    testBlockExplicitHeight();
    testBlockMargin();
    testBlockMarginCollapsing();
    testBlockPadding();
    testBlockBorder();
    testBlockPercentWidth();
    testBlockDisplayNone();
    testBlockBoxSizing();
    testBlockMinMaxWidth();
    testBlockNested();
    testBlockEmResolution();

    // Floats & clear
    testFloatLeft();
    testFloatRight();
    testClearBoth();
    testFloatContainment();

    // Overflow clipping
    testOverflowClipping();
    testOverflowVisible();

    // Positioned layout
    testPositionRelative();
    testPositionRelativeBottom();
    testPositionAbsolute();
    testPositionAbsoluteBottomRight();
    testPositionAbsoluteShrinkMaxWidthPercent();
    testPositionAbsoluteStretch();
    testFixedAutoMarginsCentre();
    testAbsoluteFitContentNotStretched();
    testPositionAbsoluteInTable();
    testPositionAbsoluteInTableBottomRight();

    // Containing block walk & position:fixed
    testAbsoluteContainingBlockWalk();
    testPositionFixed();
    testFixedStretchToViewport();
    testAbsoluteNoPositionedAncestor();
    testNestedAbsolute();

    // Static position (offsets omitted)
    testStaticPositionAfterBlock();
    testStaticPositionAfterInlineBlock();
    testStaticPositionAfterText();
    testStaticPositionFixedDropdown();
}
