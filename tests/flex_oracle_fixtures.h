#pragma once
// Flex trees for the incremental oracle: columns that wrap, lines held to a
// limit, items that overflow their line, and percentages of a height that is
// not there.

#include "incremental_oracle_fixtures.h"

namespace htmlayout_oracle {

inline std::unique_ptr<OracleNode> flexCell(const std::string& id, const std::string& text) {
    auto cell = makeElem(id, "div", "block");
    cell->style["min-width"] = "auto";
    cell->style["min-height"] = "auto";
    if (!text.empty()) cell->addChild(makeTextNode(id + "_t", text));
    return cell;
}

// A column of auto height that breaks at its max-height: each item is fitted to
// its line, then stretched over the line's width and laid out again.
inline std::unique_ptr<OracleNode> buildFlexColumnWrapTree() {
    auto root = makeElem("fcw_root", "div", "block");
    root->style["width"] = "560px";
    auto column = makeElem("fcw_column", "div", "flex");
    column->style["flex-direction"] = "column";
    column->style["flex-wrap"] = "wrap";
    column->style["max-height"] = "90px";
    column->style["column-gap"] = "9px";
    column->style["row-gap"] = "4px";
    const char* texts[] = {"one", "a second, longer one", "three", "the fourth of them", "five", "six"};
    for (int i = 0; i < 6; ++i) {
        auto cell = flexCell("fcw" + std::to_string(i), texts[i]);
        if (i == 1) cell->style["max-width"] = "70px";
        if (i == 2) cell->style["align-self"] = "flex-end";
        if (i == 4) cell->style["margin-left"] = "auto";
        column->addChild(std::move(cell));
    }
    root->addChild(std::move(column));
    auto below = makeElem("fcw_below", "div", "block");
    below->addChild(makeTextNode("fcw_below_t", "below the column"));
    root->addChild(std::move(below));
    return root;
}

// Lines of like length, the last first, with a row nested in one of the items.
inline std::unique_ptr<OracleNode> buildFlexBalanceTree() {
    auto root = makeElem("fbl_root", "div", "flex");
    root->style["width"] = "300px";
    root->style["flex-wrap"] = "wrap-reverse balance";
    root->style["align-items"] = "safe center";
    root->style["align-content"] = "space-between";
    root->style["min-height"] = "140px";
    root->style["column-gap"] = "5px";
    for (int i = 0; i < 5; ++i) {
        auto cell = flexCell("fbl" + std::to_string(i), "item " + std::to_string(i));
        cell->style["padding-left"] = std::to_string(6 + 7 * i) + "px";
        root->addChild(std::move(cell));
    }
    auto nested = makeElem("fbl_nested", "div", "flex");
    nested->style["justify-content"] = "center";
    nested->addChild(flexCell("fbl_nested_a", "within"));
    nested->addChild(flexCell("fbl_nested_b", "it"));
    root->addChild(std::move(nested));
    return root;
}

// Items wider and taller than their containers: centred past both edges, kept
// at the start by `safe`, and spaced out where there is no space.
inline std::unique_ptr<OracleNode> buildFlexOverflowTree() {
    auto root = makeElem("fov_root", "div", "block");
    root->style["width"] = "520px";
    const char* justify[] = {"center", "safe center", "space-around", "flex-end"};
    for (int i = 0; i < 4; ++i) {
        const std::string id = "fov" + std::to_string(i);
        auto row = makeElem(id, "div", "flex");
        row->style["width"] = "120px";
        row->style["height"] = "24px";
        row->style["justify-content"] = justify[i];
        row->style["align-items"] = i % 2 ? "center" : "flex-end";
        for (int k = 0; k < 2; ++k) {
            auto cell = flexCell(id + "_" + std::to_string(k), "wide");
            cell->style["width"] = "80px";
            cell->style["height"] = k ? "40px" : "16px";
            cell->style["flex-shrink"] = "0";
            row->addChild(std::move(cell));
        }
        root->addChild(std::move(row));
    }
    return root;
}

// Percentages of a height that follows from the contents, and the same ones in
// a container whose height a change may set.
inline std::unique_ptr<OracleNode> buildFlexPercentHeightTree() {
    auto root = makeElem("fph_root", "div", "flex");
    root->style["width"] = "480px";
    root->style["column-gap"] = "8px";
    for (int i = 0; i < 2; ++i) {
        const std::string id = "fph" + std::to_string(i);
        auto column = makeElem(id, "div", "flex");
        column->style["flex-direction"] = "column";
        column->style["flex-grow"] = "1";
        if (i) column->style["height"] = "120px";
        auto half = flexCell(id + "_half", "half of it");
        half->style["height"] = "50%";
        auto held = flexCell(id + "_held", "held to a quarter, which wraps over some lines");
        held->style["max-height"] = "25%";
        auto shifted = flexCell(id + "_shifted", "shifted");
        shifted->style["position"] = "relative";
        shifted->style["top"] = "10%";
        column->addChild(std::move(half));
        column->addChild(std::move(held));
        column->addChild(std::move(shifted));
        root->addChild(std::move(column));
    }
    return root;
}

}  // namespace htmlayout_oracle
