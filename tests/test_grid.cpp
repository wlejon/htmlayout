#include "test_grid.h"
#include "test_helpers.h"
#include "layout/box.h"
#include "layout/formatting_context.h"
#include "css/color.h"
#include "css/properties.h"
#include <cmath>
#include <unordered_map>

using namespace htmlayout::layout;
using namespace htmlayout::css;

struct GridNode : public LayoutNode {
    std::string tag = "div";
    bool isText = false;
    std::string text;
    GridNode* parentNode = nullptr;
    std::vector<LayoutNode*> childNodes;
    ComputedStyle style_;

    std::string_view tagName() const override { return tag; }
    bool isTextNode() const override { return isText; }
    std::string_view textContent() const override { return text; }
    LayoutNode* parent() const override { return parentNode; }
    std::span<LayoutNode* const> children() const override {
        return childNodes;
    }
    const ComputedStyle& computedStyle() const override { return style_; }

    void addChild(GridNode* child) {
        child->parentNode = this;
        childNodes.push_back(child);
    }

    void initBlock() {
        style_["display"] = "block";
        style_["position"] = "static";
        style_["width"] = "auto";
        style_["height"] = "auto";
        style_["min-width"] = "0";
        style_["min-height"] = "0";
        style_["max-width"] = "none";
        style_["max-height"] = "none";
        style_["margin-top"] = "0";
        style_["margin-right"] = "0";
        style_["margin-bottom"] = "0";
        style_["margin-left"] = "0";
        style_["padding-top"] = "0";
        style_["padding-right"] = "0";
        style_["padding-bottom"] = "0";
        style_["padding-left"] = "0";
        style_["border-top-width"] = "0";
        style_["border-right-width"] = "0";
        style_["border-bottom-width"] = "0";
        style_["border-left-width"] = "0";
        style_["border-top-style"] = "none";
        style_["border-right-style"] = "none";
        style_["border-bottom-style"] = "none";
        style_["border-left-style"] = "none";
        style_["box-sizing"] = "content-box";
        style_["font-size"] = "16px";
        style_["overflow"] = "visible";
    }
};

struct GridMetrics : public TextMetrics {
    float measureWidth(std::string_view text, std::string_view, float fontSize, std::string_view) override {
        return static_cast<float>(text.size()) * fontSize * 0.6f;
    }
    float lineHeight(std::string_view, float fontSize, std::string_view) override {
        return fontSize * 1.2f;
    }
};

static bool approx(float a, float b, float tol = 1.0f) {
    return std::abs(a - b) < tol;
}

// ========== Grid Layout Tests ==========

static void testGridFixedColumns() {
    printf("--- Grid: fixed column widths ---\n");
    GridNode grid;
    grid.initBlock();
    grid.style_["display"] = "grid";
    grid.style_["grid-template-columns"] = "100px 200px 100px";
    grid.style_["width"] = "400px";
    grid.style_["row-gap"] = "0";
    grid.style_["column-gap"] = "0";

    GridNode c1, c2, c3;
    c1.initBlock(); c1.style_["height"] = "50px";
    c2.initBlock(); c2.style_["height"] = "50px";
    c3.initBlock(); c3.style_["height"] = "50px";

    grid.addChild(&c1);
    grid.addChild(&c2);
    grid.addChild(&c3);

    GridMetrics metrics;
    layoutTree(&grid, 800.0f, metrics);

    check(approx(c1.box.contentRect.width, 100.0f), "grid col 1 width = 100");
    check(approx(c2.box.contentRect.width, 200.0f), "grid col 2 width = 200");
    check(approx(c3.box.contentRect.width, 100.0f), "grid col 3 width = 100");
    // All on same row
    check(approx(c1.box.contentRect.y, c2.box.contentRect.y, 1.0f), "grid items on same row");
    // c2 starts after c1
    check(c2.box.contentRect.x > c1.box.contentRect.x, "c2 right of c1");
}

static void testGridFrUnits() {
    printf("--- Grid: fr units ---\n");
    GridNode grid;
    grid.initBlock();
    grid.style_["display"] = "grid";
    grid.style_["grid-template-columns"] = "1fr 2fr";
    grid.style_["width"] = "300px";
    grid.style_["row-gap"] = "0";
    grid.style_["column-gap"] = "0";

    GridNode c1, c2;
    c1.initBlock(); c1.style_["height"] = "40px";
    c2.initBlock(); c2.style_["height"] = "40px";

    grid.addChild(&c1);
    grid.addChild(&c2);

    GridMetrics metrics;
    layoutTree(&grid, 800.0f, metrics);

    // 1fr + 2fr = 3fr total, 300px / 3 = 100px per fr
    check(approx(c1.box.contentRect.width, 100.0f), "1fr = 100px");
    check(approx(c2.box.contentRect.width, 200.0f), "2fr = 200px");
}

static void testGridFrMinContentFloor() {
    printf("--- Grid: fr track floors at min-content ---\n");
    GridNode grid;
    grid.initBlock();
    grid.style_["display"] = "grid";
    grid.style_["grid-template-columns"] = "220px 1fr 220px";
    grid.style_["width"] = "660px";
    grid.style_["row-gap"] = "0";
    grid.style_["column-gap"] = "0";

    GridNode c1, c2, c3, inner;
    c1.initBlock(); c1.style_["height"] = "40px";
    c2.initBlock();
    c2.style_["min-width"] = "auto";
    inner.initBlock();
    inner.style_["width"] = "232px";
    inner.style_["height"] = "40px";
    c2.addChild(&inner);
    c3.initBlock(); c3.style_["height"] = "40px";

    grid.addChild(&c1);
    grid.addChild(&c2);
    grid.addChild(&c3);

    GridMetrics metrics;
    layoutTree(&grid, 800.0f, metrics);

    // Free space would give the 1fr track 220px, but the middle item's
    // min-content contribution (232px fixed-width child) floors the flexible
    // track at 232 — overflowing the 660px grid by 12px, matching Chromium.
    check(approx(c2.box.contentRect.width, 232.0f), "1fr track floored at min-content 232");
    check(approx(c3.box.contentRect.x, 452.0f), "third track pushed to x=452");

    // min-width: 0 takes the automatic minimum away, and with it the floor.
    c2.style_["min-width"] = "0";
    markDirty(&c2);
    layoutTree(&grid, 800.0f, metrics);
    check(approx(c2.box.contentRect.width, 220.0f), "1fr track shrinks past a min-width: 0 item's content");
}

static void testGridMultiRow() {
    printf("--- Grid: multiple rows ---\n");
    GridNode grid;
    grid.initBlock();
    grid.style_["display"] = "grid";
    grid.style_["grid-template-columns"] = "1fr 1fr";
    grid.style_["width"] = "200px";
    grid.style_["row-gap"] = "0";
    grid.style_["column-gap"] = "0";

    GridNode c1, c2, c3, c4;
    c1.initBlock(); c1.style_["height"] = "30px";
    c2.initBlock(); c2.style_["height"] = "30px";
    c3.initBlock(); c3.style_["height"] = "40px";
    c4.initBlock(); c4.style_["height"] = "40px";

    grid.addChild(&c1);
    grid.addChild(&c2);
    grid.addChild(&c3);
    grid.addChild(&c4);

    GridMetrics metrics;
    layoutTree(&grid, 800.0f, metrics);

    // c1, c2 on row 0; c3, c4 on row 1
    check(approx(c1.box.contentRect.y, c2.box.contentRect.y, 1.0f), "row 0: c1 and c2 same y");
    check(approx(c3.box.contentRect.y, c4.box.contentRect.y, 1.0f), "row 1: c3 and c4 same y");
    check(c3.box.contentRect.y > c1.box.contentRect.y, "row 1 below row 0");
}

static void testGridWithGap() {
    printf("--- Grid: with gap ---\n");
    GridNode grid;
    grid.initBlock();
    grid.style_["display"] = "grid";
    grid.style_["grid-template-columns"] = "1fr 1fr";
    grid.style_["width"] = "210px";
    grid.style_["row-gap"] = "10px";
    grid.style_["column-gap"] = "10px";

    GridNode c1, c2, c3, c4;
    c1.initBlock(); c1.style_["height"] = "50px";
    c2.initBlock(); c2.style_["height"] = "50px";
    c3.initBlock(); c3.style_["height"] = "50px";
    c4.initBlock(); c4.style_["height"] = "50px";

    grid.addChild(&c1);
    grid.addChild(&c2);
    grid.addChild(&c3);
    grid.addChild(&c4);

    GridMetrics metrics;
    layoutTree(&grid, 800.0f, metrics);

    // Each column should be (210 - 10) / 2 = 100px
    check(approx(c1.box.contentRect.width, 100.0f), "grid with gap: col width = 100");
    // Row gap should separate rows
    float rowGap = c3.box.contentRect.y - (c1.box.contentRect.y + c1.box.contentRect.height);
    check(rowGap > 5.0f, "grid: row gap present");
}

static void testGridRepeat() {
    printf("--- Grid: repeat() ---\n");
    GridNode grid;
    grid.initBlock();
    grid.style_["display"] = "grid";
    grid.style_["grid-template-columns"] = "repeat(3, 1fr)";
    grid.style_["width"] = "300px";
    grid.style_["row-gap"] = "0";
    grid.style_["column-gap"] = "0";

    GridNode c1, c2, c3;
    c1.initBlock(); c1.style_["height"] = "30px";
    c2.initBlock(); c2.style_["height"] = "30px";
    c3.initBlock(); c3.style_["height"] = "30px";

    grid.addChild(&c1);
    grid.addChild(&c2);
    grid.addChild(&c3);

    GridMetrics metrics;
    layoutTree(&grid, 800.0f, metrics);

    check(approx(c1.box.contentRect.width, 100.0f), "repeat(3, 1fr): each = 100px");
    check(approx(c2.box.contentRect.width, 100.0f), "repeat(3, 1fr): each = 100px");
    check(approx(c3.box.contentRect.width, 100.0f), "repeat(3, 1fr): each = 100px");
}

// ========== Color Parsing Tests ==========

static void testColorNamed() {
    printf("--- Color: named colors ---\n");
    auto c = parseColor("red");
    check(c.r == 255 && c.g == 0 && c.b == 0 && c.a == 255, "red = 255,0,0,255");

    c = parseColor("blue");
    check(c.r == 0 && c.g == 0 && c.b == 255, "blue = 0,0,255");

    c = parseColor("transparent");
    check(c.a == 0, "transparent alpha = 0");

    c = parseColor("rebeccapurple");
    check(c.r == 102 && c.g == 51 && c.b == 153, "rebeccapurple = 102,51,153");
}

static void testColorHex() {
    printf("--- Color: hex ---\n");
    auto c = parseColor("#ff0000");
    check(c.r == 255 && c.g == 0 && c.b == 0, "#ff0000 = red");

    c = parseColor("#0f0");
    check(c.r == 0 && c.g == 255 && c.b == 0, "#0f0 = green");

    c = parseColor("#00ff0080");
    check(c.r == 0 && c.g == 255 && c.b == 0 && c.a == 128, "#00ff0080 alpha = 128");

    c = parseColor("#F00");
    check(c.r == 255 && c.g == 0 && c.b == 0, "#F00 case insensitive");
}

static void testColorRgb() {
    printf("--- Color: rgb()/rgba() ---\n");
    auto c = parseColor("rgb(128, 64, 32)");
    check(c.r == 128 && c.g == 64 && c.b == 32 && c.a == 255, "rgb(128,64,32)");

    c = parseColor("rgba(255, 0, 0, 0.5)");
    check(c.r == 255 && c.g == 0 && c.b == 0, "rgba red channel");
    check(c.a >= 126 && c.a <= 128, "rgba alpha 0.5 -> ~128");
}

static void testColorHsl() {
    printf("--- Color: hsl() ---\n");
    auto c = parseColor("hsl(0, 100%, 50%)");
    check(c.r >= 254 && c.g <= 1 && c.b <= 1, "hsl(0,100%,50%) = red");

    c = parseColor("hsl(120, 100%, 50%)");
    check(c.g >= 254 && c.r <= 1 && c.b <= 1, "hsl(120,100%,50%) = green");

    c = parseColor("hsl(240, 100%, 50%)");
    check(c.b >= 254 && c.r <= 1 && c.g <= 1, "hsl(240,100%,50%) = blue");
}

// ========== Attribute Selector Case Insensitive Tests ==========

static void testAttrCaseInsensitive() {
    printf("--- Selector: attribute case-insensitive flag ---\n");

    MockElement elem;
    elem.tag = "div";
    elem.attrs["type"] = "TEXT";
    elem.attrs["data-kind"] = "TEXT";

    // Letter case counts, but for the attributes HTML lists
    check(!parseSelector("[data-kind=text]").matches(elem), "[data-kind=text] does NOT match 'TEXT' (case-sensitive)");
    check(parseSelector("[type=text]").matches(elem), "[type=text] matches 'TEXT' on an HTML element");
    check(!parseSelector("[type=text s]").matches(elem), "[type=text s] does NOT match 'TEXT'");

    // Case-insensitive match should match
    auto sel2 = parseSelector("[type=text i]");
    check(sel2.matches(elem), "[type=text i] matches 'TEXT' (case-insensitive)");

    // Exact case should still match
    auto sel3 = parseSelector("[type=TEXT]");
    check(sel3.matches(elem), "[type=TEXT] matches 'TEXT' exactly");
}

// ========== Line Height Resolution Tests ==========

static void testLineHeightResolution() {
    printf("--- Line height: normal/unitless resolution ---\n");

    // normal -> 1.2 * fontSize
    check(approx(resolveLineHeight("normal", 16.0f), 19.2f), "line-height: normal at 16px = 19.2");
    check(approx(resolveLineHeight("normal", 20.0f), 24.0f), "line-height: normal at 20px = 24.0");

    // Unitless multiplier
    check(approx(resolveLineHeight("1.5", 16.0f), 24.0f), "line-height: 1.5 at 16px = 24.0");
    check(approx(resolveLineHeight("2", 16.0f), 32.0f), "line-height: 2 at 16px = 32.0");

    // Length values
    check(approx(resolveLineHeight("20px", 16.0f), 20.0f), "line-height: 20px = 20.0");
    check(approx(resolveLineHeight("1.5em", 16.0f), 24.0f), "line-height: 1.5em at 16px = 24.0");

    // Empty -> same as normal
    check(approx(resolveLineHeight("", 16.0f), 19.2f), "line-height: empty = normal");
}

// An auto-height item stretched to its row is laid out again at the stretched
// height; that second layout keeps the stretched width, inline margins counted once.
static void testGridStretchKeepsMarginsOnce() {
    printf("--- Grid: block-stretched item keeps its inline margins once ---\n");
    GridNode grid;
    grid.initBlock();
    grid.style_["display"] = "grid";
    grid.style_["grid-template-columns"] = "1fr 1fr";
    grid.style_["grid-template-rows"] = "100px";
    grid.style_["width"] = "300px";
    grid.style_["row-gap"] = "0";
    grid.style_["column-gap"] = "0";

    GridNode c1, c2;
    c1.initBlock();
    c1.style_["margin-left"] = "10px";
    c1.style_["margin-right"] = "20px";
    c2.initBlock(); c2.style_["height"] = "40px";
    grid.addChild(&c1);
    grid.addChild(&c2);

    GridMetrics metrics;
    layoutTree(&grid, 800.0f, metrics);

    check(approx(c1.box.contentRect.height, 100.0f), "stretched item fills its 100px row");
    check(approx(c1.box.contentRect.width, 120.0f), "stretched item is 150 - 10 - 20 = 120px wide");
    check(approx(c1.box.contentRect.x, 10.0f), "stretched item starts after its 10px left margin");
}

// ========== Margin Collapsing Through Empty Boxes ==========

static void testMarginCollapseEmptyBox() {
    printf("--- Margin: collapsing through empty boxes ---\n");

    GridNode root;
    root.initBlock();

    GridNode c1, empty, c2;
    c1.initBlock(); c1.style_["height"] = "30px";
    c1.style_["margin-bottom"] = "20px";

    // Empty box with margins that should collapse through
    empty.initBlock(); empty.style_["height"] = "0";
    empty.style_["margin-top"] = "15px";
    empty.style_["margin-bottom"] = "25px";

    c2.initBlock(); c2.style_["height"] = "40px";
    c2.style_["margin-top"] = "10px";

    root.addChild(&c1);
    root.addChild(&empty);
    root.addChild(&c2);

    GridMetrics metrics;
    layoutTree(&root, 600.0f, metrics);

    // c1 bottom margin (20) should collapse with empty's self-collapsed margin (max(15,25)=25)
    // Then that (25) collapses with c2 top margin (10) -> max(25, 10) = 25
    // So c2.y should be 30 + 25 = 55
    check(approx(c2.box.contentRect.y, 55.0f, 2.0f), "margin collapse through empty: c2 at y=55");
}

// ========== Position Sticky Tests ==========

static void testPositionSticky() {
    printf("--- Position: sticky ---\n");

    GridNode root;
    root.initBlock();

    GridNode child;
    child.initBlock();
    child.style_["height"] = "50px";
    child.style_["position"] = "sticky";
    child.style_["top"] = "10px";

    root.addChild(&child);

    GridMetrics metrics;
    layoutTree(&root, 800.0f, metrics);

    // A sticky box's offsets are its scroll-time clamp's (the host's), not
    // relative shifts: layout leaves it where the flow put it.
    check(approx(child.box.contentRect.y, 0.0f), "sticky: top:10px does not shift it in layout");
    check(approx(root.box.contentRect.height, 50.0f), "sticky: doesn't affect parent height");
}

// ========== @supports parsing test ==========

static void testSupportsRule() {
    printf("--- Parser: @supports ---\n");

    std::string css = R"(
        @supports (display: grid) {
            .grid { display: grid; }
        }
        @supports (display: nonexistent) {
            .fail { display: none; }
        }
        .normal { color: red; }
    )";

    auto sheet = parse(css);
    // The @supports rules should be included since we broadly support CSS properties
    // Plus the normal rule
    check(sheet.rules.size() >= 2, "@supports: rules included from supported condition");
}

// ========== Grid Absolute Positioning ==========

static void testGridAbsolutePositioning() {
    printf("--- Grid: absolute positioning ---\n");
    GridNode grid;
    grid.initBlock();
    grid.style_["display"] = "grid";
    grid.style_["position"] = "relative";
    grid.style_["grid-template-columns"] = "1fr 1fr";
    grid.style_["width"] = "600px";
    grid.style_["height"] = "400px";
    grid.style_["row-gap"] = "0";
    grid.style_["column-gap"] = "0";

    GridNode inflow;
    inflow.initBlock();
    inflow.style_["height"] = "50px";

    GridNode absChild;
    absChild.initBlock();
    absChild.style_["position"] = "absolute";
    absChild.style_["width"] = "80px";
    absChild.style_["height"] = "40px";
    absChild.style_["top"] = "15px";
    absChild.style_["left"] = "25px";

    grid.addChild(&inflow);
    grid.addChild(&absChild);

    GridMetrics metrics;
    layoutTree(&grid, 800.0f, metrics);

    check(approx(absChild.box.contentRect.x, 25.0f), "grid abs: x = left:25");
    check(approx(absChild.box.contentRect.y, 15.0f), "grid abs: y = top:15");
    check(approx(absChild.box.contentRect.width, 80.0f), "grid abs: width preserved");
    check(approx(absChild.box.contentRect.height, 40.0f), "grid abs: height preserved");
}

static void testGridAbsoluteStretch() {
    printf("--- Grid: absolute stretch ---\n");
    GridNode grid;
    grid.initBlock();
    grid.style_["display"] = "grid";
    grid.style_["position"] = "relative";
    grid.style_["grid-template-columns"] = "1fr";
    grid.style_["width"] = "500px";
    grid.style_["height"] = "300px";
    grid.style_["row-gap"] = "0";
    grid.style_["column-gap"] = "0";

    GridNode absChild;
    absChild.initBlock();
    absChild.style_["position"] = "absolute";
    absChild.style_["top"] = "10px";
    absChild.style_["bottom"] = "20px";
    absChild.style_["left"] = "30px";
    absChild.style_["right"] = "40px";

    grid.addChild(&absChild);

    GridMetrics metrics;
    layoutTree(&grid, 800.0f, metrics);

    // width = 500 - 30 - 40 = 430
    check(approx(absChild.box.contentRect.width, 430.0f), "grid abs stretch: width = 430");
    // height = 300 - 10 - 20 = 270
    check(approx(absChild.box.contentRect.height, 270.0f), "grid abs stretch: height = 270");
}

// ========== Grid Properties in Registry ==========

static void testGridProperties() {
    printf("--- Grid properties in registry ---\n");
    check(initialValue("grid-template-columns") == "none", "grid-template-columns initial = none");
    check(initialValue("grid-template-rows") == "none", "grid-template-rows initial = none");
    check(initialValue("grid-area") == "auto", "grid-area initial = auto");
    check(initialValue("grid-auto-flow") == "row", "grid-auto-flow initial = row");
    check(initialValue("justify-items") == "normal", "justify-items initial = normal (behaves as stretch in grid)");
}

// ========== grid-template-areas tests ==========

static void testGridTemplateAreas() {
    printf("--- Grid: template areas ---\n");
    // Classic holy-grail layout:
    //   "header header"
    //   "sidebar content"
    //   "footer footer"
    GridNode grid; grid.initBlock();
    grid.style_["display"] = "grid";
    grid.style_["grid-template-columns"] = "100px 200px";
    grid.style_["grid-template-rows"] = "50px 100px 40px";
    grid.style_["grid-template-areas"] = "\"header header\" \"sidebar content\" \"footer footer\"";
    grid.style_["width"] = "300px";
    grid.style_["gap"] = "0"; grid.style_["row-gap"] = "0"; grid.style_["column-gap"] = "0";

    GridNode header; header.initBlock(); header.style_["grid-area"] = "header";
    GridNode sidebar; sidebar.initBlock(); sidebar.style_["grid-area"] = "sidebar";
    GridNode content; content.initBlock(); content.style_["grid-area"] = "content";
    GridNode footer; footer.initBlock(); footer.style_["grid-area"] = "footer";

    grid.addChild(&header); grid.addChild(&sidebar);
    grid.addChild(&content); grid.addChild(&footer);

    GridMetrics m;
    layoutTree(&grid, 400, m);

    // Header spans both columns (width = 100 + 200 = 300)
    check(approx(header.box.contentRect.width, 300, 2), "template-areas: header spans 2 cols");
    check(approx(header.box.contentRect.y, 0, 2), "template-areas: header at top");

    // Sidebar is in col 1, row 2
    check(approx(sidebar.box.contentRect.width, 100, 2), "template-areas: sidebar width = 100");
    check(approx(sidebar.box.contentRect.y, 50, 2), "template-areas: sidebar at row 2");

    // Content is in col 2, row 2
    check(approx(content.box.contentRect.width, 200, 2), "template-areas: content width = 200");
    check(approx(content.box.contentRect.x, 100, 2), "template-areas: content at col 2");

    // Footer spans both columns, row 3
    check(approx(footer.box.contentRect.width, 300, 2), "template-areas: footer spans 2 cols");
    check(approx(footer.box.contentRect.y, 150, 2), "template-areas: footer at row 3");
}

static void testGridTemplateAreasAutoTracks() {
    printf("--- Grid: template areas with auto tracks ---\n");
    // No explicit column/row templates - should infer from areas
    GridNode grid; grid.initBlock();
    grid.style_["display"] = "grid";
    grid.style_["grid-template-areas"] = "\"a b\" \"a c\"";
    grid.style_["width"] = "200px";
    grid.style_["gap"] = "0"; grid.style_["row-gap"] = "0"; grid.style_["column-gap"] = "0";

    GridNode a; a.initBlock(); a.style_["grid-area"] = "a"; a.style_["height"] = "60px";
    GridNode b; b.initBlock(); b.style_["grid-area"] = "b"; b.style_["height"] = "30px";
    GridNode c; c.initBlock(); c.style_["grid-area"] = "c"; c.style_["height"] = "30px";

    grid.addChild(&a); grid.addChild(&b); grid.addChild(&c);

    GridMetrics m;
    layoutTree(&grid, 400, m);

    // 'a' spans 2 rows in column 1
    check(a.box.contentRect.height >= 55, "template-areas auto: 'a' spans 2 rows");
    // 'b' and 'c' should be in column 2
    check(b.box.contentRect.x > 10, "template-areas auto: 'b' in col 2");
    check(approx(b.box.contentRect.x, c.box.contentRect.x, 2), "template-areas auto: b and c same col");
}

// ========== grid span and auto-flow tests ==========

static void testGridSpanN() {
    printf("--- Grid: span N syntax ---\n");
    GridNode grid; grid.initBlock();
    grid.style_["display"] = "grid";
    grid.style_["grid-template-columns"] = "100px 100px 100px";
    grid.style_["grid-template-rows"] = "50px 50px";
    grid.style_["width"] = "300px";
    grid.style_["gap"] = "0"; grid.style_["row-gap"] = "0"; grid.style_["column-gap"] = "0";

    // Item spanning 2 columns via grid-column: 1 / span 2
    GridNode a; a.initBlock();
    a.style_["grid-column-start"] = "1";
    a.style_["grid-column-end"] = "span 2";
    a.style_["grid-row-start"] = "1";

    // Regular item in col 3
    GridNode b; b.initBlock();
    a.style_["grid-row-end"] = "auto";

    grid.addChild(&a); grid.addChild(&b);

    GridMetrics m;
    layoutTree(&grid, 400, m);

    // 'a' should span 2 columns = 200px wide
    check(approx(a.box.contentRect.width, 200, 2), "grid span 2: item spans 2 columns");
    // 'b' should auto-place into remaining cell
    check(approx(b.box.contentRect.width, 100, 2), "grid span 2: next item is single col");
}

static void testGridSpanNRowSpan() {
    printf("--- Grid: span N on rows ---\n");
    GridNode grid; grid.initBlock();
    grid.style_["display"] = "grid";
    grid.style_["grid-template-columns"] = "100px 100px";
    grid.style_["grid-template-rows"] = "40px 40px 40px";
    grid.style_["width"] = "200px";
    grid.style_["gap"] = "0"; grid.style_["row-gap"] = "0"; grid.style_["column-gap"] = "0";

    // Item spanning 3 rows
    GridNode a; a.initBlock();
    a.style_["grid-row-start"] = "1";
    a.style_["grid-row-end"] = "span 3";
    a.style_["grid-column-start"] = "1";

    GridNode b; b.initBlock();
    GridNode c; c.initBlock();
    GridNode d; d.initBlock();

    grid.addChild(&a); grid.addChild(&b); grid.addChild(&c); grid.addChild(&d);

    GridMetrics m;
    layoutTree(&grid, 400, m);

    // 'a' should span 3 rows = 120px tall
    check(approx(a.box.contentRect.height, 120, 2), "grid row span 3: item spans 3 rows");
}

static void testGridRowsOnlySingleColumn() {
    printf("--- Grid: grid-template-rows with no columns ---\n");
    // The bug this guards: with no grid-template-columns the implicit column
    // count was set to the ITEM COUNT, so a container declaring only
    // grid-template-rows laid its children out side by side across one row
    // instead of stacking them down a single full-width column.
    GridNode grid; grid.initBlock();
    grid.style_["display"] = "grid";
    grid.style_["grid-template-rows"] = "30px 30px";
    grid.style_["width"] = "200px";
    grid.style_["gap"] = "0"; grid.style_["row-gap"] = "0"; grid.style_["column-gap"] = "0";

    GridNode a; a.initBlock();
    GridNode b; b.initBlock();
    grid.addChild(&a); grid.addChild(&b);

    GridMetrics m;
    layoutTree(&grid, 400, m);

    check(approx(a.box.contentRect.x, 0, 2), "rows-only: a at column start");
    check(approx(b.box.contentRect.x, 0, 2), "rows-only: b in the same column as a");
    check(approx(a.box.contentRect.width, 200, 2), "rows-only: a spans the full width");
    check(approx(b.box.contentRect.width, 200, 2), "rows-only: b spans the full width");
    check(approx(a.box.contentRect.y, 0, 2), "rows-only: a in row 1");
    check(approx(b.box.contentRect.y, 30, 2), "rows-only: b in row 2");
}

static void testGridNoTemplateSingleColumn() {
    printf("--- Grid: bare display:grid stacks in one column ---\n");
    GridNode grid; grid.initBlock();
    grid.style_["display"] = "grid";
    grid.style_["width"] = "180px";
    grid.style_["gap"] = "0"; grid.style_["row-gap"] = "0"; grid.style_["column-gap"] = "0";

    GridNode a; a.initBlock(); a.style_["height"] = "20px";
    GridNode b; b.initBlock(); b.style_["height"] = "20px";
    GridNode c; c.initBlock(); c.style_["height"] = "20px";
    grid.addChild(&a); grid.addChild(&b); grid.addChild(&c);

    GridMetrics m;
    layoutTree(&grid, 400, m);

    check(approx(a.box.contentRect.width, 180, 2), "no-template: a full width");
    check(approx(c.box.contentRect.width, 180, 2), "no-template: c full width");
    check(approx(b.box.contentRect.y, 20, 2), "no-template: b below a");
    check(approx(c.box.contentRect.y, 40, 2), "no-template: c below b");
}

static void testGridRowsOnlyExplicitColumnExtends() {
    printf("--- Grid: explicit column placement widens the implicit grid ---\n");
    // An item that names a further column still gets one: the implicit column
    // count floors at 1 but grows to cover explicit placements.
    GridNode grid; grid.initBlock();
    grid.style_["display"] = "grid";
    grid.style_["grid-template-rows"] = "30px";
    grid.style_["width"] = "200px";
    grid.style_["gap"] = "0"; grid.style_["row-gap"] = "0"; grid.style_["column-gap"] = "0";

    GridNode a; a.initBlock();
    GridNode b; b.initBlock(); b.style_["grid-column-start"] = "2";
    grid.addChild(&a); grid.addChild(&b);

    GridMetrics m;
    layoutTree(&grid, 400, m);

    check(b.box.contentRect.x > a.box.contentRect.x,
          "rows-only + explicit col: b sits right of a");
}

static void testGridAutoFlowColumn() {
    printf("--- Grid: auto-flow column ---\n");
    GridNode grid; grid.initBlock();
    grid.style_["display"] = "grid";
    grid.style_["grid-template-columns"] = "100px 100px";
    grid.style_["grid-template-rows"] = "50px 50px";
    grid.style_["grid-auto-flow"] = "column";
    grid.style_["width"] = "200px";
    grid.style_["gap"] = "0"; grid.style_["row-gap"] = "0"; grid.style_["column-gap"] = "0";

    GridNode a; a.initBlock(); // should go to (0,0)
    GridNode b; b.initBlock(); // column flow: should go to (1,0) - same column, next row
    GridNode c; c.initBlock(); // should go to (0,1) - next column
    GridNode d; d.initBlock(); // should go to (1,1)

    grid.addChild(&a); grid.addChild(&b); grid.addChild(&c); grid.addChild(&d);

    GridMetrics m;
    layoutTree(&grid, 400, m);

    // With column flow: a(0,0), b(1,0), c(0,1), d(1,1)
    // 'a' and 'b' should be in column 0 (x ≈ 0)
    check(approx(a.box.contentRect.x, b.box.contentRect.x, 2), "auto-flow column: a,b same col");
    // 'b' should be below 'a'
    check(b.box.contentRect.y > a.box.contentRect.y, "auto-flow column: b below a");
    // 'c' should be in column 1 (x ≈ 100)
    check(approx(c.box.contentRect.x, 100, 2), "auto-flow column: c in col 2");
    // 'c' should be at top of column 1
    check(approx(c.box.contentRect.y, 0, 2), "auto-flow column: c at top of col 2");
}

static void testGridPercentageHeightAndMinmaxIntrinsic() {
    printf("--- Grid: percentage height & minmax() intrinsic keywords ---\n");
    GridMetrics metrics;

    // 1. Indefinite parent height (availableHeight == 0): height: 100% resolves to auto
    {
        GridNode grid;
        grid.initBlock();
        grid.style_["display"] = "grid";
        grid.style_["grid-template-columns"] = "100px";
        grid.style_["width"] = "200px";
        grid.style_["height"] = "100%";
        grid.style_["row-gap"] = "0";
        grid.style_["column-gap"] = "0";

        GridNode c1;
        c1.initBlock();
        c1.style_["height"] = "60px";
        grid.addChild(&c1);

        layoutTree(&grid, 400.0f, metrics);
        check(approx(grid.box.contentRect.height, 60.0f),
              "grid height: 100% against indefinite parent falls back to natural height (60px)");
    }

    // 2. Definite parent height (400px block parent): height: 50% resolves to 200px
    {
        GridNode parent;
        parent.initBlock();
        parent.style_["width"] = "400px";
        parent.style_["height"] = "400px";

        GridNode grid;
        grid.initBlock();
        grid.style_["display"] = "grid";
        grid.style_["grid-template-columns"] = "100px";
        grid.style_["grid-template-rows"] = "1fr";
        grid.style_["width"] = "200px";
        grid.style_["height"] = "50%";
        grid.style_["row-gap"] = "0";
        grid.style_["column-gap"] = "0";

        GridNode c1;
        c1.initBlock();
        grid.addChild(&c1);
        parent.addChild(&grid);

        layoutTree(&parent, 400.0f, metrics);
        check(approx(grid.box.contentRect.height, 200.0f),
              "grid height: 50% against definite 400px parent resolves to 200px");
        check(approx(c1.box.contentRect.height, 200.0f),
              "grid 1fr row stretches to resolved 200px percentage height");
    }

    // 3. minmax(50px, max-content) and minmax(max-content, 1fr)
    {
        GridNode grid;
        grid.initBlock();
        grid.style_["display"] = "grid";
        grid.style_["grid-template-columns"] = "minmax(50px, max-content) 1fr";
        grid.style_["width"] = "300px";
        grid.style_["row-gap"] = "0";
        grid.style_["column-gap"] = "0";

        GridNode c1, t1, c2;
        c1.initBlock();
        t1.isText = true;
        t1.text = "hello world"; // 11 chars * 16 * 0.6 = 105.6px max-content
        c1.addChild(&t1);
        c2.initBlock();
        c2.style_["height"] = "20px";
        grid.addChild(&c1);
        grid.addChild(&c2);

        layoutTree(&grid, 300.0f, metrics);
        float expectedMax = 11.0f * 16.0f * 0.6f; // 105.6
        check(approx(c1.box.contentRect.width, expectedMax, 2.0f),
              "minmax(50px, max-content) column grows to item max-content width");
        check(approx(c2.box.contentRect.width, 300.0f - expectedMax, 2.0f),
              "1fr column receives remainder after minmax(50px, max-content)");
    }

    // 4. inline-grid shrink-to-fit with fixed minmax(50px, 120px) uses maxValue=120
    {
        GridNode grid;
        grid.initBlock();
        grid.style_["display"] = "inline-grid";
        grid.style_["grid-template-columns"] = "minmax(50px, 120px)";
        grid.style_["row-gap"] = "0";
        grid.style_["column-gap"] = "0";

        GridNode c1;
        c1.initBlock();
        c1.style_["width"] = "200px";
        c1.style_["height"] = "20px";
        grid.addChild(&c1);

        layoutTree(&grid, 500.0f, metrics);
        check(approx(grid.box.contentRect.width, 120.0f, 2.0f),
              "inline-grid minmax(50px, 120px) max-content width is capped at 120px");
    }
}

// A 300x100 grid of one column holding `item`.
static void layoutOneItem(GridNode& grid, GridNode& item, GridMetrics& metrics) {
    grid.initBlock();
    grid.style_["display"] = "grid";
    grid.style_["grid-template-columns"] = "300px";
    grid.style_["width"] = "300px";
    grid.style_["height"] = "100px";
    grid.addChild(&item);
    layoutTree(&grid, 500.0f, metrics);
}

static void giveText(GridNode& item, GridNode& text, const char* words) {
    text.isText = true;
    text.tag = "";
    text.text = words;
    item.addChild(&text);
}

static void testGridItemsFitWhenNotStretched() {
    printf("--- Grid: an item that is not stretched fits its contents ---\n");
    GridMetrics metrics;
    float wordW = 0.0f;
    {
        GridNode grid, item, text;
        item.initBlock();
        giveText(item, text, "short");
        item.style_["justify-self"] = "start";
        layoutOneItem(grid, item, metrics);
        wordW = item.box.contentRect.width;
        check(wordW > 1.0f && wordW < 200.0f, "justify-self: start takes the text's width");
        check(approx(item.box.contentRect.x, 0.0f), "and sits at the start");
    }
    {
        GridNode grid, item, text;
        item.initBlock();
        giveText(item, text, "short");
        grid.style_["justify-items"] = "center";
        grid.style_["align-items"] = "center";
        layoutOneItem(grid, item, metrics);
        const auto& r = item.box.contentRect;
        check(approx(r.width, wordW) && approx(r.x, (300.0f - wordW) / 2), "place-items: center centres it across");
        check(r.height < 60.0f && approx(r.y, (100.0f - r.height) / 2), "and down");
    }
    {
        GridNode grid, item, text;
        item.initBlock();
        giveText(item, text, "short");
        item.style_["margin-left"] = "auto";
        layoutOneItem(grid, item, metrics);
        check(approx(item.box.contentRect.width, wordW) && approx(item.box.contentRect.x, 300.0f - wordW),
              "margin-left: auto fits it and sends it to the end");
    }
    {
        GridNode grid, item;
        item.initBlock();
        item.style_["width"] = "60px";
        item.style_["height"] = "20px";
        for (const char* side : {"margin-left", "margin-right", "margin-top", "margin-bottom"}) item.style_[side] = "auto";
        layoutOneItem(grid, item, metrics);
        check(approx(item.box.contentRect.x, 120.0f) && approx(item.box.contentRect.y, 40.0f),
              "margin: auto centres a sized item both ways");
    }
    {
        GridNode grid, item, text;
        item.initBlock();
        giveText(item, text, "many words that wrap and wrap and wrap and go on wrapping for some while yet");
        item.style_["max-width"] = "50%";
        item.style_["justify-self"] = "center";
        layoutOneItem(grid, item, metrics);
        check(approx(item.box.contentRect.width, 150.0f) && approx(item.box.contentRect.x, 75.0f),
              "a percentage max-width is of the area, not of the fitted width");
    }
    {
        GridNode grid, item;
        item.initBlock();
        item.style_["max-width"] = "40px";
        item.style_["max-height"] = "30px";
        layoutOneItem(grid, item, metrics);
        check(approx(item.box.contentRect.width, 40.0f) && approx(item.box.contentRect.height, 30.0f),
              "a stretched item keeps to its max-width and max-height");
    }
}

static void testGridBareText() {
    printf("--- Grid: a text node is an item of its own ---\n");
    GridMetrics metrics;
    GridNode grid, text;
    text.isText = true;
    text.tag = "";
    text.text = "hi";
    grid.style_["justify-items"] = "center";
    grid.style_["align-items"] = "center";
    layoutOneItem(grid, text, metrics);
    const auto& r = text.box.contentRect;
    check(r.width > 1.0f && r.height > 1.0f, "it has a size");
    check(approx(r.x, (300.0f - r.width) / 2) && approx(r.y, (100.0f - r.height) / 2), "and is centred");
}

static void testGridRowHeightAtColumnWidth() {
    printf("--- Grid: a row is as tall as its items at their own columns' widths ---\n");
    GridMetrics metrics;
    GridNode grid, wide, narrow, words;
    grid.initBlock();
    grid.style_["display"] = "grid";
    grid.style_["grid-template-columns"] = "360px 40px";
    grid.style_["width"] = "400px";
    wide.initBlock();
    narrow.initBlock();
    // Fits in 360, not in the even share of 200.
    giveText(wide, words, "thirty letters or so, one line");
    grid.addChild(&wide);
    grid.addChild(&narrow);
    layoutTree(&grid, 500.0f, metrics);
    GridNode alone, sameWords;
    alone.initBlock();
    giveText(alone, sameWords, "thirty letters or so, one line");
    layoutTree(&alone, 360.0f, metrics);
    check(approx(grid.box.contentRect.height, alone.box.contentRect.height), "one line of text makes a row of one line");
}

// ========== Entry point ==========

void testGridLayout() {
    printf("=== Grid, Color, Attribute, LineHeight, MarginCollapse, Sticky, @supports Tests ===\n");
    testGridFixedColumns();
    testGridFrUnits();
    testGridFrMinContentFloor();
    testGridMultiRow();
    testGridWithGap();
    testGridRepeat();
    testGridStretchKeepsMarginsOnce();
    testColorNamed();
    testColorHex();
    testColorRgb();
    testColorHsl();
    testAttrCaseInsensitive();
    testLineHeightResolution();
    testMarginCollapseEmptyBox();
    testPositionSticky();
    testSupportsRule();
    testGridProperties();

    // Absolute positioning in grid
    testGridAbsolutePositioning();
    testGridAbsoluteStretch();

    // grid-template-areas
    testGridTemplateAreas();
    testGridTemplateAreasAutoTracks();

    // span N and auto-flow
    testGridSpanN();
    testGridSpanNRowSpan();
    testGridAutoFlowColumn();
    testGridRowsOnlySingleColumn();
    testGridNoTemplateSingleColumn();
    testGridRowsOnlyExplicitColumnExtends();
    testGridPercentageHeightAndMinmaxIntrinsic();
    testGridItemsFitWhenNotStretched();
    testGridBareText();
    testGridRowHeightAtColumnWidth();
}
