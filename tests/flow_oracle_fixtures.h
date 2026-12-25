#pragma once
// Trees in vertical writing modes for the incremental oracle: blocks, text, a
// flex row, absolute boxes, and boxes whose lines cross their parent's.

#include "incremental_oracle_fixtures.h"

namespace htmlayout_oracle {

inline std::unique_ptr<OracleNode> flowElem(const std::string& id, const std::string& mode, const char* display = "block") {
    auto n = makeElem(id, "div", display);
    n->style["writing-mode"] = mode;
    return n;
}

inline std::unique_ptr<OracleNode> buildVerticalFlowsTree() {
    auto root = makeElem("vf_root", "div", "block");
    root->style["width"] = "500px";
    for (const char* mode : {"vertical-rl", "vertical-lr", "sideways-lr"}) {
        const std::string id = std::string("vf_") + mode;
        // Its width follows from its blocks.
        auto v = flowElem(id, mode);
        v->style["position"] = "relative";
        v->style["height"] = "130px";
        v->style["padding-top"] = "4px";

        auto p = flowElem(id + "_p", mode);
        p->style["margin-right"] = "6px";
        p->addChild(makeTextNode(id + "_t", "words enough for a few lines down the page"));
        v->addChild(std::move(p));

        auto row = flowElem(id + "_row", mode, "flex");
        for (const char* item : {"_i", "_j"}) {
            auto cell = flowElem(id + item, mode);
            cell->style["flex-grow"] = "1";
            cell->addChild(makeTextNode(id + item + "_t", "item"));
            row->addChild(std::move(cell));
        }
        v->addChild(std::move(row));

        auto crossing = flowElem(id + "_h", "horizontal-tb");
        crossing->addChild(makeTextNode(id + "_ht", "across the lines"));
        v->addChild(std::move(crossing));

        auto held = flowElem(id + "_abs", mode);
        held->style["position"] = "absolute";
        held->style["right"] = "5px";
        held->style["bottom"] = "7px";
        held->addChild(makeTextNode(id + "_abst", "held"));
        v->addChild(std::move(held));

        auto still = flowElem(id + "_static", mode);
        still->style["position"] = "absolute";
        still->style["width"] = "12px";
        still->style["height"] = "25%";
        v->addChild(std::move(still));
        root->addChild(std::move(v));
    }
    return root;
}

}  // namespace htmlayout_oracle
