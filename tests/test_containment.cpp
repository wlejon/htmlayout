// Size containment: `contain`, container-type, contain-intrinsic-size and
// content-visibility: hidden.

#include "test_containment.h"
#include "test_helpers.h"
#include "css/logical.h"
#include "css/properties.h"
#include "layout/box.h"
#include "layout/formatting_context.h"
#include <cmath>
#include <cstdio>
#include <deque>
#include <string>
#include <utility>
#include <vector>

using namespace htmlayout::layout;
using namespace htmlayout::css;

namespace {

using Styles = std::vector<std::pair<const char*, const char*>>;

struct CNode : public LayoutNode {
    CNode* parentNode = nullptr;
    std::vector<LayoutNode*> childNodes;
    ComputedStyle style_;

    CNode(const char* display, const Styles& styles) {
        style_["display"] = display;
        for (const auto& [name, value] : styles) style_[name] = value;
    }

    std::string_view tagName() const override { return "div"; }
    bool isTextNode() const override { return false; }
    std::string_view textContent() const override { return {}; }
    LayoutNode* parent() const override { return parentNode; }
    std::span<LayoutNode* const> children() const override { return childNodes; }
    const ComputedStyle& computedStyle() const override { return style_; }
};

struct CMetrics : public TextMetrics {
    float measureWidth(std::string_view t, std::string_view, float, std::string_view) override {
        return static_cast<float>(t.size()) * 10.0f;
    }
    float lineHeight(std::string_view, float, std::string_view) override { return 20.0f; }
};

// A box in an 800 px wide block, with a 120 x 90 block in it.
struct Page {
    std::deque<CNode> nodes;
    CNode* root;
    CNode* box;
    CNode* inner;

    CNode* add(CNode* parent, const char* display, const Styles& styles) {
        CNode& n = nodes.emplace_back(display, styles);
        n.parentNode = parent;
        if (parent) parent->childNodes.push_back(&n);
        return &n;
    }
    Page(const char* display, const Styles& styles, const char* outer = "block") {
        root = add(nullptr, "block", {});
        CNode* holder = add(root, outer, {});
        box = add(holder, display, styles);
        inner = add(box, "block", {{"width", "120px"}, {"height", "90px"}});
        lay();
    }
    void lay() {
        CMetrics metrics;
        layoutTree(root, Viewport{800.0f, 600.0f}, metrics);
    }
    bool is(float width, float height) const {
        const Rect& r = box->box.contentRect;
        const bool same = std::fabs(r.width - width) < 0.01f && std::fabs(r.height - height) < 0.01f;
        if (!same) printf("    %g x %g, not %g x %g\n", r.width, r.height, width, height);
        return same;
    }
};

void testSizes() {
    printf("--- Containment: sizes ---\n");
    check(Page("block", {{"contain", "size"}}).is(800, 0), "size: no height of its contents");
    check(Page("block", {{"contain", "strict"}}).is(800, 0), "strict is size too");
    check(Page("block", {{"contain", "content"}}).is(800, 90), "content is not");
    check(Page("block", {{"contain", "inline-size"}}).is(800, 90), "inline-size leaves the height");
    check(Page("block", {{"contain", "layout size paint"}}).is(800, 0), "size among others");
    check(Page("inline-block", {{"contain", "inline-size"}}).is(0, 90), "inline-size: no width of its contents");
    check(Page("inline-block", {{"container-type", "inline-size"}}).is(0, 90), "container-type: inline-size");
    check(Page("block", {{"container-type", "size"}}).is(800, 0), "container-type: size");
    check(Page("block", {{"contain", "size"}, {"min-height", "40px"}}).is(800, 40), "min-height holds");
    check(Page("block", {{"contain", "size"}, {"height", "70px"}}).is(800, 70), "a set height stands");
    check(Page("block", {{"contain", "size"}, {"width", "200px"}, {"aspect-ratio", "2 / 1"}}).is(200, 100),
          "the ratio gives the height");
    check(Page("table", {{"contain", "size"}, {"width", "200px"}, {"border-spacing", "0"}}).is(200, 90), "no size containment on a table");
}

void testIntrinsicSize() {
    printf("--- Containment: contain-intrinsic-size ---\n");
    const Styles both = {{"contain", "size"}, {"contain-intrinsic-width", "50px"}, {"contain-intrinsic-height", "auto 30px"}};
    check(Page("block", both).is(800, 30), "a block takes the height");
    check(Page("inline-block", both).is(50, 30), "an inline-block both");
    check(Page("block", both, "flex").is(50, 30), "and a flex item");
    check(Page("block", {{"contain-intrinsic-height", "30px"}}).is(800, 90), "nothing without containment");
    check(Page("block", {{"contain", "size"}, {"contain-intrinsic-height", "100px"}, {"max-height", "60px"}}).is(800, 60),
          "max-height holds");
    {
        Page p("flex", {{"contain", "size"}, {"contain-intrinsic-height", "200px"}, {"align-items", "flex-end"}});
        check(p.is(800, 200), "a flex container takes the height");
        check(std::fabs(p.inner->box.contentRect.y - 110.0f) < 0.01f, "its items are aligned in it");
    }

    const auto one = [](const char* property, const char* value, const char* want, const char* also = nullptr) {
        const auto out = expandShorthand(property, value);
        return out.size() == (also ? 2u : 1u) && out[0].value == want && (!also || out[1].value == also);
    };
    check(one("contain-intrinsic-size", "10px", "10px", "10px"), "one size is both");
    check(one("contain-intrinsic-size", "auto 10px auto none", "auto 10px", "auto none"), "auto goes with what follows");
    check(expandShorthand("contain-intrinsic-size", "auto").empty(), "auto alone is nothing");
    check(physicalProperty("contain-intrinsic-inline-size", flowSides("horizontal-tb", "ltr")) == "contain-intrinsic-width" &&
              physicalProperty("contain-intrinsic-inline-size", flowSides("vertical-rl", "ltr")) == "contain-intrinsic-height",
          "the flow-relative names");
}

void testSkipped() {
    printf("--- Containment: content-visibility: hidden ---\n");
    check(Page("block", {{"content-visibility", "hidden"}}).is(800, 0), "a block fills its line, empty");
    check(Page("block", {{"content-visibility", "hidden"}, {"width", "200px"}, {"box-sizing", "border-box"}, {"padding-left", "20px"}})
              .is(180, 0),
          "box-sizing counts");
    check(Page("block", {{"content-visibility", "hidden"}, {"contain-intrinsic-height", "44px"}}).is(800, 44),
          "contain-intrinsic-height");
    check(Page("block", {{"content-visibility", "auto"}}).is(800, 90), "auto shows them");

    Page p("block", {{"height", "100px"}});
    check(hitTest(p.root, 10, 10) == p.inner, "hit while shown");
    p.box->style_["content-visibility"] = "hidden";
    markDirty(p.box);
    p.lay();
    check(p.inner->box.contentRect.height == 0.0f && p.inner->box.clampHidden, "the contents have no boxes");
    check(hitTest(p.root, 10, 10) == p.box, "nor are they hit");
    p.box->style_["content-visibility"] = "visible";
    markDirty(p.box);
    p.lay();
    check(p.inner->box.contentRect.height == 90.0f && hitTest(p.root, 10, 10) == p.inner, "and are back when shown");
}

} // namespace

void testContainment() {
    testSizes();
    testIntrinsicSize();
    testSkipped();
}
