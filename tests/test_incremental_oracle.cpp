// Formal Incremental-vs-Full Layout Equivalence Oracle for htmlayout:
// Verifies that incremental re-layout (markDirty(mutatedNode) + layoutTree)
// produces bit-exact identical LayoutBox geometry (contentRect, margin,
// padding, border, naturalWidth, naturalHeight) on every node compared to a
// fresh from-scratch layout of the structurally identical mutated tree across
// deterministic single-step and multi-step mutation sequences spanning Block,
// Inline/Text, Flexbox, CSS Grid, Table, Box-Sizing, Display, and Structural
// DOM mutations.

#include "layout/box.h"
#include "layout/formatting_context.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace htmlayout::css;
using namespace htmlayout::layout;

namespace {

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

std::unique_ptr<OracleNode> makeElem(std::string id, std::string tag, std::string display) {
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

std::unique_ptr<OracleNode> makeTextNode(std::string id, std::string text) {
    auto n = std::make_unique<OracleNode>();
    n->id = std::move(id);
    n->isText = true;
    n->text = std::move(text);
    n->style["font-size"] = "16px";
    return n;
}

bool floatExactEq(float a, float b) {
    if (!std::isfinite(a) || !std::isfinite(b)) return false;
    return a == b; // exact finite IEEE-754 numeric equality
}

bool compareTreesExact(const OracleNode& inc, const OracleNode& fresh, std::string& diffOut) {
    if (inc.id != fresh.id || inc.ownedChildren.size() != fresh.ownedChildren.size()) {
        diffOut = "structure mismatch at node '" + inc.id + "'";
        return false;
    }
    const LayoutBox& a = inc.box;
    const LayoutBox& b = fresh.box;
    auto chk = [&](const char* field, float va, float vb) -> bool {
        if (!floatExactEq(va, vb)) {
            char buf[256];
            std::snprintf(buf, sizeof(buf), "node '%s' %s mismatch: incremental=%.6f vs fresh=%.6f",
                          inc.id.c_str(), field, va, vb);
            diffOut = buf;
            return false;
        }
        return true;
    };
    if (!chk("content.x", a.contentRect.x, b.contentRect.x) ||
        !chk("content.y", a.contentRect.y, b.contentRect.y) ||
        !chk("content.w", a.contentRect.width, b.contentRect.width) ||
        !chk("content.h", a.contentRect.height, b.contentRect.height) ||
        !chk("margin.top", a.margin.top, b.margin.top) ||
        !chk("margin.right", a.margin.right, b.margin.right) ||
        !chk("margin.bottom", a.margin.bottom, b.margin.bottom) ||
        !chk("margin.left", a.margin.left, b.margin.left) ||
        !chk("padding.top", a.padding.top, b.padding.top) ||
        !chk("padding.right", a.padding.right, b.padding.right) ||
        !chk("padding.bottom", a.padding.bottom, b.padding.bottom) ||
        !chk("padding.left", a.padding.left, b.padding.left) ||
        !chk("border.top", a.border.top, b.border.top) ||
        !chk("border.right", a.border.right, b.border.right) ||
        !chk("border.bottom", a.border.bottom, b.border.bottom) ||
        !chk("border.left", a.border.left, b.border.left) ||
        !chk("naturalWidth", a.naturalWidth, b.naturalWidth) ||
        !chk("naturalHeight", a.naturalHeight, b.naturalHeight) ||
        !chk("hitBounds.x", a.hitBounds.x, b.hitBounds.x) ||
        !chk("hitBounds.y", a.hitBounds.y, b.hitBounds.y) ||
        !chk("hitBounds.w", a.hitBounds.width, b.hitBounds.width) ||
        !chk("hitBounds.h", a.hitBounds.height, b.hitBounds.height) ||
        !chk("scrollBounds.x", a.scrollBounds.x, b.scrollBounds.x) ||
        !chk("scrollBounds.y", a.scrollBounds.y, b.scrollBounds.y) ||
        !chk("scrollBounds.w", a.scrollBounds.width, b.scrollBounds.width) ||
        !chk("scrollBounds.h", a.scrollBounds.height, b.scrollBounds.height)) {
        return false;
    }
    for (size_t i = 0; i < inc.ownedChildren.size(); ++i) {
        if (!compareTreesExact(*inc.ownedChildren[i], *fresh.ownedChildren[i], diffOut)) {
            return false;
        }
    }
    return true;
}

void collectNodes(OracleNode* n, std::vector<OracleNode*>& out) {
    out.push_back(n);
    for (auto& ch : n->ownedChildren) collectNodes(ch.get(), out);
}

// -----------------------------------------------------------------------------
// Rich fixture trees covering every layout mode in htmlayout
// -----------------------------------------------------------------------------

std::unique_ptr<OracleNode> buildBlockInlineTree() {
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

std::unique_ptr<OracleNode> buildFlexTree() {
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

std::unique_ptr<OracleNode> buildGridTree() {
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

std::unique_ptr<OracleNode> buildTableTree() {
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
                td->style["height"] = "100px"; // tall sibling forcing row stretch on td0_0 and td0_2!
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

std::unique_ptr<OracleNode> buildMixedAbsTree() {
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

struct StyleMutation {
    const char* name;
    const char* prop;
    const char* val;
};

constexpr StyleMutation kStyleMutations[] = {
    {"width=140px", "width", "140px"},
    {"width=auto", "width", "auto"},
    {"width=45%", "width", "45%"},
    {"height=72px", "height", "72px"},
    {"height=auto", "height", "auto"},
    {"margin-top=18px", "margin-top", "18px"},
    {"margin-left=14px", "margin-left", "14px"},
    {"padding-left=16px", "padding-left", "16px"},
    {"padding-top=12px", "padding-top", "12px"},
    {"border-left=5px", "border-left-width", "5px"},
    {"box-sizing=border-box", "box-sizing", "border-box"},
    {"display=none", "display", "none"},
    {"display=block", "display", "block"},
    {"flex-grow=3", "flex-grow", "3"},
    {"font-size=22px", "font-size", "22px"},
};

} // namespace

int main() {
    DeterministicMetrics metrics;
    Viewport vp{800.0f, 600.0f};
    size_t totalChecks = 0;
    size_t failures = 0;

    auto verifyIncrementalMatchesFresh = [&](const char* scenario, OracleNode& root, Viewport curVp) {
        layoutTree(&root, curVp, metrics);
        auto fresh = root.cloneFresh();
        layoutTree(fresh.get(), curVp, metrics);
        std::string diff;
        ++totalChecks;
        if (!compareTreesExact(root, *fresh, diff)) {
            std::cerr << "FAIL [" << scenario << "]: " << diff << "\n";
            ++failures;
        }
    };

    struct Fixture {
        const char* name;
        std::unique_ptr<OracleNode> (*build)();
    };
    const Fixture fixtures[] = {
        {"block_inline", buildBlockInlineTree},
        {"flex", buildFlexTree},
        {"grid", buildGridTree},
        {"table", buildTableTree},
        {"mixed_abs", buildMixedAbsTree},
    };

    // 1. Exhaustive single-step style & text mutations on every node of every fixture tree.
    for (const auto& fx : fixtures) {
        auto base = fx.build();
        std::vector<OracleNode*> baseNodes;
        collectNodes(base.get(), baseNodes);
        const size_t nodeCount = baseNodes.size();

        for (size_t ni = 0; ni < nodeCount; ++ni) {
            if (baseNodes[ni]->isText) {
                // Text mutations (shorten, lengthen to trigger wrapping, empty)
                const char* texts[] = {"x", "a much longer string that forces line wrapping across containers", ""};
                for (const char* txt : texts) {
                    auto tree = fx.build();
                    layoutTree(tree.get(), vp, metrics);
                    std::vector<OracleNode*> nodes;
                    collectNodes(tree.get(), nodes);
                    OracleNode* target = nodes[ni];
                    target->text = txt;
                    markDirty(target->parentNode ? target->parentNode : target);
                    const std::string tag = std::string(fx.name) + "/text(" + target->id + ")";
                    verifyIncrementalMatchesFresh(tag.c_str(), *tree, vp);
                }
                continue;
            }
            for (const auto& mut : kStyleMutations) {
                // Skip display mutations on table structural internals (tbody/tr/td keep valid table structure
                // or test display=none safely).
                if (std::strcmp(mut.prop, "display") == 0 &&
                    (baseNodes[ni]->tag == "table" || baseNodes[ni]->tag == "tbody" ||
                     baseNodes[ni]->tag == "tr" || baseNodes[ni]->tag == "td")) {
                    continue;
                }
                auto tree = fx.build();
                layoutTree(tree.get(), vp, metrics);
                std::vector<OracleNode*> nodes;
                collectNodes(tree.get(), nodes);
                OracleNode* target = nodes[ni];
                target->style[mut.prop] = mut.val;
                if (std::strcmp(mut.prop, "border-left-width") == 0) {
                    target->style["border-left-style"] = "solid";
                }
                markDirty(target);
                const std::string tag = std::string(fx.name) + "/" + target->id + ":" + mut.name;
                verifyIncrementalMatchesFresh(tag.c_str(), *tree, vp);
            }
        }
    }

    // 2. Multi-step chained mutations + structural child insert/remove + viewport resize!
    for (const auto& fx : fixtures) {
        auto tree = fx.build();
        layoutTree(tree.get(), vp, metrics);
        std::vector<OracleNode*> nodes;
        collectNodes(tree.get(), nodes);

        // Step A: mutate leaf style
        OracleNode* leaf = nodes.back()->isText && nodes.back()->parentNode ? nodes.back()->parentNode : nodes.back();
        leaf->style["padding-left"] = "20px";
        markDirty(leaf);
        verifyIncrementalMatchesFresh((std::string(fx.name) + "/chain_step1_pad").c_str(), *tree, vp);

        // Step B: append a brand-new child under root (or tbody/tr for table)
        OracleNode* container = tree.get();
        auto extra = makeElem("dyn_child", "div", "block");
        extra->style["width"] = "110px";
        extra->style["height"] = "28px";
        extra->addChild(makeTextNode("dyn_txt", "inserted"));
        container->addChild(std::move(extra));
        markDirty(container);
        verifyIncrementalMatchesFresh((std::string(fx.name) + "/chain_step2_append").c_str(), *tree, vp);

        // Step C: resize viewport (no markDirty needed — root caches viewport size)
        Viewport vpSmall{420.0f, 360.0f};
        verifyIncrementalMatchesFresh((std::string(fx.name) + "/chain_step3_vp_resize").c_str(), *tree, vpSmall);

        // Step D: remove the inserted child
        container->removeChildAt(container->ownedChildren.size() - 1);
        markDirty(container);
        verifyIncrementalMatchesFresh((std::string(fx.name) + "/chain_step4_remove").c_str(), *tree, vpSmall);

        // Step E: restore viewport & mutate container width
        tree->style["width"] = "520px";
        markDirty(tree.get());
        verifyIncrementalMatchesFresh((std::string(fx.name) + "/chain_step5_restore").c_str(), *tree, vp);
    }

    // 2B. Table-specific incremental edge regressions (vertical-align double-shift,
    //     row-height ratchet when tall sibling shrinks, excess <col> when columns shrink,
    //     and numCols == 0 when all cells become display:none).
    {
        auto tree = buildTableTree();
        layoutTree(tree.get(), vp, metrics);
        std::vector<OracleNode*> nodes;
        collectNodes(tree.get(), nodes);
        auto byId = [&](const char* id) -> OracleNode* {
            for (OracleNode* n : nodes) if (n->id == id) return n;
            return nullptr;
        };

        // (a) Repeat incremental update on td0_1 (still tall -> must NOT double-shift td0_0 / td0_2!)
        OracleNode* td01 = byId("td0_1");
        td01->style["padding-left"] = "14px";
        markDirty(td01);
        verifyIncrementalMatchesFresh("table_regress/valign_no_double_shift", *tree, vp);

        // (b) Shrink tall sibling td0_1 from 100px -> 20px -> row MUST shrink back (no ratchet!)
        td01->style["height"] = "20px";
        markDirty(td01);
        verifyIncrementalMatchesFresh("table_regress/row_shrink_no_ratchet", *tree, vp);

        // (c) Hide 3rd column cells so numCols drops 3 -> 2 -> excess <col2> MUST clear stale box!
        OracleNode* td02 = byId("td0_2");
        OracleNode* td12 = byId("td1_2");
        td02->style["display"] = "none";
        td12->style["display"] = "none";
        markDirty(td02);
        markDirty(td12);
        verifyIncrementalMatchesFresh("table_regress/excess_col_cleared", *tree, vp);

        // (d) Hide ALL remaining cells so numCols == 0 -> tbody/tr/col/colgroup/caption MUST clear stale boxes!
        for (const char* cid : {"td0_0", "td0_1", "td1_0", "td1_1"}) {
            OracleNode* c = byId(cid);
            c->style["display"] = "none";
            markDirty(c);
        }
        verifyIncrementalMatchesFresh("table_regress/all_cells_hidden_numCols0", *tree, vp);

        // (e) Two-<colgroup> table shrinking from 2 columns -> 1 column: excess <col> in unused
        //     second <colgroup> MUST stay at (0, 0), not (-old_cg2_x, -old_cg2_y)!
        auto cg2Root = makeElem("cg2_root", "div", "block");
        cg2Root->style["width"] = "400px";
        auto t2 = makeElem("t2", "table", "table");
        auto cap2 = makeElem("cap2", "caption", "table-caption");
        cap2->addChild(makeTextNode("cap2_t", "Cap"));
        t2->addChild(std::move(cap2));
        auto g1 = makeElem("g1", "colgroup", "table-column-group");
        g1->addChild(makeElem("c0", "col", "table-column"));
        auto g2 = makeElem("g2", "colgroup", "table-column-group");
        g2->addChild(makeElem("c1", "col", "table-column"));
        t2->addChild(std::move(g1));
        t2->addChild(std::move(g2));
        auto tb2 = makeElem("tb2", "tbody", "table-row-group");
        auto r2 = makeElem("r2", "tr", "table-row");
        auto d0 = makeElem("d0", "td", "table-cell");
        d0->style["width"] = "120px";
        d0->addChild(makeTextNode("dt0", "a"));
        auto d1 = makeElem("d1", "td", "table-cell");
        d1->style["width"] = "120px";
        d1->addChild(makeTextNode("dt1", "b"));
        OracleNode* d1Ptr = d1.get();
        r2->addChild(std::move(d0));
        r2->addChild(std::move(d1));
        tb2->addChild(std::move(r2));
        t2->addChild(std::move(tb2));
        cg2Root->addChild(std::move(t2));
        layoutTree(cg2Root.get(), vp, metrics);
        d1Ptr->style["display"] = "none";
        markDirty(d1Ptr);
        verifyIncrementalMatchesFresh("table_regress/two_colgroup_shrink", *cg2Root, vp);
    }

    // 3. Negative oracle sanity test: mutate a leaf's width WITHOUT calling markDirty() ->
    //    incremental layout MUST skip the clean subtree and our oracle MUST catch the discrepancy!
    {
        auto tree = buildBlockInlineTree();
        layoutTree(tree.get(), vp, metrics);
        std::vector<OracleNode*> nodes;
        collectNodes(tree.get(), nodes);
        OracleNode* b1a = nullptr;
        for (OracleNode* n : nodes) {
            if (n->id == "b1a") { b1a = n; break; }
        }
        if (!b1a) {
            std::cerr << "FAIL: missing b1a in negative oracle test\n";
            ++failures;
        } else {
            b1a->style["width"] = "333px"; // deliberately omit markDirty(b1a)!
            layoutTree(tree.get(), vp, metrics);
            auto fresh = tree->cloneFresh();
            layoutTree(fresh.get(), vp, metrics);
            std::string diff;
            if (compareTreesExact(*tree, *fresh, diff)) {
                std::cerr << "FAIL: negative oracle did NOT detect stale dirty bit!\n";
                ++failures;
            }
        }
    }

    if (failures > 0) {
        std::cerr << "htmlayout_incremental_oracle_test: FAILED (" << failures << " / " << totalChecks
                  << " checks failed)\n";
        return 1;
    }
    std::cout << "htmlayout_incremental_oracle_test: all " << totalChecks
              << " incremental-vs-full layout equivalence checks passed (+ negative stale-dirty check)\n";
    return 0;
}
