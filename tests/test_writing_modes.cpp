// Boxes in vertical writing modes: where blocks stack, what a box among lines
// that cross its own measures, flex lines, absolute boxes and text.

#include "test_writing_modes.h"
#include "test_helpers.h"
#include "layout/box.h"
#include "layout/formatting_context.h"
#include <cmath>
#include <string>
#include <utility>
#include <vector>

using namespace htmlayout::layout;
using namespace htmlayout::css;

namespace {

using Styles = std::vector<std::pair<const char*, const char*>>;

struct WNode : public LayoutNode {
    WNode* parentNode = nullptr;
    std::vector<LayoutNode*> childNodes;
    ComputedStyle style_;
    std::string text;

    // (No cascade here: a node's writing mode is what it is given.)
    explicit WNode(const char* mode, const Styles& styles = {}) {
        style_["display"] = "block";
        style_["position"] = "static";
        for (const char* p : {"width", "height", "min-width", "min-height", "left", "right", "top", "bottom"})
            style_[p] = "auto";
        style_["max-width"] = "none";
        style_["max-height"] = "none";
        for (const char* s : {"top", "right", "bottom", "left"}) {
            const std::string side = s;
            style_["margin-" + side] = "0";
            style_["padding-" + side] = "0";
            style_["border-" + side + "-width"] = "0";
            style_["border-" + side + "-style"] = "none";
        }
        style_["direction"] = "ltr";
        style_["font-size"] = "16px";
        style_["writing-mode"] = mode;
        for (const auto& [name, value] : styles) style_[name] = value;
    }

    std::string_view tagName() const override { return "div"; }
    bool isTextNode() const override { return !text.empty(); }
    std::string_view textContent() const override { return text; }
    LayoutNode* parent() const override { return parentNode; }
    std::span<LayoutNode* const> children() const override { return childNodes; }
    const ComputedStyle& computedStyle() const override { return style_; }
    WNode& add(WNode& c) {
        c.parentNode = this;
        childNodes.push_back(&c);
        return *this;
    }
};

struct WMetrics : public TextMetrics {
    float measureWidth(std::string_view t, std::string_view, float, std::string_view) override {
        return static_cast<float>(t.size()) * 10.0f;
    }
    float lineHeight(std::string_view, float, std::string_view) override { return 20.0f; }
};

void lay(WNode& root) {
    WMetrics metrics;
    layoutTree(&root, Viewport{800.0f, 600.0f}, metrics);
}

bool near(float a, float b) { return std::abs(a - b) < 0.05f; }

// The border box of `n` in its parent's content box.
void checkBox(const std::string& what, const WNode& n, const Rect& want) {
    const LayoutBox& b = n.box;
    const Rect got{b.contentRect.x - b.padding.left - b.border.left, b.contentRect.y - b.padding.top - b.border.top,
                   b.fullWidth(), b.fullHeight()};
    const bool ok = near(got.x, want.x) && near(got.y, want.y) && near(got.width, want.width) && near(got.height, want.height);
    const auto str = [](const Rect& r) {
        return std::to_string(r.x) + "," + std::to_string(r.y) + " " + std::to_string(r.width) + "x" + std::to_string(r.height);
    };
    check(ok, (what + (ok ? "" : ": " + str(got) + ", not " + str(want))).c_str());
}

void testBlocks() {
    printf("--- writing modes: blocks ---\n");
    struct Case { const char* mode; const char* margin; Rect a, b, c; };
    for (const Case& k : {Case{"vertical-rl", "margin-right", {170, 0, 30, 40}, {110, 0, 50, 100}, {90, 0, 20, 25}},
                          Case{"vertical-lr", "margin-left", {0, 0, 30, 40}, {40, 0, 50, 100}, {90, 0, 20, 25}},
                          Case{"sideways-lr", "margin-left", {0, 60, 30, 40}, {40, 0, 50, 100}, {90, 75, 20, 25}}}) {
        const std::string mode = k.mode;
        WNode root("horizontal-tb"), after("horizontal-tb", {{"height", "10px"}});
        WNode v(k.mode, {{"width", "200px"}, {"height", "100px"}});
        WNode a(k.mode, {{"width", "30px"}, {"height", "40px"}});
        WNode b(k.mode, {{"width", "50px"}, {k.margin, "10px"}});
        WNode c(k.mode, {{"width", "20px"}, {"height", "25%"}});
        v.add(a).add(b).add(c);
        root.add(v).add(after);
        lay(root);
        checkBox(mode + ": the container", v, {0, 0, 200, 100});
        checkBox(mode + ": the first block", a, k.a);
        checkBox(mode + ": one that fills the line", b, k.b);
        checkBox(mode + ": a percentage", c, k.c);
        checkBox(mode + ": what follows it", after, {0, 100, 800, 10});

        lay(root);
        checkBox(mode + ": laid out again, unchanged", b, k.b);
        a.style_["height"] = "60px";
        markDirty(&a);
        lay(root);
        checkBox(mode + ": beside one that changed", b, k.b);
        checkBox(mode + ": one that changed", a, {k.a.x, mode == "sideways-lr" ? 40.0f : 0.0f, 30, 60});
    }
}

void testCrossing() {
    printf("--- writing modes: lines that cross the parent's ---\n");
    {
        // As wide as its blocks; and when that grows, the first moves right.
        WNode root("horizontal-tb"), v("vertical-rl", {{"height", "100px"}});
        WNode row("horizontal-tb", {{"display", "inline-block"}});
        WNode a("vertical-rl", {{"width", "30px"}}), b("vertical-rl", {{"width", "50px"}});
        v.add(a).add(b);
        row.add(v);
        root.add(row);
        lay(root);
        checkBox("shrink-to-fit round vertical blocks", row, {0, 0, 80, 100});
        checkBox("the first at the right", a, {50, 0, 30, 100});
        b.style_["width"] = "70px";
        markDirty(&b);
        lay(root);
        checkBox("grown", row, {0, 0, 100, 100});
        checkBox("the first, moved by it", a, {70, 0, 30, 100});
    }
    {
        WNode root("horizontal-tb"), v("vertical-rl", {{"width", "200px"}, {"height", "100px"}});
        WNode h("horizontal-tb", {{"height", "20px"}}), inner("horizontal-tb", {{"width", "30px"}, {"height", "5px"}});
        h.add(inner);
        v.add(h);
        root.add(v);
        lay(root);
        checkBox("a horizontal block in a vertical one", h, {170, 0, 30, 20});
        checkBox("what is in it", inner, {0, 0, 30, 5});
    }
}

void testFlex() {
    printf("--- writing modes: flex ---\n");
    WNode root("horizontal-tb"), v("vertical-rl", {{"display", "flex"}, {"width", "200px"}, {"height", "100px"}});
    WNode a("vertical-rl", {{"width", "20px"}, {"height", "30px"}});
    WNode b("vertical-rl", {{"height", "10px"}, {"flex-grow", "1"}});
    v.add(a).add(b);
    root.add(v);
    lay(root);
    checkBox("a row runs down", a, {180, 0, 20, 30});
    checkBox("and grows and stretches so", b, {0, 30, 200, 70});
}

void testAbsolute() {
    printf("--- writing modes: absolute boxes ---\n");
    WNode root("horizontal-tb");
    WNode v("vertical-rl", {{"position", "relative"}, {"width", "200px"}, {"height", "100px"}});
    WNode a("vertical-rl", {{"width", "30px"}});
    WNode placed("vertical-rl", {{"position", "absolute"}, {"top", "10px"}, {"right", "20px"}, {"width", "30px"}, {"height", "40px"}});
    WNode still("vertical-rl", {{"position", "absolute"}, {"width", "20px"}, {"height", "15px"}});
    WNode filling("vertical-rl", {{"position", "absolute"}, {"top", "10px"}, {"right", "10px"}, {"bottom", "10px"}, {"left", "10px"}});
    WNode within("vertical-rl", {{"width", "25px"}});
    filling.add(within);
    v.add(a).add(placed).add(still).add(filling);
    root.add(v);
    for (int pass = 0; pass < 2; ++pass) {
        const std::string again = pass ? ", again" : "";
        lay(root);
        checkBox("by its offsets" + again, placed, {150, 10, 30, 40});
        checkBox("at its static position" + again, still, {150, 0, 20, 15});
        checkBox("between four offsets" + again, filling, {10, 10, 180, 80});
        checkBox("a block in it" + again, within, {155, 0, 25, 80});
    }
}

void testText() {
    printf("--- writing modes: text ---\n");
    WNode root("horizontal-tb"), row("horizontal-tb", {{"display", "inline-block"}});
    WNode v("vertical-rl", {{"height", "50px"}}), t("vertical-rl");
    t.text = "aaaa bbbb cccc";
    v.add(t);
    row.add(v);
    root.add(row);
    lay(root);
    checkBox("three lines of 20, one a word", v, {0, 0, 60, 50});
    const auto& runs = t.box.textRuns;
    check(t.box.textFlow == 1 && runs.size() >= 3, "its runs go down");
    if (runs.size() >= 3) {
        check(near(runs.front().y, 0) && near(runs.front().height, 40) && runs.front().x >= 39.95f, "the first line is at the right");
        check(runs.back().x < 20.0f, "the last at the left");
    }
}

} // namespace

void testWritingModes() {
    testBlocks();
    testCrossing();
    testFlex();
    testAbsolute();
    testText();
}
