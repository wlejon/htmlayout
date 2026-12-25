#pragma once

#include "layout/box.h"
#include "layout/formatting_context.h"

#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace htmlayout_oracle {

using namespace htmlayout::css;
using namespace htmlayout::layout;

struct OracleNode : public LayoutNode {
    std::string id;
    std::string tag = "div";
    bool isText = false;
    std::string text;
    OracleNode* parentNode = nullptr;
    std::vector<std::unique_ptr<OracleNode>> ownedChildren;
    std::vector<LayoutNode*> childPtrs;
    ComputedStyle style;

    std::string_view tagName() const override { return tag; }
    bool isTextNode() const override { return isText; }
    std::string_view textContent() const override { return text; }
    LayoutNode* parent() const override { return parentNode; }
    std::span<LayoutNode* const> children() const override { return childPtrs; }
    const ComputedStyle& computedStyle() const override { return style; }

    OracleNode* addChild(std::unique_ptr<OracleNode> c) {
        c->parentNode = this;
        OracleNode* raw = c.get();
        ownedChildren.push_back(std::move(c));
        childPtrs.push_back(raw);
        return raw;
    }

    bool removeChildAt(size_t idx) {
        if (idx >= ownedChildren.size()) return false;
        ownedChildren.erase(ownedChildren.begin() + static_cast<ptrdiff_t>(idx));
        childPtrs.erase(childPtrs.begin() + static_cast<ptrdiff_t>(idx));
        return true;
    }

    std::unique_ptr<OracleNode> cloneFresh() const {
        auto c = std::make_unique<OracleNode>();
        c->id = id;
        c->tag = tag;
        c->isText = isText;
        c->text = text;
        c->style = style;
        // Leave `c->box` fresh (dirty = true, zeroed rects) for from-scratch layout.
        for (const auto& ch : ownedChildren) {
            c->addChild(ch->cloneFresh());
        }
        return c;
    }
};

struct DeterministicMetrics : public TextMetrics {
    float measureWidth(std::string_view text, std::string_view, float fontSize,
                       std::string_view) override {
        return static_cast<float>(text.size()) * fontSize * 0.55f;
    }
    float lineHeight(std::string_view, float fontSize, std::string_view) override {
        return fontSize * 1.25f;
    }
};

inline std::unique_ptr<OracleNode> makeElem(std::string id, std::string tag, std::string display) {
    auto n = std::make_unique<OracleNode>();
    n->id = std::move(id);
    n->tag = std::move(tag);
    n->style["display"] = std::move(display);
    n->style["position"] = "static";
    n->style["width"] = "auto";
    n->style["height"] = "auto";
    n->style["min-width"] = "0";
    n->style["min-height"] = "0";
    n->style["max-width"] = "none";
    n->style["max-height"] = "none";
    n->style["margin-top"] = "0";
    n->style["margin-right"] = "0";
    n->style["margin-bottom"] = "0";
    n->style["margin-left"] = "0";
    n->style["padding-top"] = "0";
    n->style["padding-right"] = "0";
    n->style["padding-bottom"] = "0";
    n->style["padding-left"] = "0";
    n->style["border-top-width"] = "0";
    n->style["border-right-width"] = "0";
    n->style["border-bottom-width"] = "0";
    n->style["border-left-width"] = "0";
    n->style["border-top-style"] = "none";
    n->style["border-right-style"] = "none";
    n->style["border-bottom-style"] = "none";
    n->style["border-left-style"] = "none";
    n->style["box-sizing"] = "content-box";
    n->style["font-size"] = "16px";
    n->style["overflow"] = "visible";
    return n;
}

inline std::unique_ptr<OracleNode> makeTextNode(std::string id, std::string text) {
    auto n = std::make_unique<OracleNode>();
    n->id = std::move(id);
    n->isText = true;
    n->text = std::move(text);
    n->style["font-size"] = "16px";
    return n;
}

inline std::unique_ptr<OracleNode> buildBlockInlineTree() {
    auto root = makeElem("root", "div", "block");
    root->style["width"] = "600px";
    root->style["padding-left"] = "10px";
    root->style["padding-top"] = "8px";

    auto b1 = makeElem("b1", "div", "block");
    b1->style["margin-bottom"] = "20px";
    b1->style["padding-top"] = "4px";
    auto b1a = makeElem("b1a", "div", "block");
    b1a->style["width"] = "200px";
    b1a->style["height"] = "30px";
    b1a->addChild(makeTextNode("t1", "alpha beta gamma"));
    b1->addChild(std::move(b1a));

    auto b2 = makeElem("b2", "div", "block");
    b2->style["margin-top"] = "12px";
    b2->style["padding-left"] = "6px";
    auto span = makeElem("sp1", "span", "inline");
    span->addChild(makeTextNode("t2", "inline text wrapping check"));
    b2->addChild(std::move(span));

    auto b3 = makeElem("b3", "div", "block");
    b3->style["width"] = "50%";
    b3->style["height"] = "40px";
    b3->style["border-left-width"] = "3px";
    b3->style["border-left-style"] = "solid";

    root->addChild(std::move(b1));
    root->addChild(std::move(b2));
    root->addChild(std::move(b3));
    return root;
}

inline std::unique_ptr<OracleNode> buildFlexTree() {
    auto root = makeElem("flex_root", "div", "flex");
    root->style["width"] = "640px";
    root->style["flex-direction"] = "row";
    root->style["gap"] = "12px";
    root->style["align-items"] = "stretch";

    auto f1 = makeElem("f1", "div", "block");
    f1->style["flex-grow"] = "1";
    f1->style["flex-shrink"] = "1";
    f1->style["flex-basis"] = "100px";
    f1->style["height"] = "50px";
    f1->addChild(makeTextNode("ft1", "item one"));

    auto f2 = makeElem("f2", "div", "flex");
    f2->style["flex-grow"] = "2";
    f2->style["flex-direction"] = "column";
    f2->style["gap"] = "6px";
    auto f2a = makeElem("f2a", "div", "block");
    f2a->style["height"] = "25px";
    auto f2b = makeElem("f2b", "div", "block");
    f2b->style["height"] = "35px";
    f2b->addChild(makeTextNode("ft2", "nested flex child"));
    f2->addChild(std::move(f2a));
    f2->addChild(std::move(f2b));

    auto f3 = makeElem("f3", "div", "block");
    f3->style["width"] = "120px";
    f3->style["padding-right"] = "8px";
    f3->style["box-sizing"] = "border-box";

    root->addChild(std::move(f1));
    root->addChild(std::move(f2));
    root->addChild(std::move(f3));
    return root;
}

inline std::unique_ptr<OracleNode> buildFlexWrapOrderTree() {
    auto root = makeElem("fwrap_root", "div", "flex");
    root->style["width"] = "420px";
    root->style["flex-direction"] = "row";
    root->style["flex-wrap"] = "wrap";
    root->style["column-gap"] = "10px";
    root->style["row-gap"] = "14px";
    root->style["justify-content"] = "space-between";
    root->style["align-items"] = "flex-start";

    const char* orders[5] = {"2", "-1", "0", "1", "0"};
    const char* bases[5]  = {"130px", "160px", "140px", "110px", "180px"};
    const char* aligns[5] = {"stretch", "flex-end", "center", "flex-start", "stretch"};
    for (int i = 0; i < 5; ++i) {
        auto it = makeElem("fw" + std::to_string(i), "div", "block");
        it->style["order"] = orders[i];
        it->style["flex-basis"] = bases[i];
        it->style["flex-grow"] = (i % 2 == 0) ? "1" : "0";
        it->style["flex-shrink"] = "1";
        it->style["min-width"] = "70px";
        it->style["max-width"] = "260px";
        it->style["align-self"] = aligns[i];
        it->style["padding-top"] = "4px";
        it->style["padding-bottom"] = "4px";
        it->addChild(makeTextNode("fwt" + std::to_string(i), "wrapped flex item " + std::to_string(i)));
        root->addChild(std::move(it));
    }
    return root;
}

inline std::unique_ptr<OracleNode> buildGridTree() {
    auto root = makeElem("grid_root", "div", "grid");
    root->style["width"] = "600px";
    root->style["grid-template-columns"] = "120px 1fr 2fr";
    root->style["gap"] = "10px";

    for (int i = 0; i < 6; ++i) {
        auto cell = makeElem("g" + std::to_string(i), "div", "block");
        cell->style["padding-top"] = "4px";
        cell->style["padding-bottom"] = "4px";
        if (i == 0) cell->style["height"] = "44px";
        cell->addChild(makeTextNode("gt" + std::to_string(i), "grid cell " + std::to_string(i)));
        root->addChild(std::move(cell));
    }
    return root;
}

// Items that fit their contents, by alignment and by auto margins, one held by
// a percentage max-width, and a text node of the grid's own.
inline std::unique_ptr<OracleNode> buildGridFittedTree() {
    auto root = makeElem("gfit_root", "div", "grid");
    root->style["width"] = "500px";
    root->style["grid-template-columns"] = "140px 1fr";
    root->style["justify-items"] = "center";
    root->style["align-items"] = "center";
    root->style["row-gap"] = "6px";
    for (int i = 0; i < 5; ++i) {
        auto cell = makeElem("gf" + std::to_string(i), "div", i == 2 ? "flex" : "block");
        cell->style["padding-left"] = "5px";
        if (i == 1) cell->style["max-width"] = "50%";
        if (i == 3) cell->style["margin-left"] = "auto";
        if (i == 4) {
            for (const char* side : {"margin-left", "margin-right", "margin-top", "margin-bottom"})
                cell->style[side] = "auto";
            cell->style["max-height"] = "30px";
        }
        cell->addChild(makeTextNode("gft" + std::to_string(i),
                                    i == 1 ? "a longer text that has to wrap within half its column" : "fitted cell"));
        root->addChild(std::move(cell));
    }
    root->addChild(makeTextNode("gf_bare", "text of the grid's own"));
    return root;
}

inline std::unique_ptr<OracleNode> buildGridAdvancedTree() {
    auto root = makeElem("gadv_root", "div", "grid");
    root->style["width"] = "560px";
    root->style["grid-template-columns"] = "100px minmax(80px, 1fr) 2fr";
    root->style["grid-template-rows"] = "auto 56px";
    root->style["column-gap"] = "12px";
    root->style["row-gap"] = "8px";

    auto spanCol = makeElem("ga_span_col", "div", "block");
    spanCol->style["grid-column"] = "1 / 3";
    spanCol->style["padding-left"] = "8px";
    spanCol->addChild(makeTextNode("gat0", "spanning header cell"));

    auto spanRow = makeElem("ga_span_row", "div", "block");
    spanRow->style["grid-column"] = "3";
    spanRow->style["grid-row"] = "1 / 3";
    spanRow->style["align-self"] = "stretch";
    spanRow->addChild(makeTextNode("gat1", "sidebar tall cell"));

    auto c2 = makeElem("ga_c2", "div", "flex");
    c2->style["justify-self"] = "center";
    c2->style["align-self"] = "end";
    c2->style["gap"] = "4px";
    auto c2a = makeElem("ga_c2a", "div", "block");
    c2a->style["width"] = "36px";
    c2a->style["height"] = "22px";
    auto c2b = makeElem("ga_c2b", "div", "block");
    c2b->addChild(makeTextNode("gat2", "nested"));
    c2->addChild(std::move(c2a));
    c2->addChild(std::move(c2b));

    auto c3 = makeElem("ga_c3", "div", "block");
    c3->style["order"] = "-1";
    c3->addChild(makeTextNode("gat3", "reordered grid item"));

    root->addChild(std::move(spanCol));
    root->addChild(std::move(spanRow));
    root->addChild(std::move(c2));
    root->addChild(std::move(c3));
    return root;
}

inline std::unique_ptr<OracleNode> buildFloatClearTree() {
    auto root = makeElem("flt_root", "div", "block");
    root->style["width"] = "500px";
    root->style["padding-left"] = "6px";
    root->style["padding-right"] = "6px";

    auto fl1 = makeElem("fl_left1", "div", "block");
    fl1->style["float"] = "left";
    fl1->style["width"] = "140px";
    fl1->style["height"] = "80px";
    fl1->style["margin-right"] = "10px";
    fl1->addChild(makeTextNode("flt1", "left float 1"));

    auto fr1 = makeElem("fl_right1", "div", "block");
    fr1->style["float"] = "right";
    fr1->style["width"] = "110px";
    fr1->style["height"] = "60px";
    fr1->style["margin-left"] = "8px";
    fr1->addChild(makeTextNode("flt2", "right float"));

    auto fl2 = makeElem("fl_left2", "div", "block");
    fl2->style["float"] = "left";
    fl2->style["width"] = "120px";
    fl2->style["height"] = "50px";

    auto para = makeElem("fl_para", "div", "block");
    para->addChild(makeTextNode("flt_p", "flowing paragraph text wrapping around left and right floated boxes in the container"));

    auto bfc = makeElem("fl_bfc", "div", "block");
    bfc->style["overflow"] = "hidden";
    bfc->style["padding-top"] = "4px";
    bfc->addChild(makeTextNode("flt_bfc", "bfc sibling beside float"));

    auto clrL = makeElem("fl_clear_l", "div", "block");
    clrL->style["clear"] = "left";
    clrL->style["height"] = "26px";
    clrL->addChild(makeTextNode("flt_cl", "cleared left"));

    auto clrB = makeElem("fl_clear_b", "div", "block");
    clrB->style["clear"] = "both";
    clrB->style["height"] = "24px";

    root->addChild(std::move(fl1));
    root->addChild(std::move(fr1));
    root->addChild(std::move(fl2));
    root->addChild(std::move(para));
    root->addChild(std::move(bfc));
    root->addChild(std::move(clrL));
    root->addChild(std::move(clrB));
    return root;
}

inline std::unique_ptr<OracleNode> buildInlineClampTree() {
    auto root = makeElem("inl_root", "div", "block");
    root->style["width"] = "240px";

    auto rich = makeElem("inl_rich", "div", "block");
    rich->addChild(makeTextNode("it0", "prefix text "));
    auto sp = makeElem("inl_span", "span", "inline");
    sp->style["padding-left"] = "6px";
    sp->style["padding-right"] = "6px";
    sp->style["border-left-width"] = "2px";
    sp->style["border-left-style"] = "solid";
    sp->addChild(makeTextNode("it1", "styled inline span words"));
    rich->addChild(std::move(sp));

    auto ib = makeElem("inl_ib", "div", "inline-block");
    ib->style["width"] = "72px";
    ib->style["height"] = "28px";
    ib->style["padding-left"] = "4px";
    ib->addChild(makeTextNode("it2", "badge"));
    rich->addChild(std::move(ib));

    auto nw = makeElem("inl_nowrap", "span", "inline");
    nw->style["white-space"] = "nowrap";
    nw->addChild(makeTextNode("it3", " unbreakable nowrap phrase "));
    rich->addChild(std::move(nw));
    rich->addChild(makeTextNode("it4", "trailing wrapped text after inline block"));

    auto clamp = makeElem("inl_clamp", "div", "block");
    clamp->style["display"] = "-webkit-box";
    clamp->style["-webkit-box-orient"] = "vertical";
    clamp->style["-webkit-line-clamp"] = "2";
    clamp->style["overflow"] = "hidden";
    clamp->addChild(makeTextNode("it5", "a long multi-line paragraph that exceeds two lines inside a 240px container so line-clamp truncates it cleanly"));

    root->addChild(std::move(rich));
    root->addChild(std::move(clamp));
    return root;
}

inline std::unique_ptr<OracleNode> buildAbsContainingBlockTree() {
    auto root = makeElem("abs_root", "div", "block");
    root->style["width"] = "480px";
    root->style["position"] = "relative";
    root->style["padding-top"] = "12px";
    root->style["padding-bottom"] = "12px";

    auto flow1 = makeElem("abs_flow1", "div", "block");
    flow1->style["height"] = "70px";
    flow1->addChild(makeTextNode("aft1", "in-flow header"));

    auto flow2 = makeElem("abs_flow2", "div", "block");
    flow2->style["height"] = "50px";
    flow2->addChild(makeTextNode("aft2", "in-flow body"));

    auto botRight = makeElem("abs_br", "div", "block");
    botRight->style["position"] = "absolute";
    botRight->style["bottom"] = "10px";
    botRight->style["right"] = "12px";
    botRight->style["width"] = "80px";
    botRight->style["height"] = "24px";

    auto stretchH = makeElem("abs_sh", "div", "block");
    stretchH->style["position"] = "absolute";
    stretchH->style["top"] = "8px";
    stretchH->style["left"] = "20px";
    stretchH->style["right"] = "30px";
    stretchH->style["height"] = "20px";

    auto stretchV = makeElem("abs_sv", "div", "block");
    stretchV->style["position"] = "absolute";
    stretchV->style["top"] = "14px";
    stretchV->style["bottom"] = "14px";
    stretchV->style["left"] = "6px";
    stretchV->style["width"] = "12px";

    auto centered = makeElem("abs_ctr", "div", "block");
    centered->style["position"] = "absolute";
    centered->style["top"] = "0";
    centered->style["bottom"] = "0";
    centered->style["left"] = "0";
    centered->style["right"] = "0";
    centered->style["margin-top"] = "auto";
    centered->style["margin-bottom"] = "auto";
    centered->style["margin-left"] = "auto";
    centered->style["margin-right"] = "auto";
    centered->style["width"] = "96px";
    centered->style["height"] = "32px";

    auto fixedBox = makeElem("abs_fixed", "div", "block");
    fixedBox->style["position"] = "fixed";
    fixedBox->style["bottom"] = "8px";
    fixedBox->style["right"] = "8px";
    fixedBox->style["width"] = "60px";
    fixedBox->style["height"] = "20px";

    root->addChild(std::move(flow1));
    root->addChild(std::move(flow2));
    root->addChild(std::move(botRight));
    root->addChild(std::move(stretchH));
    root->addChild(std::move(stretchV));
    root->addChild(std::move(centered));
    root->addChild(std::move(fixedBox));
    return root;
}

inline std::unique_ptr<OracleNode> buildMulticolTree() {
    auto root = makeElem("mc_root", "div", "block");
    root->style["width"] = "600px";
    root->style["column-count"] = "3";
    root->style["column-gap"] = "16px";
    for (int i = 0; i < 6; ++i) {
        auto item = makeElem("mc" + std::to_string(i), "div", "block");
        item->style["height"] = std::to_string(24 + (i % 3) * 14) + "px";
        item->style["margin-bottom"] = "6px";
        item->addChild(makeTextNode("mct" + std::to_string(i), "column item " + std::to_string(i)));
        root->addChild(std::move(item));
    }
    return root;
}

inline std::unique_ptr<OracleNode> buildTableTree() {
    auto root = makeElem("tbl_root", "div", "block");
    root->style["width"] = "700px";
    auto table = makeElem("tbl", "table", "table");
    auto cap = makeElem("cap", "caption", "table-caption");
    cap->addChild(makeTextNode("cap_txt", "Table Title"));
    table->addChild(std::move(cap));

    auto cg = makeElem("cg", "colgroup", "table-column-group");
    for (int c = 0; c < 3; ++c) {
        auto col = makeElem("col" + std::to_string(c), "col", "table-column");
        if (c == 0) col->style["width"] = "90px";
        cg->addChild(std::move(col));
    }
    table->addChild(std::move(cg));

    auto tbody = makeElem("tbody", "tbody", "table-row-group");
    for (int r = 0; r < 2; ++r) {
        auto tr = makeElem("tr" + std::to_string(r), "tr", "table-row");
        for (int c = 0; c < 3; ++c) {
            auto td = makeElem("td" + std::to_string(r) + "_" + std::to_string(c), "td", "table-cell");
            td->style["padding-left"] = "6px";
            td->style["padding-right"] = "6px";
            if (r == 0 && c == 0) {
                td->style["vertical-align"] = "middle";
                auto inner = makeElem("td00_box", "div", "block");
                inner->style["height"] = "20px";
                inner->addChild(makeTextNode("tt0_0", "mid"));
                td->addChild(std::move(inner));
            } else if (r == 0 && c == 1) {
                td->style["height"] = "100px";
                td->addChild(makeTextNode("tt0_1", "wide tall header"));
            } else if (r == 0 && c == 2) {
                td->style["vertical-align"] = "bottom";
                auto inner = makeElem("td02_box", "div", "block");
                inner->style["height"] = "18px";
                inner->addChild(makeTextNode("tt0_2", "bot"));
                td->addChild(std::move(inner));
            } else {
                td->addChild(makeTextNode("tt" + std::to_string(r) + "_" + std::to_string(c), "v"));
            }
            tr->addChild(std::move(td));
        }
        tbody->addChild(std::move(tr));
    }
    table->addChild(std::move(tbody));
    root->addChild(std::move(table));
    return root;
}

// A table with a height, percentages, spans, a collapsed row and column, a
// cell in no row, and a caption below.
inline std::unique_ptr<OracleNode> buildTableSpansTree() {
    auto root = makeElem("tsp_root", "div", "block");
    root->style["width"] = "600px";
    auto table = makeElem("tsp", "table", "table");
    table->style["height"] = "260px";
    table->style["border-spacing"] = "4px";

    const auto cell = [](const std::string& id, const char* text) {
        auto td = makeElem(id, "td", "table-cell");
        td->addChild(makeTextNode(id + "_t", text));
        return td;
    };
    for (int c = 0; c < 4; ++c) {
        auto col = makeElem("tsp_col" + std::to_string(c), "col", "table-column");
        if (c == 1) col->style["width"] = "30%";
        if (c == 2) col->style["visibility"] = "collapse";
        table->addChild(std::move(col));
    }

    auto head = makeElem("tsp_head", "tbody", "table-header-group");
    auto h0 = makeElem("tsp_h0", "tr", "table-row");
    auto wide = cell("tsp_wide", "a heading over three columns");
    wide->style["colspan"] = "3";
    h0->addChild(std::move(wide));
    h0->addChild(cell("tsp_h1", "end"));
    head->addChild(std::move(h0));
    table->addChild(std::move(head));

    auto body = makeElem("tsp_body", "tbody", "table-row-group");
    auto r0 = makeElem("tsp_r0", "tr", "table-row");
    auto tall = cell("tsp_tall", "down");
    tall->style["rowspan"] = "2";
    tall->style["vertical-align"] = "middle";
    r0->addChild(std::move(tall));
    auto full = makeElem("tsp_full", "td", "table-cell");
    auto fill = makeElem("tsp_fill", "div", "block");
    fill->style["height"] = "100%";
    fill->addChild(makeTextNode("tsp_fill_t", "as high as its cell"));
    full->addChild(std::move(fill));
    r0->addChild(std::move(full));
    r0->addChild(cell("tsp_gone", "not seen"));
    r0->addChild(cell("tsp_last", "last"));
    body->addChild(std::move(r0));
    auto r1 = makeElem("tsp_r1", "tr", "table-row");
    r1->style["height"] = "40px";
    r1->addChild(cell("tsp_a", "below"));
    body->addChild(std::move(r1));
    auto r2 = makeElem("tsp_r2", "tr", "table-row");
    r2->style["visibility"] = "collapse";
    r2->addChild(cell("tsp_b", "collapsed"));
    body->addChild(std::move(r2));
    table->addChild(std::move(body));

    table->addChild(cell("tsp_loose", "loose"));
    auto caption = makeElem("tsp_cap", "caption", "table-caption");
    caption->style["caption-side"] = "bottom";
    caption->addChild(makeTextNode("tsp_cap_t", "Below"));
    table->addChild(std::move(caption));
    root->addChild(std::move(table));
    return root;
}

// Boxes sized without their contents, and one whose contents are skipped.
inline std::unique_ptr<OracleNode> buildContainedTree() {
    auto root = makeElem("con_root", "div", "block");
    root->style["width"] = "500px";
    root->style["position"] = "relative";

    auto row = makeElem("con_row", "div", "flex");
    row->style["contain"] = "size";
    row->style["contain-intrinsic-height"] = "80px";
    row->style["align-items"] = "center";
    auto item = makeElem("con_item", "div", "block");
    item->style["contain"] = "inline-size";
    item->style["contain-intrinsic-width"] = "auto 90px";
    item->addChild(makeTextNode("con_item_t", "wraps in what width it is given"));
    row->addChild(std::move(item));
    root->addChild(std::move(row));

    auto skipped = makeElem("con_skip", "div", "block");
    skipped->style["content-visibility"] = "hidden";
    skipped->style["contain-intrinsic-height"] = "40px";
    skipped->addChild(makeTextNode("con_skip_t", "not seen"));
    auto placed = makeElem("con_abs", "div", "block");
    placed->style["position"] = "absolute";
    placed->style["top"] = "5px";
    placed->addChild(makeTextNode("con_abs_t", "nor this"));
    skipped->addChild(std::move(placed));
    root->addChild(std::move(skipped));

    auto after = makeElem("con_after", "div", "block");
    after->addChild(makeTextNode("con_after_t", "below them"));
    root->addChild(std::move(after));
    return root;
}

inline std::unique_ptr<OracleNode> buildMixedAbsTree() {
    auto root = makeElem("mix_root", "div", "block");
    root->style["width"] = "500px";
    root->style["position"] = "relative";
    root->style["padding-top"] = "10px";

    auto hdr = makeElem("hdr", "div", "flex");
    hdr->style["gap"] = "8px";
    auto h1 = makeElem("h1", "div", "block");
    h1->style["width"] = "80px";
    h1->style["height"] = "24px";
    auto h2 = makeElem("h2", "div", "block");
    h2->style["flex-grow"] = "1";
    h2->addChild(makeTextNode("ht", "title bar"));
    hdr->addChild(std::move(h1));
    hdr->addChild(std::move(h2));

    auto badge = makeElem("abs_badge", "div", "block");
    badge->style["position"] = "absolute";
    badge->style["top"] = "12px";
    badge->style["right"] = "16px";
    badge->style["width"] = "64px";
    badge->style["height"] = "20px";

    auto body = makeElem("body", "div", "grid");
    body->style["grid-template-columns"] = "1fr 1fr";
    auto c0 = makeElem("c0", "div", "block");
    c0->style["height"] = "40px";
    auto c1 = makeElem("c1", "div", "block");
    c1->addChild(makeTextNode("ct1", "body copy text"));
    body->addChild(std::move(c0));
    body->addChild(std::move(c1));

    root->addChild(std::move(hdr));
    root->addChild(std::move(badge));
    root->addChild(std::move(body));
    return root;
}

// Boxes held by an anchor (layout/anchor.h): by anchor() and anchor-size(), by
// a position-area, centred on it, and one hanging on another.
inline std::unique_ptr<OracleNode> buildAnchoredTree() {
    auto root = makeElem("anc_root", "div", "block");
    root->style["width"] = "500px";
    root->style["position"] = "relative";
    root->style["padding-top"] = "10px";

    auto spacer = makeElem("anc_spacer", "div", "block");
    spacer->style["height"] = "90px";
    auto row = makeElem("anc_row", "div", "flex");
    auto lead = makeElem("anc_lead", "div", "block");
    lead->style["width"] = "120px";
    auto button = makeElem("anc_button", "div", "block");
    button->style["width"] = "100px";
    button->style["height"] = "30px";
    button->style["anchor-name"] = "--button";
    button->addChild(makeTextNode("anc_bt", "open"));
    row->addChild(std::move(lead));
    row->addChild(std::move(button));

    const auto held = [](const char* id, const char* text) {
        auto n = makeElem(id, "div", "block");
        n->style["position"] = "absolute";
        n->style["position-anchor"] = "--button";
        n->addChild(makeTextNode(std::string(id) + "_t", text));
        return n;
    };
    auto menu = held("anc_menu", "a menu under its button");
    menu->style["anchor-name"] = "--menu";
    menu->style["top"] = "calc(anchor(bottom) + 4px)";
    menu->style["left"] = "anchor(left)";
    menu->style["min-width"] = "anchor-size(width)";
    // Written before the anchor it hangs on.
    auto badge = held("anc_badge", "7");
    badge->style["position-anchor"] = "--menu";
    badge->style["left"] = "anchor(right)";
    badge->style["top"] = "anchor(--gone top, 3px)";
    auto side = held("anc_side", "text beside it that wraps");
    side->style["position-area"] = "right span-bottom";
    auto centred = held("anc_centred", "on top");
    centred->style["bottom"] = "anchor(top)";
    centred->style["justify-self"] = "anchor-center";

    root->addChild(std::move(spacer));
    root->addChild(std::move(badge));
    root->addChild(std::move(row));
    root->addChild(std::move(menu));
    root->addChild(std::move(side));
    root->addChild(std::move(centred));
    return root;
}

} // namespace htmlayout_oracle
