// Regression tests for Chromium layout/CSS parity bugs found by broparity.

#include "test_parity_fixes.h"
#include "test_helpers.h"
#include "css/cascade.h"
#include "css/parser.h"
#include "css/properties.h"
#include "layout/box.h"
#include "layout/formatting_context.h"
#include <cmath>
#include <string>
#include <vector>

using namespace htmlayout::layout;
using namespace htmlayout::css;

namespace {

struct PNode : public LayoutNode {
    std::string tag = "div";
    bool isText = false;
    std::string text;
    PNode* parentNode = nullptr;
    std::vector<LayoutNode*> childNodes;
    ComputedStyle style_;

    std::string_view tagName() const override { return tag; }
    bool isTextNode() const override { return isText; }
    std::string_view textContent() const override { return text; }
    LayoutNode* parent() const override { return parentNode; }
    std::span<LayoutNode* const> children() const override { return childNodes; }
    const ComputedStyle& computedStyle() const override { return style_; }
    void addChild(PNode* c) { c->parentNode = this; childNodes.push_back(c); }

    PNode& init(const char* display = "block", const char* t = "div") {
        tag = t;
        style_["display"] = display;
        style_["position"] = "static";
        style_["width"] = "auto";
        style_["height"] = "auto";
        style_["min-width"] = "auto";
        style_["min-height"] = "auto";
        style_["max-width"] = "none";
        style_["max-height"] = "none";
        for (auto* p : {"margin", "padding"})
            for (auto* s : {"top", "right", "bottom", "left"})
                style_[std::string(p) + "-" + s] = "0";
        for (auto* s : {"top", "right", "bottom", "left"}) {
            style_[std::string("border-") + s + "-width"] = "0";
            style_[std::string("border-") + s + "-style"] = "none";
        }
        style_["box-sizing"] = "content-box";
        style_["font-size"] = "16px";
        style_["font-family"] = "Arial";
        style_["font-weight"] = "normal";
        style_["line-height"] = "normal";
        style_["overflow"] = "visible";
        style_["white-space"] = "normal";
        style_["text-align"] = "left";
        style_["vertical-align"] = "baseline";
        style_["direction"] = "ltr";
        return *this;
    }
    PNode& span() { return init("inline", "span"); }
    PNode& textNode(const char* t) { isText = true; text = t; return *this; }
};

// Realistic Blink-like font metrics where lineHeight includes a non-zero line
// gap while naturalHeight is round(ascent) + round(descent) without line gap.
struct LineGapMetrics : public TextMetrics {
    float measureWidth(std::string_view t, std::string_view, float fontSize,
                       std::string_view) override {
        return static_cast<float>(t.size()) * (fontSize * 0.5f);
    }
    float ascent(std::string_view fam, float fontSize, std::string_view) override {
        if (fam == "Bungee") {
            if (std::abs(fontSize - 32.0f) < 0.5f) return 28.0f;
            return 14.0f; // 16px Bungee
        }
        if (std::abs(fontSize - 40.0f) < 0.5f) return 36.0f;
        if (std::abs(fontSize - 32.0f) < 0.5f) return 29.0f;
        if (std::abs(fontSize - 12.0f) < 0.5f) return 11.0f;
        return 14.0f; // 16px Arial
    }
    float naturalHeight(std::string_view fam, float fontSize, std::string_view) override {
        if (fam == "Bungee") {
            if (std::abs(fontSize - 32.0f) < 0.5f) return 32.0f; // asc 28 + desc 4
            return 16.0f; // asc 14 + desc 2
        }
        if (std::abs(fontSize - 40.0f) < 0.5f) return 44.0f; // asc 36 + desc 8
        if (std::abs(fontSize - 32.0f) < 0.5f) return 36.0f; // asc 29 + desc 7
        if (std::abs(fontSize - 12.0f) < 0.5f) return 14.0f; // asc 11 + desc 3
        return 17.0f; // 16px Arial: asc 14 + desc 3
    }
    float lineHeight(std::string_view fam, float fontSize, std::string_view) override {
        if (fam == "Bungee") {
            if (std::abs(fontSize - 32.0f) < 0.5f) return 38.0f; // +6 lineGap
            return 19.0f; // +3 lineGap
        }
        if (std::abs(fontSize - 40.0f) < 0.5f) return 45.0f; // +1 lineGap
        if (std::abs(fontSize - 32.0f) < 0.5f) return 37.0f; // +1 lineGap
        if (std::abs(fontSize - 12.0f) < 0.5f) return 14.0f; // +0 lineGap
        return 18.0f; // 16px Arial: +1 lineGap
    }
    float xHeight(std::string_view, float fontSize, std::string_view) override {
        return fontSize * 0.5f;
    }
};

bool near(float a, float b, float tol = 0.05f) { return std::abs(a - b) <= tol; }

// Matches broparity fonts/metrics-baseline: half-leading is computed against
// naturalHeight (ascent + descent), not lineHeight (which includes lineGap),
// and inline span boxes carry naturalHeight.
static void testStrutHalfLeadingAndInlineHeight() {
    printf("--- parity: strut half-leading & inline box naturalHeight ---\n");
    LineGapMetrics m;

    // Row 2: line-height 80px, 40px inline-block strut + 32px Arial span.
    // Chromium: row height = 86, strut y = 11 (baseline 51), span y = 22, span h = 36.
    {
        PNode row; row.init();
        row.style_["width"] = "400px";
        row.style_["line-height"] = "80px";
        PNode strut; strut.init("inline-block", "span");
        strut.style_["width"] = "12px"; strut.style_["height"] = "40px";
        PNode sp; sp.span(); sp.style_["font-size"] = "32px"; sp.style_["line-height"] = "80px";
        PNode tx; tx.textNode("Hxg");
        sp.addChild(&tx);
        row.addChild(&strut);
        row.addChild(&sp);
        layoutTree(&row, {800, 600}, m);

        check(near(row.box.contentRect.height, 86.0f), "32px Arial row height = 86");
        check(near(strut.box.contentRect.y, 11.0f), "32px Arial strut y = 11");
        check(near(sp.box.contentRect.y, 22.0f), "32px Arial span y = 22");
        check(near(sp.box.contentRect.height, 36.0f), "32px Arial span height = 36");
    }

    // Row 5: line-height 80px, 40px inline-block strut + 32px Bungee span (lineGap=6).
    // Chromium: row height = 87, strut y = 12 (baseline 52), span y = 24, span h = 32.
    {
        PNode row; row.init();
        row.style_["width"] = "400px";
        row.style_["line-height"] = "80px";
        PNode strut; strut.init("inline-block", "span");
        strut.style_["width"] = "12px"; strut.style_["height"] = "40px";
        PNode sp; sp.span();
        sp.style_["font-family"] = "Bungee";
        sp.style_["font-size"] = "32px";
        sp.style_["line-height"] = "80px";
        PNode tx; tx.textNode("HXG");
        sp.addChild(&tx);
        row.addChild(&strut);
        row.addChild(&sp);
        layoutTree(&row, {800, 600}, m);

        check(near(row.box.contentRect.height, 87.0f), "32px Bungee row height = 87");
        check(near(strut.box.contentRect.y, 12.0f), "32px Bungee strut y = 12");
        check(near(sp.box.contentRect.y, 24.0f), "32px Bungee span y = 24");
        check(near(sp.box.contentRect.height, 32.0f), "32px Bungee span height = 32");
    }

    // line-height: normal with 32px Bungee (naturalHeight=32, lineHeight=38, asc=28):
    // lineGap=6 distributes floor(6/2)=3 above, so text run sits at y=3 inside 38px block.
    {
        PNode block; block.init();
        block.style_["width"] = "400px";
        block.style_["font-family"] = "Bungee";
        block.style_["font-size"] = "32px";
        block.style_["line-height"] = "normal";
        PNode tx; tx.textNode("HELLO");
        block.addChild(&tx);
        layoutTree(&block, {800, 600}, m);

        check(near(block.box.contentRect.height, 38.0f), "Bungee normal block height = 38");
        check(!tx.box.textRuns.empty() && near(tx.box.textRuns[0].y, 3.0f),
              "Bungee normal text run y = 3 (half of 6px lineGap)");
    }

    // <br> reports naturalHeight (17), not lineHeight (18).
    {
        PNode p; p.init("block", "p");
        p.style_["width"] = "300px";
        p.style_["line-height"] = "24px";
        PNode t1; t1.textNode("Line 1");
        PNode br; br.init("inline", "br");
        PNode t2; t2.textNode("Line 2");
        p.addChild(&t1); p.addChild(&br); p.addChild(&t2);
        layoutTree(&p, {800, 600}, m);
        check(near(br.box.contentRect.height, 17.0f), "<br> height = naturalHeight (17)");
    }

    // Inline-block with 32px Bungee (naturalHeight=32, lineHeight=38, asc=28)
    // containing a <span> child: inline-block baselineOffset uses naturalHeight
    // (28 + floor((38-32)/2) = 31) and span height is 32, not 38.
    {
        PNode ib; ib.init("inline-block", "div");
        ib.style_["font-family"] = "Bungee";
        ib.style_["font-size"] = "32px";
        ib.style_["line-height"] = "normal";
        PNode sp; sp.span();
        sp.style_["font-family"] = "Bungee";
        sp.style_["font-size"] = "32px";
        sp.style_["line-height"] = "normal";
        PNode tx; tx.textNode("AB");
        sp.addChild(&tx);
        ib.addChild(&sp);
        layoutTree(&ib, {800, 600}, m);

        check(near(sp.box.contentRect.height, 32.0f), "inline-block child span height = naturalHeight (32)");
        check(near(sp.box.contentRect.y, 3.0f), "inline-block child span y = 3 (half of 6px lineGap)");
        check(near(ib.box.baselineOffset, 31.0f), "inline-block baselineOffset = 28 + 3 = 31");
    }
}

// Matches broparity typography/vertical-align-inline:
// vertical-align: text-bottom uses parent's natural descent (3, not 4),
// placing #va-tbot 1px higher than when lineGap leaked into strut.descent.
static void testVerticalAlignTextBottom() {
    printf("--- parity: vertical-align text-bottom with lineGap ---\n");
    LineGapMetrics m;

    PNode line; line.init();
    line.style_["width"] = "740px";
    line.style_["font-size"] = "16px";
    line.style_["line-height"] = "20px";

    PNode t0; t0.textNode("base ");
    PNode vaSup; vaSup.span(); vaSup.style_["vertical-align"] = "super"; vaSup.style_["line-height"] = "20px";
    PNode ts; ts.textNode("super"); vaSup.addChild(&ts);
    PNode t1; t1.textNode(" ");
    PNode vaTbot; vaTbot.span(); vaTbot.style_["vertical-align"] = "text-bottom"; vaTbot.style_["line-height"] = "20px";
    PNode tb; tb.textNode("tbot"); vaTbot.addChild(&tb);

    line.addChild(&t0); line.addChild(&vaSup); line.addChild(&t1); line.addChild(&vaTbot);
    layoutTree(&line, {800, 600}, m);

    // sup shift = 16/3 + 1 = 6.3333; line baseline = 15 + 6.3333 = 21.3333.
    // text-bottom shift = self.below(5) - parent.descent(3) = +2.
    // vaTbot y = 21.3333 - 2 - 14 = 5.3333 (in line coords); height = 17.
    check(near(vaTbot.box.contentRect.y, 5.333f, 0.05f), "text-bottom span y = 5.33");
    check(near(vaTbot.box.contentRect.height, 17.0f), "text-bottom span height = 17");
    check(near(vaSup.box.contentRect.height, 17.0f), "super span height = 17");
}

// Matches broparity tables/td-padding-percent:
// In border-collapse: collapse, cell percentage padding resolves against the
// table's grid/inner width (tableContentWidth - collapseInset.left - right),
// not the outer border-box width.
static void testCollapsedTableCellPercentPadding() {
    printf("--- parity: border-collapse cell percentage padding basis ---\n");
    LineGapMetrics m;

    auto runTable = [&](bool collapse) {
        PNode table; table.init("table", "table");
        table.style_["width"] = "600px";
        table.style_["box-sizing"] = "border-box";
        table.style_["border-collapse"] = collapse ? "collapse" : "separate";
        table.style_["border-spacing"] = "0px";
        for (auto* s : {"top", "right", "bottom", "left"}) {
            table.style_[std::string("border-") + s + "-width"] = "2px";
            table.style_[std::string("border-") + s + "-style"] = "solid";
        }
        PNode tbody; tbody.init("table-row-group", "tbody");
        PNode tr; tr.init("table-row", "tr");
        PNode td; td.init("table-cell", "td");
        td.style_["padding-top"] = "4%";
        td.style_["padding-bottom"] = "4%";
        td.style_["padding-left"] = "6%";
        td.style_["padding-right"] = "6%";
        for (auto* s : {"top", "right", "bottom", "left"}) {
            td.style_[std::string("border-") + s + "-width"] = "1px";
            td.style_[std::string("border-") + s + "-style"] = "solid";
        }
        PNode box; box.init("inline-block", "span");
        box.style_["width"] = "16px";
        box.style_["height"] = "14px";
        td.addChild(&box);
        tr.addChild(&td);
        tbody.addChild(&tr);
        table.addChild(&tbody);

        layoutTree(&table, {800, 600}, m);
        return td.box.padding;
    };

    // Outer collapse inset = 1px left + 1px right => inner grid width = 598px.
    // 4% of 598 = 23.92px, 6% of 598 = 35.88px.
    Edges cp = runTable(/*collapse=*/true);
    check(near(cp.top, 23.92f, 0.02f), "collapsed td padding-top = 4% of 598 (23.92)");
    check(near(cp.left, 35.88f, 0.02f), "collapsed td padding-left = 6% of 598 (35.88)");

    // Separate-border table still resolves cell % padding against tableContentWidth
    // (600 - 2*2px borders = 596px with border-box).
    Edges sp = runTable(/*collapse=*/false);
    check(near(sp.top, 596.0f * 0.04f, 0.02f), "separate td padding-top = 4% of 596");
    check(near(sp.left, 596.0f * 0.06f, 0.02f), "separate td padding-left = 6% of 596");
}

// CSS Text Decoration 4 shorthand and longhands.
static void testTextDecorationShorthand() {
    printf("--- parity: text-decoration shorthand & longhands ---\n");

    check(initialValue("text-decoration-line") == "none", "initial text-decoration-line");
    check(initialValue("text-decoration-style") == "solid", "initial text-decoration-style");
    check(initialValue("text-decoration-color") == "currentcolor", "initial text-decoration-color");
    check(initialValue("text-decoration-thickness") == "auto", "initial text-decoration-thickness");

    auto findProp = [](const std::vector<ExpandedDecl>& decls, const char* name) -> std::string {
        for (const auto& d : decls)
            if (d.property == name) return d.value;
        return {};
    };

    auto d1 = expandShorthand("text-decoration", "underline 3px");
    check(findProp(d1, "text-decoration") == "underline 3px", "td shorthand preserved");
    check(findProp(d1, "text-decoration-line") == "underline", "td line = underline");
    check(findProp(d1, "text-decoration-style") == "solid", "td style = solid");
    check(findProp(d1, "text-decoration-color") == "currentcolor", "td color = currentcolor");
    check(findProp(d1, "text-decoration-thickness") == "3px", "td thickness = 3px");

    auto d2 = expandShorthand("text-decoration", "underline overline wavy #c02040 2px");
    check(findProp(d2, "text-decoration-line") == "underline overline", "td multi-line");
    check(findProp(d2, "text-decoration-style") == "wavy", "td style = wavy");
    check(findProp(d2, "text-decoration-color") == "#c02040", "td color = #c02040");
    check(findProp(d2, "text-decoration-thickness") == "2px", "td thickness = 2px");

    auto d3 = expandShorthand("text-decoration", "none");
    check(findProp(d3, "text-decoration-line") == "none", "td none -> line=none");
    check(findProp(d3, "text-decoration-thickness") == "auto", "td none -> thickness=auto");

    auto d4 = expandShorthand("text-decoration", "inherit");
    check(findProp(d4, "text-decoration-line") == "inherit", "td inherit -> line=inherit");
    check(findProp(d4, "text-decoration-thickness") == "inherit", "td inherit -> thickness=inherit");
}

} // namespace

void testParityFixes() {
    testStrutHalfLeadingAndInlineHeight();
    testVerticalAlignTextBottom();
    testCollapsedTableCellPercentPadding();
    testTextDecorationShorthand();
}
