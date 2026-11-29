#include "css/cascade.h"
#include "css/color.h"
#include "css/ua_stylesheet.h"
#include "layout/box.h"

#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace {

using namespace htmlayout::css;
using namespace htmlayout::layout;

class FixedMetrics final : public TextMetrics {
public:
    float measureWidth(std::string_view text, std::string_view, float fontSize,
                       std::string_view) override {
        return static_cast<float>(text.size()) * fontSize * 0.55f;
    }
    float lineHeight(std::string_view, float fontSize, std::string_view) override {
        return fontSize * 1.25f;
    }
};

struct ElemAdapter : public ElementRef {
    virtual ElementRef* adaptElemParent() const = 0;
    virtual std::span<ElementRef* const> adaptElemChildren() const = 0;
    ElementRef* parent() const override { return adaptElemParent(); }
    std::span<ElementRef* const> children() const override { return adaptElemChildren(); }
};

struct LayoutAdapter : public LayoutNode {
    virtual LayoutNode* adaptLayoutParent() const = 0;
    virtual std::span<LayoutNode* const> adaptLayoutChildren() const = 0;
    LayoutNode* parent() const override { return adaptLayoutParent(); }
    std::span<LayoutNode* const> children() const override { return adaptLayoutChildren(); }
};

struct SimpleNode final : public ElemAdapter, public LayoutAdapter {
    bool isText = false;
    std::string tag = "div";
    std::string text;
    std::string cls;
    SimpleNode* parentNode = nullptr;
    std::vector<SimpleNode*> kids;
    std::vector<ElementRef*> elemKids;
    std::vector<LayoutNode*> layoutKids;
    ComputedStyle style;

    void addChild(SimpleNode* c) {
        c->parentNode = this;
        kids.push_back(c);
        layoutKids.push_back(static_cast<LayoutNode*>(c));
        if (!c->isText) elemKids.push_back(static_cast<ElementRef*>(c));
    }

    ElementRef* adaptElemParent() const override { return parentNode; }
    std::span<ElementRef* const> adaptElemChildren() const override { return elemKids; }
    LayoutNode* adaptLayoutParent() const override { return parentNode; }
    std::span<LayoutNode* const> adaptLayoutChildren() const override { return layoutKids; }

    std::string_view tagName() const override { return tag; }
    std::string_view id() const override { return ""; }
    std::string_view className() const override { return cls; }
    std::string_view getAttribute(std::string_view) const override { return ""; }
    bool hasAttribute(std::string_view) const override { return false; }
    int childIndex() const override { return 0; }
    int childIndexOfType() const override { return 0; }
    int siblingCount() const override { return 1; }
    int siblingCountOfType() const override { return 1; }

    bool isTextNode() const override { return isText; }
    std::string_view textContent() const override { return text; }
    const ComputedStyle& computedStyle() const override { return style; }
};

} // namespace

int main() {
    Cascade cascade;
    cascade.addStylesheet(defaultUserAgentStylesheet(), nullptr, nullptr, Origin::UserAgent);
    cascade.addStylesheet(parse(
        ".grid { display: grid; grid-template-columns: 120px 1fr; gap: 16px; width: 400px; }"
        ".card { height: 64px; padding: 8px; }"));

    SimpleNode grid;
    grid.cls = "grid";

    SimpleNode left;
    left.cls = "card";

    SimpleNode right;
    right.cls = "card";

    grid.addChild(&left);
    grid.addChild(&right);

    grid.style = cascade.resolve(grid);
    left.style = cascade.resolve(left, {}, &grid.style);
    right.style = cascade.resolve(right, {}, &grid.style);

    FixedMetrics metrics;
    markSubtreeDirty(&grid);
    layoutTree(&grid, Viewport{800.0f, 600.0f}, metrics);

    std::cout << "left:  " << left.box.contentRect.width << "x" << left.box.contentRect.height
              << " @ (" << left.box.contentRect.x << ", " << left.box.contentRect.y << ")\n";
    std::cout << "right: " << right.box.contentRect.width << "x" << right.box.contentRect.height
              << " @ (" << right.box.contentRect.x << ", " << right.box.contentRect.y << ")\n";
    return 0;
}
