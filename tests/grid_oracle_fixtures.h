#pragma once
// Grid trees for the incremental oracle: placement, implicit tracks, collapsed
// repeats, boxes placed in grid areas, and baselines.

#include "incremental_oracle_fixtures.h"

namespace htmlayout_oracle {

inline std::unique_ptr<OracleNode> gridCell(const std::string& id, const std::string& text) {
    auto cell = makeElem(id, "div", "block");
    cell->style["min-width"] = "auto";
    cell->style["min-height"] = "auto";
    if (!text.empty()) cell->addChild(makeTextNode(id + "_t", text));
    return cell;
}

// Items over several intrinsic and flexible tracks, and lines before the first,
// which make implicit tracks on both sides of the template.
inline std::unique_ptr<OracleNode> buildGridSpansTree() {
    auto root = makeElem("gs_root", "div", "grid");
    root->style["width"] = "540px";
    root->style["grid-template-columns"] = "[a] auto [b] minmax(min-content, 1fr) [c] fit-content(90px) [d]";
    root->style["grid-template-rows"] = "auto 40px";
    root->style["grid-auto-columns"] = "30px max-content";
    root->style["grid-auto-rows"] = "minmax(20px, auto)";
    root->style["grid-auto-flow"] = "dense";
    root->style["column-gap"] = "6px";
    root->style["row-gap"] = "5px";

    auto wide = gridCell("gs_wide", "an item across two columns of contents");
    wide->style["grid-column-start"] = "a";
    wide->style["grid-column-end"] = "c";
    auto before = gridCell("gs_before", "before");
    before->style["grid-column-start"] = "-6";
    before->style["grid-row-start"] = "2";
    auto tall = gridCell("gs_tall", "tall and wrapped over some lines");
    tall->style["grid-column-start"] = "c";
    tall->style["grid-row-start"] = "1";
    tall->style["grid-row-end"] = "span 3";
    auto after = gridCell("gs_after", "after");
    after->style["grid-column-start"] = "span 2";
    after->style["grid-column-end"] = "6";
    root->addChild(std::move(wide));
    root->addChild(std::move(before));
    root->addChild(std::move(tall));
    root->addChild(std::move(after));
    for (int i = 0; i < 3; ++i) root->addChild(gridCell("gs_auto" + std::to_string(i), "auto " + std::to_string(i)));
    return root;
}

// repeat(auto-fit) with empty tracks collapsed, from the right.
inline std::unique_ptr<OracleNode> buildGridAutoFitTree() {
    auto root = makeElem("gaf_root", "div", "block");
    root->style["width"] = "560px";
    auto grid = makeElem("gaf_grid", "div", "grid");
    grid->style["direction"] = "rtl";
    grid->style["grid-template-columns"] = "50px repeat(auto-fit, minmax(80px, 1fr))";
    grid->style["column-gap"] = "10px";
    grid->style["justify-content"] = "space-between";
    grid->style["align-content"] = "end";
    grid->style["height"] = "150px";
    for (int i = 0; i < 3; ++i) grid->addChild(gridCell("gaf" + std::to_string(i), "fit " + std::to_string(i)));
    root->addChild(std::move(grid));
    auto below = makeElem("gaf_below", "div", "block");
    below->addChild(makeTextNode("gaf_below_t", "below the grid"));
    root->addChild(std::move(below));
    return root;
}

// Absolute boxes held by grid areas and by the padding box, one where it would
// have been, in tracks sized by the items beside them.
inline std::unique_ptr<OracleNode> buildGridAbsTree() {
    auto root = makeElem("gab_root", "div", "grid");
    root->style["position"] = "relative";
    root->style["width"] = "480px";
    root->style["padding-left"] = "12px";
    root->style["padding-top"] = "7px";
    root->style["grid-template-columns"] = "auto 1fr 60px";
    root->style["grid-template-rows"] = "auto auto";
    root->style["grid-template-areas"] = "\"side top end\" \"side main end\"";
    root->style["justify-items"] = "center";
    root->style["column-gap"] = "8px";

    auto side = gridCell("gab_side", "the side");
    for (const char* line : {"grid-row-start", "grid-column-start", "grid-row-end", "grid-column-end"})
        side->style[line] = "side";
    auto main = gridCell("gab_main", "main contents that wrap when there is little room for them");
    for (const char* line : {"grid-row-start", "grid-column-start"}) main->style[line] = "main";
    root->addChild(std::move(side));
    root->addChild(std::move(main));

    auto filled = gridCell("gab_filled", "filled");
    filled->style["position"] = "absolute";
    filled->style["grid-column-start"] = "2";
    filled->style["grid-column-end"] = "4";
    filled->style["grid-row-start"] = "2";
    for (const char* inset : {"top", "left", "right", "bottom"}) filled->style[inset] = "4px";
    auto open = gridCell("gab_open", "open");
    open->style["position"] = "absolute";
    open->style["grid-column-end"] = "2";
    open->style["right"] = "3px";
    open->style["width"] = "50%";
    auto stays = gridCell("gab_static", "static");
    stays->style["position"] = "absolute";
    stays->style["grid-column-start"] = "2";
    stays->style["align-self"] = "end";
    root->addChild(std::move(filled));
    root->addChild(std::move(open));
    root->addChild(std::move(stays));
    return root;
}

// Baselines in a row, percentage rows, and an inline grid on a line of text.
inline std::unique_ptr<OracleNode> buildGridBaselineTree() {
    auto root = makeElem("gbl_root", "div", "block");
    root->style["width"] = "520px";
    root->addChild(makeTextNode("gbl_lead", "before "));
    auto grid = makeElem("gbl_grid", "div", "inline-grid");
    grid->style["grid-template-columns"] = "120px auto auto";
    grid->style["grid-template-rows"] = "50% 1fr";
    grid->style["align-items"] = "baseline";
    grid->style["row-gap"] = "4%";
    for (int i = 0; i < 5; ++i) {
        auto cell = gridCell("gbl" + std::to_string(i), "base " + std::to_string(i));
        if (i == 1) cell->style["font-size"] = "28px";
        if (i == 2) cell->style["padding-top"] = "13px";
        if (i == 3) cell->style["align-self"] = "last baseline";
        grid->addChild(std::move(cell));
    }
    root->addChild(std::move(grid));
    root->addChild(makeTextNode("gbl_tail", " after"));
    return root;
}

}  // namespace htmlayout_oracle
