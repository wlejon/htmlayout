#pragma once
// Out-of-flow trees for the incremental oracle: boxes held between two offsets
// that stretch, are clamped or are aligned, in both directions, and fixed boxes
// placed against an ancestor.

#include "incremental_oracle_fixtures.h"

namespace htmlayout_oracle {

// A box at 6px from every side of its containing block, its size its own.
inline std::unique_ptr<OracleNode> insetBox(const std::string& id, const std::string& text) {
    auto box = makeElem(id, "div", "block");
    box->style["position"] = "absolute";
    for (const char* side : {"top", "right", "bottom", "left"}) box->style[side] = "6px";
    if (!text.empty()) box->addChild(makeTextNode(id + "_t", text));
    return box;
}

inline std::unique_ptr<OracleNode> buildAbsBetweenOffsetsTree() {
    auto root = makeElem("abo_root", "div", "block");
    root->style["width"] = "420px";
    const char* directions[] = {"ltr", "rtl"};
    for (int i = 0; i < 2; ++i) {
        const std::string id = "abo" + std::to_string(i);
        auto holder = makeElem(id, "div", "block");
        holder->style["position"] = "relative";
        holder->style["direction"] = directions[i];
        // Its height follows from what is in the flow.
        holder->addChild(makeTextNode(id + "_flow", "some words in the flow that give the holder its height"));

        auto clamped = insetBox(id + "_clamped", "clamped");
        clamped->style["max-width"] = "50%";
        clamped->style["min-height"] = "30px";
        clamped->style["direction"] = directions[i];
        holder->addChild(std::move(clamped));

        auto centred = insetBox(id + "_centred", "in the middle");
        centred->style["width"] = "90px";
        centred->style["height"] = "12px";
        for (const char* side : {"margin-top", "margin-right", "margin-bottom", "margin-left"}) centred->style[side] = "auto";
        holder->addChild(std::move(centred));

        auto aligned = insetBox(id + "_aligned", "at the end");
        aligned->style["justify-self"] = "end";
        aligned->style["align-self"] = "center";
        holder->addChild(std::move(aligned));

        auto past = insetBox(id + "_past", "");
        past->style["left"] = "300px";
        past->style["right"] = "300px";
        past->style["width"] = "40px";
        holder->addChild(std::move(past));
        root->addChild(std::move(holder));
    }
    return root;
}

inline std::unique_ptr<OracleNode> buildFixedInTransformedTree() {
    auto root = makeElem("fit_root", "div", "block");
    root->style["width"] = "360px";
    auto above = makeElem("fit_above", "div", "block");
    above->addChild(makeTextNode("fit_above_t", "above"));
    root->addChild(std::move(above));

    auto holder = makeElem("fit_holder", "div", "block");
    holder->style["transform"] = "translateX(4px)";
    holder->style["padding-top"] = "8px";
    auto between = makeElem("fit_between", "div", "block");
    between->style["position"] = "relative";
    between->addChild(makeTextNode("fit_between_t", "between the holder and the fixed box"));
    auto fixed = makeElem("fit_fixed", "div", "block");
    fixed->style["position"] = "fixed";
    fixed->style["right"] = "5px";
    fixed->style["bottom"] = "5px";
    fixed->style["width"] = "25%";
    fixed->addChild(makeTextNode("fit_fixed_t", "fixed"));
    between->addChild(std::move(fixed));
    holder->addChild(std::move(between));
    root->addChild(std::move(holder));

    auto free = makeElem("fit_free", "div", "block");
    free->style["position"] = "fixed";
    free->style["right"] = "5px";
    free->style["top"] = "5px";
    free->addChild(makeTextNode("fit_free_t", "against the viewport"));
    root->addChild(std::move(free));
    return root;
}

}  // namespace htmlayout_oracle
