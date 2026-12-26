// Formal Incremental-vs-Full Layout Equivalence Oracle for htmlayout:
// Verifies that incremental re-layout (markDirty(mutatedNode) + layoutTree)
// produces bit-exact identical LayoutBox geometry (contentRect, margin,
// padding, border, naturalWidth, naturalHeight, hitBounds, scrollBounds) on
// every node compared to a fresh from-scratch layout of the structurally
// identical mutated tree across deterministic single-step, multi-step,
// targeted edge regressions, and seeded randomized multi-step DOM/CSS chains
// spanning Block, Inline/Wrapping/Line-Clamp, Floats/Clear, Flexbox/Wrap/Order,
// CSS Grid (including minmax & spanning), Table, Abspos/Fixed Containing-Block
// Shifts, Multicol, Box-Sizing, Display, and Structural DOM mutations.

#include "flex_oracle_fixtures.h"
#include "flow_oracle_fixtures.h"
#include "grid_oracle_fixtures.h"
#include "incremental_oracle_fixtures.h"
#include "long_list_fixtures.h"
#include "position_oracle_fixtures.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

using namespace htmlayout::css;
using namespace htmlayout::layout;
using namespace htmlayout_oracle;

namespace {

// A failure in words, and as the line of JSON bro's scripts/verify-formal.sh
// --json gathers (brass/verify/counterexample_line.hpp, which is not here).
void tellFailure(const std::string& scenario, const std::string& what) {
    std::cerr << "FAIL [" << scenario << "]: " << what << "\n";
    auto quoted = [](const std::string& s) {
        std::string out = "\"";
        for (char c : s) {
            if (c == '"' || c == '\\') out += '\\';
            out += static_cast<unsigned char>(c) < 0x20 ? ' ' : c;
        }
        return out + "\"";
    };
    std::cerr << "FORMAL_COUNTEREXAMPLE_JSON: {\"kind\":\"oracle-failure\",\"summary\":" << quoted(what)
              << ",\"name\":" << quoted(scenario) << "}\n";
}

bool floatExactEq(float a, float b) {
    if (!std::isfinite(a) || !std::isfinite(b)) return false;
    return a == b;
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
        !chk("naturalLeft", a.naturalLeft, b.naturalLeft) ||
        !chk("naturalTop", a.naturalTop, b.naturalTop) ||
        !chk("hitBounds.x", a.hitBounds.x, b.hitBounds.x) ||
        !chk("hitBounds.y", a.hitBounds.y, b.hitBounds.y) ||
        !chk("hitBounds.w", a.hitBounds.width, b.hitBounds.width) ||
        !chk("hitBounds.h", a.hitBounds.height, b.hitBounds.height) ||
        !chk("scrollBounds.x", a.scrollBounds.x, b.scrollBounds.x) ||
        !chk("scrollBounds.y", a.scrollBounds.y, b.scrollBounds.y) ||
        !chk("scrollBounds.w", a.scrollBounds.width, b.scrollBounds.width) ||
        !chk("scrollBounds.h", a.scrollBounds.height, b.scrollBounds.height) ||
        !chk("flowHeight", a.flowHeight, b.flowHeight) ||
        !chk("baselineOffset", a.baselineOffset, b.baselineOffset) ||
        !chk("firstBaselineOffset", a.firstBaselineOffset, b.firstBaselineOffset)) {
        return false;
    }
    if (a.clampHidden != b.clampHidden || a.textTruncated != b.textTruncated ||
        a.textRuns.size() != b.textRuns.size() || a.lineBoxes.size() != b.lineBoxes.size()) {
        diffOut = "node '" + inc.id + "' text/clamp metadata mismatch (clampHidden=" +
                  std::to_string(a.clampHidden) + "/" + std::to_string(b.clampHidden) +
                  ", textTruncated=" + std::to_string(a.textTruncated) + "/" + std::to_string(b.textTruncated) +
                  ", runs=" + std::to_string(a.textRuns.size()) + "/" + std::to_string(b.textRuns.size()) +
                  ", lines=" + std::to_string(a.lineBoxes.size()) + "/" + std::to_string(b.lineBoxes.size()) + ")";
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
    {"order=3", "order", "3"},
    {"font-size=22px", "font-size", "22px"},
    {"writing-mode=vertical-rl", "writing-mode", "vertical-rl"},
    {"contain=size", "contain", "size"},
    {"content-visibility=hidden", "content-visibility", "hidden"},
    {"content-visibility=visible", "content-visibility", "visible"},
};

struct XorShift64 {
    uint64_t s;
    uint64_t next() {
        uint64_t x = s;
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        s = x;
        return x;
    }
    size_t idx(size_t n) { return static_cast<size_t>(next() % n); }
};

bool isTableInternal(const OracleNode* n) {
    return n->tag == "table" || n->tag == "tbody" || n->tag == "tr" || n->tag == "td" ||
           n->tag == "colgroup" || n->tag == "col" || n->tag == "caption";
}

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
            if (failures < 30) {
                tellFailure(scenario, diff);
            }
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
        {"flex_wrap_order", buildFlexWrapOrderTree},
        {"flex_column_wrap", buildFlexColumnWrapTree},
        {"flex_balance", buildFlexBalanceTree},
        {"flex_overflow", buildFlexOverflowTree},
        {"flex_percent_height", buildFlexPercentHeightTree},
        {"flex_ratio", buildFlexRatioTree},
        {"grid", buildGridTree},
        {"grid_advanced", buildGridAdvancedTree},
        {"grid_fitted", buildGridFittedTree},
        {"grid_spans", buildGridSpansTree},
        {"grid_auto_fit", buildGridAutoFitTree},
        {"grid_abs", buildGridAbsTree},
        {"grid_baseline", buildGridBaselineTree},
        {"float_clear", buildFloatClearTree},
        {"inline_clamp", buildInlineClampTree},
        {"abs_containing", buildAbsContainingBlockTree},
        {"abs_between_offsets", buildAbsBetweenOffsetsTree},
        {"fixed_in_transformed", buildFixedInTransformedTree},
        {"vertical_flows", buildVerticalFlowsTree},
        {"multicol", buildMulticolTree},
        {"table", buildTableTree},
        {"table_spans", buildTableSpansTree},
        {"contained", buildContainedTree},
        {"mixed_abs", buildMixedAbsTree},
        {"anchored", buildAnchoredTree},
    };

    // 1. Exhaustive single-step style & text mutations on every node of every fixture tree,
    //    by the ordinary block path and with every block run remembered (long_flow.h).
    for (const size_t threshold : {size_t{32}, size_t{1}}) {
    setLongFlowThreshold(threshold);
    for (const auto& fx : fixtures) {
        auto base = fx.build();
        std::vector<OracleNode*> baseNodes;
        collectNodes(base.get(), baseNodes);
        const size_t nodeCount = baseNodes.size();

        for (size_t ni = 0; ni < nodeCount; ++ni) {
            if (baseNodes[ni]->isText) {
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
                if (std::strcmp(mut.prop, "display") == 0 && isTableInternal(baseNodes[ni])) {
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
    }
    // (The threshold stays at 1 for the chains below; long lists put it back.)

    // 2. Multi-step chained mutations + structural child insert/remove + viewport resize.
    for (const auto& fx : fixtures) {
        auto tree = fx.build();
        layoutTree(tree.get(), vp, metrics);
        std::vector<OracleNode*> nodes;
        collectNodes(tree.get(), nodes);

        OracleNode* leaf = nodes.back()->isText && nodes.back()->parentNode ? nodes.back()->parentNode : nodes.back();
        leaf->style["padding-left"] = "20px";
        markDirty(leaf);
        verifyIncrementalMatchesFresh((std::string(fx.name) + "/chain_step1_pad").c_str(), *tree, vp);

        OracleNode* container = tree.get();
        auto extra = makeElem("dyn_child", "div", "block");
        extra->style["width"] = "110px";
        extra->style["height"] = "28px";
        extra->addChild(makeTextNode("dyn_txt", "inserted"));
        container->addChild(std::move(extra));
        markDirty(container);
        verifyIncrementalMatchesFresh((std::string(fx.name) + "/chain_step2_append").c_str(), *tree, vp);

        Viewport vpSmall{420.0f, 360.0f};
        verifyIncrementalMatchesFresh((std::string(fx.name) + "/chain_step3_vp_resize").c_str(), *tree, vpSmall);

        container->removeChildAt(container->ownedChildren.size() - 1);
        markDirty(container);
        verifyIncrementalMatchesFresh((std::string(fx.name) + "/chain_step4_remove").c_str(), *tree, vpSmall);

        tree->style["width"] = "520px";
        markDirty(tree.get());
        verifyIncrementalMatchesFresh((std::string(fx.name) + "/chain_step5_restore").c_str(), *tree, vp);
    }

    // 2B. Targeted incremental regressions: table, floats, flex-wrap, grid, abspos, inline-clamp, multicol.
    {
        // Table regressions
        auto tree = buildTableTree();
        layoutTree(tree.get(), vp, metrics);
        std::vector<OracleNode*> nodes;
        collectNodes(tree.get(), nodes);
        auto byId = [&](const char* id) -> OracleNode* {
            for (OracleNode* n : nodes) if (n->id == id) return n;
            return nullptr;
        };

        OracleNode* td01 = byId("td0_1");
        td01->style["padding-left"] = "14px";
        markDirty(td01);
        verifyIncrementalMatchesFresh("table_regress/valign_no_double_shift", *tree, vp);

        td01->style["height"] = "20px";
        markDirty(td01);
        verifyIncrementalMatchesFresh("table_regress/row_shrink_no_ratchet", *tree, vp);

        OracleNode* td02 = byId("td0_2");
        OracleNode* td12 = byId("td1_2");
        td02->style["display"] = "none";
        td12->style["display"] = "none";
        markDirty(td02);
        markDirty(td12);
        verifyIncrementalMatchesFresh("table_regress/excess_col_cleared", *tree, vp);

        for (const char* cid : {"td0_0", "td0_1", "td1_0", "td1_1"}) {
            OracleNode* c = byId(cid);
            c->style["display"] = "none";
            markDirty(c);
        }
        verifyIncrementalMatchesFresh("table_regress/all_cells_hidden_numCols0", *tree, vp);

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

    // Float/Clear targeted multi-step transitions
    {
        auto tree = buildFloatClearTree();
        layoutTree(tree.get(), vp, metrics);
        std::vector<OracleNode*> nodes;
        collectNodes(tree.get(), nodes);
        auto byId = [&](const char* id) -> OracleNode* {
            for (OracleNode* n : nodes) if (n->id == id) return n;
            return nullptr;
        };
        byId("fl_left1")->style["float"] = "right";
        markDirty(byId("fl_left1"));
        verifyIncrementalMatchesFresh("float_regress/flip_left_to_right", *tree, vp);

        byId("fl_left1")->style["float"] = "none";
        byId("fl_clear_l")->style["clear"] = "right";
        markDirty(byId("fl_left1"));
        markDirty(byId("fl_clear_l"));
        verifyIncrementalMatchesFresh("float_regress/unfloat_and_clear_right", *tree, vp);

        byId("fl_right1")->style["height"] = "180px";
        markDirty(byId("fl_right1"));
        verifyIncrementalMatchesFresh("float_regress/grow_right_float", *tree, vp);

        byId("fl_right1")->style["display"] = "none";
        markDirty(byId("fl_right1"));
        verifyIncrementalMatchesFresh("float_regress/hide_right_float", *tree, vp);
    }

    // Abspos containing-block height & position transitions
    {
        auto tree = buildAbsContainingBlockTree();
        layoutTree(tree.get(), vp, metrics);
        std::vector<OracleNode*> nodes;
        collectNodes(tree.get(), nodes);
        auto byId = [&](const char* id) -> OracleNode* {
            for (OracleNode* n : nodes) if (n->id == id) return n;
            return nullptr;
        };
        byId("abs_flow1")->style["height"] = "190px";
        markDirty(byId("abs_flow1"));
        verifyIncrementalMatchesFresh("abs_regress/inflow_grows_shifts_bottom_abs", *tree, vp);

        byId("abs_flow1")->style["height"] = "25px";
        markDirty(byId("abs_flow1"));
        verifyIncrementalMatchesFresh("abs_regress/inflow_shrinks_restores_bottom_abs", *tree, vp);

        tree->style["position"] = "static";
        markDirty(tree.get());
        verifyIncrementalMatchesFresh("abs_regress/cb_relative_to_static", *tree, vp);

        tree->style["position"] = "relative";
        markDirty(tree.get());
        verifyIncrementalMatchesFresh("abs_regress/cb_static_to_relative", *tree, vp);

        verifyIncrementalMatchesFresh("abs_regress/fixed_viewport_resize", *tree, Viewport{512.0f, 384.0f});
    }

    // Boxes held by an anchor: it moves, grows, goes and comes back, and the
    // box flips to the side it fits on, without itself being marked.
    {
        auto tree = buildAnchoredTree();
        std::vector<OracleNode*> nodes;
        collectNodes(tree.get(), nodes);
        auto byId = [&](const char* id) -> OracleNode* {
            for (OracleNode* n : nodes) if (n->id == id) return n;
            return nullptr;
        };
        const auto expectNear = [&](const char* what, float got, float want) {
            ++totalChecks;
            if (std::fabs(got - want) < 0.01f) return;
            tellFailure(what, "got " + std::to_string(got) + ", expected " + std::to_string(want));
            ++failures;
        };
        // The root's height is what its containing block's lower edge is.
        tree->style["height"] = "300px";
        OracleNode* menu = byId("anc_menu");
        menu->style["position-try-fallbacks"] = "flip-block";
        menu->style["height"] = "60px";
        verifyIncrementalMatchesFresh("anchor_regress/first", *tree, vp);
        // Content space of the root: its padding is above it.
        expectNear("anchor_regress/under", menu->box.contentRect.y, 90.0f + 30.0f + 4.0f);
        expectNear("anchor_regress/left", menu->box.contentRect.x, 120.0f);
        expectNear("anchor_regress/hangs_on_menu", byId("anc_badge")->box.contentRect.x,
                   120.0f + menu->box.contentRect.width);

        byId("anc_lead")->style["width"] = "170px";
        markDirty(byId("anc_lead"));
        verifyIncrementalMatchesFresh("anchor_regress/anchor_moves", *tree, vp);
        expectNear("anchor_regress/moved_left", menu->box.contentRect.x, 170.0f);

        byId("anc_button")->style["width"] = "260px";
        markDirty(byId("anc_button"));
        verifyIncrementalMatchesFresh("anchor_regress/anchor_grows", *tree, vp);
        expectNear("anchor_regress/grown", menu->box.contentRect.width, 260.0f);

        byId("anc_spacer")->style["height"] = "230px";
        markDirty(byId("anc_spacer"));
        verifyIncrementalMatchesFresh("anchor_regress/flips_above", *tree, vp);
        expectNear("anchor_regress/above", menu->box.contentRect.y, 230.0f - 4.0f - 60.0f);
        verifyIncrementalMatchesFresh("anchor_regress/flipped_and_clean", *tree, vp);

        byId("anc_spacer")->style["height"] = "40px";
        markDirty(byId("anc_spacer"));
        verifyIncrementalMatchesFresh("anchor_regress/flips_back", *tree, vp);
        expectNear("anchor_regress/under_again", menu->box.contentRect.y, 40.0f + 30.0f + 4.0f);

        byId("anc_button")->style["display"] = "none";
        markDirty(byId("anc_button"));
        verifyIncrementalMatchesFresh("anchor_regress/anchor_goes", *tree, vp);
        byId("anc_button")->style["display"] = "block";
        markDirty(byId("anc_button"));
        verifyIncrementalMatchesFresh("anchor_regress/anchor_returns", *tree, vp);

        for (const char* p : {"position-anchor", "position-try-fallbacks", "top", "left", "min-width"})
            menu->style.erase(p);
        markDirty(menu);
        verifyIncrementalMatchesFresh("anchor_regress/let_go", *tree, vp);
    }

    // Flex-wrap direction/justify/line-break transitions
    {
        auto tree = buildFlexWrapOrderTree();
        layoutTree(tree.get(), vp, metrics);
        tree->style["flex-direction"] = "row-reverse";
        markDirty(tree.get());
        verifyIncrementalMatchesFresh("flex_regress/row_reverse", *tree, vp);

        tree->style["flex-wrap"] = "wrap-reverse";
        tree->style["justify-content"] = "center";
        markDirty(tree.get());
        verifyIncrementalMatchesFresh("flex_regress/wrap_reverse_center", *tree, vp);

        tree->style["width"] = "260px";
        markDirty(tree.get());
        verifyIncrementalMatchesFresh("flex_regress/narrow_reflow_more_lines", *tree, vp);

        tree->style["width"] = "740px";
        markDirty(tree.get());
        verifyIncrementalMatchesFresh("flex_regress/widen_collapse_to_one_line", *tree, vp);
    }

    // Targeted regressions for the 3 bugs discovered by the expanded oracle:
    // (a) Grid stretched auto-width item with float:left (reuse & shrink consistency)
    // (b) Text node / padded element inside newly display:none ancestor (boxIsCleared)
    // (c) Translation-invariant hitBounds width on shifted flex items
    {
        // (a) Grid stretched item with float:left + sibling height change
        auto gtree = buildGridTree();
        layoutTree(gtree.get(), vp, metrics);
        std::vector<OracleNode*> gnodes;
        collectNodes(gtree.get(), gnodes);
        OracleNode* g0 = nullptr;
        OracleNode* g2 = nullptr;
        for (OracleNode* n : gnodes) {
            if (n->id == "g0") g0 = n;
            if (n->id == "g2") g2 = n;
        }
        g2->style["float"] = "left";
        markDirty(g2);
        verifyIncrementalMatchesFresh("grid_regress/stretch_float_first_pass", *gtree, vp);
        g0->style["height"] = "96px";
        markDirty(g0);
        verifyIncrementalMatchesFresh("grid_regress/stretch_float_sibling_grows", *gtree, vp);
        g0->style["height"] = "20px";
        markDirty(g0);
        verifyIncrementalMatchesFresh("grid_regress/stretch_float_sibling_shrinks", *gtree, vp);

        // (a2) MAJOR-1 regression: shrinking a previously stretched grid item with a %-height child
        //      must enter layoutNode with indefinite height (0), not stale ch!
        auto pctGrid = makeElem("pg_root", "div", "grid");
        pctGrid->style["width"] = "200px";
        pctGrid->style["grid-template-columns"] = "100px 100px";
        auto pg0 = makeElem("pg0", "div", "block");
        pg0->style["height"] = "100px";
        OracleNode* pg0Ptr = pg0.get();
        auto pg1 = makeElem("pg1", "div", "block");
        auto cFixed = makeElem("pg_fixed", "div", "block");
        cFixed->style["height"] = "40px";
        auto cPct = makeElem("pg_pct", "div", "block");
        cPct->style["height"] = "50%";
        pg1->addChild(std::move(cFixed));
        pg1->addChild(std::move(cPct));
        pctGrid->addChild(std::move(pg0));
        pctGrid->addChild(std::move(pg1));
        layoutTree(pctGrid.get(), vp, metrics);
        pg0Ptr->style["height"] = "40px";
        markDirty(pg0Ptr);
        verifyIncrementalMatchesFresh("grid_regress/stretch_shrink_pct_child_indefinite", *pctGrid, vp);

        // (a3) MAJOR-2 regression: shrinking a previously stretched empty padded grid item to ch == 0
        //      must NOT stay stuck at old stretched height!
        auto padGrid = makeElem("pdg_root", "div", "grid");
        padGrid->style["width"] = "200px";
        padGrid->style["grid-template-columns"] = "100px 100px";
        auto pdg0 = makeElem("pdg0", "div", "block");
        pdg0->style["height"] = "80px";
        OracleNode* pdg0Ptr = pdg0.get();
        auto pdg1 = makeElem("pdg1", "div", "block");
        pdg1->style["padding-top"] = "10px";
        pdg1->style["padding-bottom"] = "10px";
        padGrid->addChild(std::move(pdg0));
        padGrid->addChild(std::move(pdg1));
        layoutTree(padGrid.get(), vp, metrics);
        pdg0Ptr->style["height"] = "20px";
        markDirty(pdg0Ptr);
        verifyIncrementalMatchesFresh("grid_regress/stretch_shrink_empty_padded_ch0", *padGrid, vp);

        // (a4) A grid that becomes a block, and a grid again: its absolute
        //      boxes leave their grid areas for the padding box, and return.
        auto atree = buildGridAbsTree();
        layoutTree(atree.get(), vp, metrics);
        for (const char* display : {"block", "grid"}) {
            atree->style["display"] = display;
            markDirty(atree.get());
            verifyIncrementalMatchesFresh((std::string("grid_regress/abs_in_") + display).c_str(), *atree, vp);
        }

        // (b) Empty text node + padded child under ancestor toggled to display:none
        auto mtree = buildMixedAbsTree();
        layoutTree(mtree.get(), vp, metrics);
        std::vector<OracleNode*> mnodes;
        collectNodes(mtree.get(), mnodes);
        OracleNode* c1 = nullptr;
        OracleNode* ct1 = nullptr;
        for (OracleNode* n : mnodes) {
            if (n->id == "c1") c1 = n;
            if (n->id == "ct1") ct1 = n;
        }
        ct1->text = "";
        markDirty(c1);
        verifyIncrementalMatchesFresh("hidden_regress/empty_text_visible", *mtree, vp);
        c1->style["display"] = "none";
        markDirty(c1);
        verifyIncrementalMatchesFresh("hidden_regress/clear_hitbounds_on_hide", *mtree, vp);

        // (c) Flex item with fractional width shifted horizontally keeps bit-exact hitBounds.w
        auto ftree = makeElem("hb_root", "div", "flex");
        ftree->style["width"] = "500px";
        auto a = makeElem("hb_a", "div", "block");
        a->style["flex-grow"] = "1";
        a->style["height"] = "30px";
        auto b = makeElem("hb_b", "div", "block");
        b->style["flex-grow"] = "2";
        b->style["height"] = "30px";
        auto c = makeElem("hb_c", "div", "block");
        c->style["flex-grow"] = "10";
        c->style["height"] = "30px";
        OracleNode* aPtr = a.get();
        ftree->addChild(std::move(a));
        ftree->addChild(std::move(b));
        ftree->addChild(std::move(c));
        layoutTree(ftree.get(), vp, metrics);
        aPtr->style["margin-left"] = "73px";
        markDirty(aPtr);
        verifyIncrementalMatchesFresh("hitbounds_regress/translation_invariant_width", *ftree, vp);
    }

    // 2C. Seeded deterministic multi-step randomized fuzzer across all fixtures.
    {
        XorShift64 rng{0x5EED2025A5A51234ULL};
        const size_t numFixtures = sizeof(fixtures) / sizeof(fixtures[0]);
        const char* widths[] = {"80px", "160px", "260px", "40%", "auto"};
        const char* heights[] = {"20px", "64px", "120px", "auto"};
        const char* pads[] = {"0", "8px", "18px"};
        const char* floats[] = {"none", "left", "right"};
        const char* clears[] = {"none", "left", "right", "both"};
        const char* orders[] = {"-2", "0", "1", "3"};
        const char* texts[] = {"s", "medium text", "very long text string forcing multiple wrapped lines in narrow containers", ""};

        for (size_t trial = 0; trial < 10 * numFixtures; ++trial) {
            const auto& fx = fixtures[trial % numFixtures];
            auto tree = fx.build();
            Viewport curVp = vp;
            layoutTree(tree.get(), curVp, metrics);

            for (int step = 0; step < 5; ++step) {
                std::vector<OracleNode*> nodes;
                collectNodes(tree.get(), nodes);
                OracleNode* target = nodes[rng.idx(nodes.size())];
                const uint64_t act = rng.next() % 10;
                if (target->isText) {
                    target->text = texts[rng.idx(4)];
                    markDirty(target->parentNode ? target->parentNode : target);
                } else if (act == 0) {
                    target->style["width"] = widths[rng.idx(5)];
                    markDirty(target);
                } else if (act == 1) {
                    target->style["height"] = heights[rng.idx(4)];
                    markDirty(target);
                } else if (act == 2) {
                    target->style["padding-left"] = pads[rng.idx(3)];
                    target->style["margin-top"] = pads[rng.idx(3)];
                    markDirty(target);
                } else if (act == 3 && !isTableInternal(target) && target != tree.get()) {
                    target->style["display"] = (target->style["display"] == "none") ? "block" : "none";
                    markDirty(target);
                } else if (act == 4 && !isTableInternal(target) && target != tree.get()) {
                    target->style["float"] = floats[rng.idx(3)];
                    markDirty(target);
                } else if (act == 5 && !isTableInternal(target)) {
                    target->style["clear"] = clears[rng.idx(4)];
                    markDirty(target);
                } else if (act == 6) {
                    target->style["order"] = orders[rng.idx(4)];
                    markDirty(target);
                } else if (act == 7) {
                    curVp = Viewport{320.0f + static_cast<float>((rng.next() % 6) * 100),
                                     280.0f + static_cast<float>((rng.next() % 5) * 90)};
                } else if (act == 8 && !isTableInternal(target)) {
                    auto extra = makeElem("fz_" + std::to_string(trial) + "_" + std::to_string(step), "div", "block");
                    extra->style["width"] = widths[rng.idx(5)];
                    extra->style["height"] = heights[rng.idx(4)];
                    extra->addChild(makeTextNode("fzt_" + std::to_string(trial) + "_" + std::to_string(step),
                                                 texts[rng.idx(4)]));
                    target->addChild(std::move(extra));
                    markDirty(target);
                } else {
                    target->style["font-size"] = (rng.next() & 1) ? "12px" : "24px";
                    markDirty(target);
                }
                const std::string tag = "fuzz/" + std::string(fx.name) + "/t" +
                                        std::to_string(trial) + "_s" + std::to_string(step);
                verifyIncrementalMatchesFresh(tag.c_str(), *tree, curVp);
            }
        }
    }

    // 2D. Long lists, against fresh layouts by either path.
    checkLongLists(
        metrics,
        [&](const std::string& scenario, const OracleNode& root, const OracleNode& fresh) {
            std::string diff;
            ++totalChecks;
            if (compareTreesExact(root, fresh, diff)) return;
            if (failures < 30) tellFailure(scenario, diff);
            ++failures;
        },
        [&](const std::string& what, bool ok) {
            ++totalChecks;
            if (ok) return;
            if (failures < 30) tellFailure("long_list", what);
            ++failures;
        });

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
            tellFailure("negative", "missing b1a in negative oracle test");
            ++failures;
        } else {
            b1a->style["width"] = "333px"; // deliberately omit markDirty(b1a)!
            layoutTree(tree.get(), vp, metrics);
            auto fresh = tree->cloneFresh();
            layoutTree(fresh.get(), vp, metrics);
            std::string diff;
            if (compareTreesExact(*tree, *fresh, diff)) {
                tellFailure("negative", "negative oracle did NOT detect stale dirty bit!");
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
