#pragma once
// Long lists for the incremental oracle: every change to one is laid out along
// the memo (layout/long_flow.h) and compared with two fresh layouts of the same
// tree, one that also takes the long path and one that takes layoutBlock()'s.

#include "incremental_oracle_fixtures.h"
#include "layout/layout_stats.h"
#include "layout/long_flow.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace htmlayout_oracle {

// One row, of a sort that goes by its number.
inline std::unique_ptr<OracleNode> makeListRow(int i) {
    const std::string n = std::to_string(i);
    auto row = makeElem("row" + n, "div", "block");
    switch (i % 12) {
    case 0:   // a flex row
        row->style["display"] = "flex";
        row->style["height"] = "28px";
        for (int k = 0; k < 3; ++k) {
            auto cell = makeElem("cell" + n + "_" + std::to_string(k), "span", "block");
            cell->addChild(makeTextNode("ct" + n + "_" + std::to_string(k), "cell " + n));
            row->addChild(std::move(cell));
        }
        break;
    case 1:   // margins that collapse with the neighbours'
        row->style["margin-top"] = "12px";
        row->style["margin-bottom"] = "20px";
        row->addChild(makeTextNode("t" + n, "margins"));
        break;
    case 2:   // a margin that comes out of its child, against a negative one
        row->style["margin-top"] = "-4px";
        {
            auto inner = makeElem("inner" + n, "div", "block");
            inner->style["margin-top"] = "16px";
            inner->style["margin-bottom"] = "8px";
            inner->style["height"] = "10px";
            row->addChild(std::move(inner));
        }
        break;
    case 3:   // wrapped text beside inline children
        row->style["width"] = "50%";
        row->addChild(makeTextNode("t" + n, "text long enough to be wrapped on to a second line or a third"));
        {
            auto sp = makeElem("sp" + n, "span", "inline");
            sp->addChild(makeTextNode("spt" + n, "inline"));
            row->addChild(std::move(sp));
        }
        break;
    case 4:   // empty: its margins collapse through
        row->style["margin-top"] = "6px";
        row->style["margin-bottom"] = "10px";
        break;
    case 5:
        row->style["display"] = "none";
        row->addChild(makeTextNode("t" + n, "hidden"));
        break;
    case 6:   // percentages, a border, a fixed height
        row->style["width"] = "25%";
        row->style["height"] = "24px";
        row->style["padding-top"] = "5%";
        row->style["border-top-width"] = "2px";
        row->style["border-top-style"] = "solid";
        break;
    case 7:   // relative, holding an absolute box
        row->style["position"] = "relative";
        row->style["top"] = "3px";
        row->style["left"] = "5px";
        row->style["height"] = "20px";
        {
            auto abs = makeElem("abs" + n, "div", "block");
            abs->style["position"] = "absolute";
            abs->style["right"] = "0";
            abs->style["width"] = "30px";
            abs->style["height"] = "40px";
            row->addChild(std::move(abs));
        }
        break;
    case 8:   // a float kept in by its own formatting context, and a scroller
        row->style["overflow"] = "auto";
        row->style["height"] = "32px";
        {
            auto fl = makeElem("fl" + n, "div", "block");
            fl->style["float"] = "left";
            fl->style["width"] = "48px";
            fl->style["height"] = "64px";
            row->addChild(std::move(fl));
            row->addChild(makeTextNode("t" + n, "beside a float"));
        }
        break;
    case 9:   // wider than the list
        row->style["width"] = "900px";
        row->style["height"] = "12px";
        break;
    default:
        row->addChild(makeTextNode("t" + n, "row " + n));
        break;
    }
    return row;
}

struct LongList {
    std::unique_ptr<OracleNode> root;
    OracleNode* list = nullptr;
    OracleNode* after = nullptr;

    OracleNode* row(size_t i) const { return list->ownedChildren[i].get(); }
};

// root > [before, scroller >] list > rows, then a box after it.
inline LongList buildLongList(int rows, bool scroller, bool blanks) {
    LongList out;
    out.root = makeElem("ll_root", "div", "block");
    out.root->style["width"] = "600px";
    auto before = makeElem("ll_before", "div", "block");
    before->style["height"] = "14px";
    before->style["margin-bottom"] = "8px";
    out.root->addChild(std::move(before));

    auto list = makeElem("ll_list", "div", "block");
    for (int i = 0; i < rows; ++i) {
        list->addChild(makeListRow(i));
        if (blanks) list->addChild(makeTextNode("ws" + std::to_string(i), "\n  "));
    }
    out.list = list.get();
    if (scroller) {
        auto sc = makeElem("ll_scroller", "div", "block");
        sc->style["overflow"] = "auto";
        sc->style["height"] = "300px";
        sc->addChild(std::move(list));
        out.root->addChild(std::move(sc));
    } else {
        out.root->addChild(std::move(list));
    }
    auto after = makeElem("ll_after", "div", "block");
    after->style["margin-top"] = "6px";
    after->style["height"] = "18px";
    out.after = out.root->addChild(std::move(after));
    return out;
}

// `compare(scenario, incremental, fresh)` compares two laid out trees;
// `expect(scenario, ok)` takes any other finding.
template <class Compare, class Expect>
void checkLongLists(TextMetrics& metrics, Compare&& compare, Expect&& expect) {
    constexpr size_t kLong = 8;
    constexpr size_t kNever = std::numeric_limits<size_t>::max();
    constexpr int kRows = 100;   // more than one chunk of the memo

    const auto check = [&](const std::string& what, OracleNode& root, Viewport vp) {
        setLongFlowThreshold(kLong);
        layoutTree(&root, vp, metrics);
        auto sameWay = root.cloneFresh();
        layoutTree(sameWay.get(), vp, metrics);
        setLongFlowThreshold(kNever);
        auto ordinary = root.cloneFresh();
        layoutTree(ordinary.get(), vp, metrics);
        setLongFlowThreshold(kLong);
        compare(what + " (fresh)", root, *sameWay);
        compare(what + " (ordinary path)", root, *ordinary);
        // The same box under the same point, whichever way the children were found.
        for (float y = 3.0f; y < 2600.0f; y += 97.0f) {
            for (float x : {4.0f, 210.0f, 590.0f}) {
                const auto* a = static_cast<const OracleNode*>(hitTest(&root, x, y));
                const auto* b = static_cast<const OracleNode*>(hitTest(ordinary.get(), x, y));
                if ((a ? a->id : "") != (b ? b->id : "")) {
                    expect(what + " hit at " + std::to_string(x) + "," + std::to_string(y) + ": " +
                               (a ? a->id : "nothing") + ", expected " + (b ? b->id : "nothing"),
                           false);
                    return;
                }
            }
        }
        expect(what + " hits", true);
    };

    const Viewport vp{800.0f, 600.0f};
    for (const bool scroller : {false, true}) {
        {
            const bool blanks = scroller;
            const std::string name = std::string("long_list") + (scroller ? "_scroller" : "") + (blanks ? "_blanks" : "");
            LongList l = buildLongList(kRows, scroller, blanks);
            const size_t stride = blanks ? 2 : 1;
            const auto row = [&](size_t i) { return l.row(i * stride); };
            const auto set = [&](OracleNode* n, const char* prop, const char* value) {
                n->style[prop] = value;
                markDirty(n);
            };
            check(name + "/first", *l.root, vp);
            check(name + "/unchanged", *l.root, vp);

            // Each sort of row, at the head and near the tail.
            for (size_t base : {size_t{0}, size_t{84}}) {
                for (size_t k = 0; k < 12; ++k) {
                    OracleNode* r = row(base + k);
                    const std::string at = name + "/row" + std::to_string(base + k);
                    const std::string display = r->style["display"];
                    set(r, "display", display == "none" ? "block" : "none");
                    check(at + "/display", *l.root, vp);
                    set(r, "display", display.c_str());
                    check(at + "/display_back", *l.root, vp);
                    const std::string margin = r->style["margin-top"];
                    set(r, "margin-top", "30px");
                    check(at + "/margin", *l.root, vp);
                    set(r, "margin-top", margin.c_str());
                    check(at + "/margin_back", *l.root, vp);
                    set(r, "padding-left", "9px");
                    check(at + "/padding", *l.root, vp);
                    if (!r->ownedChildren.empty() && r->ownedChildren[0]->isText) {
                        r->ownedChildren[0]->text = "another text, long enough that a narrow row has to wrap it";
                        markDirty(r);
                        check(at + "/text", *l.root, vp);
                    }
                }
            }

            // Several at once, and out of order.
            set(row(95), "height", "50px");
            set(row(3), "height", "44px");
            set(row(70), "display", "none");
            set(row(3), "margin-bottom", "11px");
            check(name + "/several", *l.root, vp);

            // Into and out of the flow, and into what the long path declines.
            for (const char* pos : {"absolute", "relative", "fixed", "static"}) {
                set(row(82), "position", pos);
                check(name + "/position_" + pos, *l.root, vp);
            }
            for (const char* flt : {"left", "none"}) {
                set(row(22), "float", flt);
                check(name + "/float_" + flt, *l.root, vp);
            }
            for (const char* display : {"inline", "contents", "inline-block", "block"}) {
                set(row(34), "display", display);
                check(name + "/display_" + display, *l.root, vp);
            }
            for (const char* clear : {"both", "none"}) {
                set(row(46), "clear", clear);
                check(name + "/clear_" + clear, *l.root, vp);
            }

            // The child list.
            l.list->removeChildAt(20 * stride);
            markDirty(l.list);
            check(name + "/removed", *l.root, vp);
            l.list->removeChildAt(0);
            l.list->addChild(makeListRow(301));
            set(l.row(l.list->ownedChildren.size() - 1), "margin-bottom", "26px");
            markDirty(l.list);
            check(name + "/removed_first_appended", *l.root, vp);

            // What the rows are laid out in.
            check(name + "/viewport", *l.root, Viewport{420.0f, 360.0f});
            set(l.root.get(), "width", "360px");
            check(name + "/narrower", *l.root, vp);
            set(l.list, "padding-top", "7px");
            check(name + "/list_padding", *l.root, vp);
            set(l.list, "position", "relative");
            check(name + "/list_relative", *l.root, vp);
            set(l.list, "display", "flex");
            check(name + "/list_flex", *l.root, vp);
            set(l.list, "display", "none");
            check(name + "/list_hidden", *l.root, vp);
            set(row(60), "height", "70px");
            check(name + "/changed_while_hidden", *l.root, vp);
            set(l.list, "display", "block");
            check(name + "/list_shown", *l.root, vp);
            markSubtreeDirty(l.root.get());
            check(name + "/all_dirty", *l.root, vp);
            markSubtreeDirty(row(12));
            check(name + "/row_dirty_alone", *l.root, vp);
        }
    }

    // Chains of random changes.
    uint64_t seed = 0x1157F10E5EED0001ULL;
    const auto next = [&seed](size_t n) {
        seed ^= seed << 13;
        seed ^= seed >> 7;
        seed ^= seed << 17;
        return static_cast<size_t>(seed % n);
    };
    const char* sizes[] = {"0", "9px", "33px", "-6px", "4%"};
    const char* heights[] = {"auto", "0", "17px", "50%"};
    const char* displays[] = {"block", "none", "flex", "block", "none", "inline-block"};
    const char* positions[] = {"static", "static", "relative", "absolute", "sticky"};
    for (int trial = 0; trial < 12; ++trial) {
        LongList l = buildLongList(90, trial % 2 == 1, trial % 3 == 2);
        check("long_list_random/first", *l.root, vp);
        for (int s = 0; s < 16; ++s) {
            for (size_t changes = 1 + next(3); changes-- > 0;) {
                const size_t at = next(l.list->ownedChildren.size());
                OracleNode* r = l.row(at);
                const size_t act = next(9);
                if (act == 0) {
                    l.list->removeChildAt(at);
                    markDirty(l.list);
                    continue;
                }
                if (act == 1) {
                    l.list->addChild(makeListRow(static_cast<int>(400 + trial * 100 + s * 4 + changes)));
                    markDirty(l.list);
                    continue;
                }
                if (r->isText) continue;
                if (act <= 3) r->style["display"] = displays[next(6)];
                else if (act == 4) r->style["margin-top"] = sizes[next(5)];
                else if (act == 5) r->style["margin-bottom"] = sizes[next(5)];
                else if (act == 6) r->style["height"] = heights[next(4)];
                else if (act == 7) r->style["position"] = positions[next(5)];
                else if (r->ownedChildren.size() == 1 && r->ownedChildren[0]->isText)
                    r->ownedChildren[0]->text = next(2) ? "short" : "a text that is a good deal longer than it was before";
                markDirty(r);
            }
            check("long_list_random/t" + std::to_string(trial) + "_s" + std::to_string(s), *l.root, vp);
        }
    }

    // And what one change costs: the row, not the list.
    {
        auto root = makeElem("ll_count", "div", "block");
        root->style["width"] = "600px";
        for (int i = 0; i < 2000; ++i) root->addChild(makeListRow(12 * i));
        layoutTree(root.get(), vp, metrics);
        OracleNode* r = root->ownedChildren[1000].get();
        r->ownedChildren[0]->ownedChildren[0]->text = "changed";
        markDirty(r->ownedChildren[0].get());
        layoutTree(root.get(), vp, metrics);
        const LayoutStats text = lastLayoutStats();
        expect("long_list_work/text lays out " + std::to_string(text.laidOut) + ", steps " +
                   std::to_string(text.flowSteps) + ", bounds " + std::to_string(text.flowBounds),
               text.laidOut < 12 && text.flowSteps < 4 && text.flowBounds < 4);
        r->style["display"] = "none";
        markDirty(r);
        layoutTree(root.get(), vp, metrics);
        const LayoutStats hide = lastLayoutStats();
        expect("long_list_work/hide lays out " + std::to_string(hide.laidOut) + ", steps " +
                   std::to_string(hide.flowSteps),
               hide.laidOut < 12 && hide.flowSteps <= 1000);
    }
    setLongFlowThreshold(32);
}

}  // namespace htmlayout_oracle
