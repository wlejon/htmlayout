// Absolute and fixed boxes between their offsets: which offset gives way, auto
// margins, min/max sizes, self-alignment, tables, and what a fixed box is
// placed against.

#include "test_position.h"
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

struct PNode : public LayoutNode {
    PNode* parentNode = nullptr;
    std::vector<LayoutNode*> childNodes;
    ComputedStyle style_;

    PNode() {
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
        style_["border-spacing"] = "0";
        style_["direction"] = "ltr";
        style_["font-size"] = "16px";
    }
    void set(const Styles& styles) {
        for (const auto& [name, value] : styles) {
            const std::string n = name;
            if (n == "inset" || n == "margin") {
                for (const char* s : {"top", "right", "bottom", "left"}) style_[n == "margin" ? n + "-" + s : std::string(s)] = value;
            } else {
                style_[n] = value;
            }
        }
    }

    std::string_view tagName() const override { return "div"; }
    bool isTextNode() const override { return false; }
    std::string_view textContent() const override { return {}; }
    LayoutNode* parent() const override { return parentNode; }
    std::span<LayoutNode* const> children() const override { return childNodes; }
    const ComputedStyle& computedStyle() const override { return style_; }
    void addChild(PNode* c) {
        c->parentNode = this;
        childNodes.push_back(c);
    }
};

struct PMetrics : public TextMetrics {
    float measureWidth(std::string_view t, std::string_view, float, std::string_view) override {
        return static_cast<float>(t.size()) * 10.0f;
    }
    float lineHeight(std::string_view, float, std::string_view) override { return 20.0f; }
};

bool near(float a, float b) { return std::abs(a - b) < 0.05f; }

// The border box of `n` in its parent's content box.
Rect borderBox(const PNode& n) {
    const LayoutBox& b = n.box;
    return {b.contentRect.x - b.padding.left - b.border.left, b.contentRect.y - b.padding.top - b.border.top,
            b.fullWidth(), b.fullHeight()};
}

void checkRect(const std::string& what, const Rect& got, const Rect& want) {
    const bool ok = near(got.x, want.x) && near(got.y, want.y) && near(got.width, want.width) && near(got.height, want.height);
    const auto text = [](const Rect& r) {
        return std::to_string(r.x) + "," + std::to_string(r.y) + " " + std::to_string(r.width) + "x" + std::to_string(r.height);
    };
    check(ok, (what + (ok ? "" : ": " + text(got) + ", not " + text(want))).c_str());
}

// An absolute box, holding a block of `content` unless that is 0, in a square
// relative container of this size.
Rect placeIn(const char* side, const char* direction, const Styles& styles, const char* contentW = nullptr,
             const char* contentH = nullptr) {
    PNode root, block, box, inner;
    block.set({{"position", "relative"}, {"width", side}, {"height", side}, {"direction", direction}});
    box.set({{"position", "absolute"}, {"direction", direction}});
    box.set(styles);
    if (contentW) {
        inner.set({{"width", contentW}, {"height", contentH}});
        box.addChild(&inner);
    }
    block.addChild(&box);
    root.addChild(&block);
    PMetrics metrics;
    layoutTree(&root, Viewport{800.0f, 600.0f}, metrics);
    return borderBox(box);
}

// The numbers of wpt css-position/position-absolute-with-negative-sized-imcb.
void testOffsetsPastEachOther() {
    printf("--- position: offsets that leave less than nothing ---\n");
    const Styles fixedSize = {{"margin", "auto"}, {"width", "18px"}, {"height", "18px"}};
    struct Case { const char* inset; float x, xRtl, y; };
    for (const Case& c : {Case{"0px", 1, 1, 1}, Case{"8px", 8, -6, 1}, Case{"12px", 12, -10, 3}, Case{"18px", 18, -16, 9}}) {
        Styles s = fixedSize;
        s.push_back({"inset", c.inset});
        checkRect(std::string("auto margins, inset ") + c.inset, placeIn("20px", "ltr", s), {c.x, c.y, 18, 18});
        checkRect(std::string("auto margins, rtl, inset ") + c.inset, placeIn("20px", "rtl", s), {c.xRtl, c.y, 18, 18});
    }

    const Styles stretched = {{"inset", "18px"}, {"margin", "auto"}, {"min-width", "12px"}, {"min-height", "12px"}};
    checkRect("a minimum past the offsets", placeIn("20px", "ltr", stretched), {18, 12, 12, 12});
    checkRect("a minimum past the offsets, rtl", placeIn("20px", "rtl", stretched), {-10, 12, 12, 12});

    const Styles table = {{"inset", "18px"}, {"margin", "auto"}, {"display", "table"}, {"width", "12px"}, {"height", "12px"}};
    checkRect("a table past the offsets", placeIn("20px", "ltr", table), {18, 12, 12, 12});

    const Styles outside = {{"inset", "18px"}, {"margin", "-10px"}};
    checkRect("negative margins", placeIn("20px", "ltr", outside), {8, 8, 20, 20});
    checkRect("negative margins, rtl", placeIn("20px", "rtl", outside), {-8, 8, 20, 20});
}

void testStretchedLimits() {
    printf("--- position: min and max sizes hold a stretched box ---\n");
    checkRect("max sizes, at the start", placeIn("200px", "ltr", {{"inset", "10px"}, {"max-width", "100px"}, {"max-height", "25%"}}),
              {10, 10, 100, 50});
    checkRect("max sizes, rtl", placeIn("200px", "rtl", {{"inset", "10px"}, {"max-width", "100px"}, {"max-height", "25%"}}),
              {90, 10, 100, 50});
    checkRect("max sizes and auto margins",
              placeIn("200px", "ltr", {{"inset", "10px"}, {"max-width", "100px"}, {"max-height", "40px"}, {"margin", "auto"}}),
              {50, 80, 100, 40});
    checkRect("an auto margin beside an auto offset is nothing",
              placeIn("200px", "ltr", {{"left", "0px"}, {"top", "0px"}, {"width", "50px"}, {"height", "50px"}, {"margin", "auto"}}),
              {0, 0, 50, 50});
    checkRect("in rtl the right offset holds",
              placeIn("200px", "rtl", {{"left", "10px"}, {"right", "20px"}, {"top", "0px"}, {"width", "50px"}, {"height", "50px"}}),
              {130, 0, 50, 50});
    checkRect("stretch sizes", placeIn("200px", "ltr", {{"left", "10px"}, {"top", "30px"}, {"width", "stretch"}, {"height", "stretch"}}),
              {10, 30, 190, 170});
}

// The numbers of wpt css-align/abspos/justify-self-default-overflow-htb-ltr-htb.
void testAligned() {
    printf("--- position: justify-self and align-self between two offsets ---\n");
    struct Case { const char* left; const char* right; const char* width; float x, outer; };
    for (const Case& c : {Case{"20px", "10px", "20px", 45, 20}, Case{"20px", "10px", "80px", 15, 80},
                          Case{"20px", "10px", "95px", 5, 95}, Case{"20px", "10px", "120px", 0, 120},
                          Case{"-20px", "-10px", "20px", 35, 20}, Case{"-20px", "-10px", "120px", -15, 120},
                          Case{"-20px", "-10px", "160px", -20, 160}}) {
        const std::string what = std::string("centred, ") + c.width + " in " + c.left + " " + c.right;
        checkRect(what, placeIn("100px", "ltr", {{"left", c.left}, {"right", c.right}, {"top", "0px"}, {"justify-self", "center"}},
                                c.width, "20px"),
                  {c.x, 0, c.outer, 20});
    }
    checkRect("both axes at the end",
              placeIn("100px", "ltr", {{"inset", "10px"}, {"justify-self", "end"}, {"align-self", "end"}}, "20px", "30px"),
              {70, 60, 20, 30});
    checkRect("the end in rtl is the left",
              placeIn("100px", "rtl", {{"inset", "10px"}, {"justify-self", "end"}, {"align-self", "start"}}, "20px", "30px"),
              {10, 10, 20, 30});
    checkRect("unsafe",
              placeIn("20px", "ltr", {{"inset", "25px"}, {"width", "10px"}, {"height", "10px"},
                                      {"justify-self", "unsafe center"}, {"align-self", "unsafe center"}}),
              {20, 20, 10, 10});
}

// A fixed box is placed against the nearest ancestor that is its containing
// block, and goes back to the viewport when that stops being one.
void testFixedContainingBlock() {
    printf("--- position: what a fixed box is placed against ---\n");
    for (const auto& [prop, value] : Styles{{"transform", "translateX(5px)"}, {"filter", "blur(1px)"}, {"perspective", "100px"},
                                            {"will-change", "transform"}, {"contain", "paint"}}) {
        PNode root, space, holder, between, box;
        space.set({{"height", "40px"}});
        holder.set({{"width", "200px"}, {"height", "100px"}, {prop, value}});
        between.set({{"position", "relative"}, {"width", "50px"}, {"height", "50px"}});
        box.set({{"position", "fixed"}, {"right", "10px"}, {"bottom", "10px"}, {"width", "20px"}, {"height", "20px"}});
        between.addChild(&box);
        holder.addChild(&between);
        root.addChild(&space);
        root.addChild(&holder);
        PMetrics metrics;
        layoutTree(&root, Viewport{800.0f, 600.0f}, metrics);
        checkRect(std::string("fixed in ") + prop, borderBox(box), {170, 70, 20, 20});

        holder.style_.erase(prop);
        markDirty(&holder);
        layoutTree(&root, Viewport{800.0f, 600.0f}, metrics);
        checkRect(std::string("fixed once ") + prop + " is gone", borderBox(box), {770, 530, 20, 20});
    }
}

} // namespace

void testPosition() {
    testOffsetsPastEachOther();
    testStretchedLimits();
    testAligned();
    testFixedContainingBlock();
}
