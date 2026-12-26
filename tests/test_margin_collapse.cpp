// Parent-child margin collapsing (CSS 2.1 §8.3.1) and the geometry it moves:
// when a first child's top margin escapes through its parent, everything the
// parent laid out shifts up with it — boxes, line boxes and placed text runs.

#include "test_margin_collapse.h"
#include "test_helpers.h"
#include "layout/box.h"
#include "layout/formatting_context.h"
#include <cmath>
#include <memory>
#include <string>
#include <vector>

using namespace htmlayout::layout;
using namespace htmlayout::css;

namespace {

struct McNode : public LayoutNode {
    std::string tag = "div";
    bool isText = false;
    std::string text;
    McNode* parentNode = nullptr;
    std::vector<LayoutNode*> childNodes;
    ComputedStyle style_;

    std::string_view tagName() const override { return tag; }
    bool isTextNode() const override { return isText; }
    std::string_view textContent() const override { return text; }
    LayoutNode* parent() const override { return parentNode; }
    std::span<LayoutNode* const> children() const override { return childNodes; }
    const ComputedStyle& computedStyle() const override {
        return isText && parentNode ? parentNode->style_ : style_;
    }
};

// 10px per byte, 20px lines.
struct McMetrics : public TextMetrics {
    float measureWidth(std::string_view t, std::string_view, float, std::string_view) override {
        return static_cast<float>(t.size()) * 10.0f;
    }
    float lineHeight(std::string_view, float, std::string_view) override { return 20.0f; }
};

struct Tree {
    std::vector<std::unique_ptr<McNode>> nodes;
    McNode* el(McNode* parent, const char* display = "block") {
        auto n = std::make_unique<McNode>();
        n->style_["display"] = display;
        n->style_["font-size"] = "16px";
        McNode* raw = n.get();
        nodes.push_back(std::move(n));
        if (parent) attach(parent, raw);
        return raw;
    }
    McNode* txt(McNode* parent, const std::string& s) {
        auto n = std::make_unique<McNode>();
        n->isText = true;
        n->text = s;
        McNode* raw = n.get();
        nodes.push_back(std::move(n));
        attach(parent, raw);
        return raw;
    }
    static void attach(McNode* p, McNode* c) {
        c->parentNode = p;
        p->childNodes.push_back(c);
    }
};

bool approx(float a, float b) { return std::fabs(a - b) < 0.5f; }

// A text node's rect is the union of its runs; after any shift the two must
// still agree.
bool runsMatchRect(const McNode* t) {
    if (t->box.textRuns.empty()) return false;
    float top = t->box.textRuns.front().y;
    for (const auto& r : t->box.textRuns) top = std::min(top, r.y);
    return approx(top, t->box.contentRect.y);
}

void testTextBesideCollapsingChild() {
    McMetrics m;
    // <div parent><div child style="margin-top:20px">A</div>tail</div>: the
    // child's margin escapes through the parent (which stands at 20, child
    // at the parent's content top), and "tail" sits on the anonymous line
    // right below the child, at y 20 in the parent — rect, run and line box.
    Tree t;
    McNode* root = t.el(nullptr);
    McNode* parent = t.el(root);
    McNode* child = t.el(parent);
    child->style_["margin-top"] = "20px";
    McNode* childText = t.txt(child, "A");
    McNode* tail = t.txt(parent, "tail");
    layoutTree(root, 400, m);

    check(approx(parent->box.margin.top, 0.0f) && approx(parent->box.contentRect.y, 20.0f),
          "collapse: the child's margin moves the parent, whose own stays 0");
    check(approx(child->box.contentRect.y, 0.0f), "collapse: the child sits at the parent's top");
    check(runsMatchRect(childText) && approx(childText->box.textRuns[0].y, 0.0f),
          "collapse: the child's own text moves with it");
    check(approx(tail->box.contentRect.y, 20.0f), "collapse: the text after the child is at 20");
    check(runsMatchRect(tail), "collapse: the text's runs moved with its rect");
    check(parent->box.lineBoxes.size() == 1 && approx(parent->box.lineBoxes[0].top, 20.0f),
          "collapse: the anonymous line box moved too");
    check(approx(parent->box.contentRect.height, 40.0f), "collapse: the parent is two lines tall");

    // Hit testing through the runs finds the text where it is drawn: root
    // content y 20 + 20 = 40..60 is "tail"; 60..80 is below everything.
    LayoutNode* hit = hitTest(root, 5.0f, 50.0f);
    check(hit == tail || hit == parent, "collapse: the tail line hit-tests at its new place");
}

void testTextBesideNestedCollapse() {
    McMetrics m;
    // The margin escapes two levels (grandchild -> mid -> parent); each level's
    // text follows its own shift.
    Tree t;
    McNode* root = t.el(nullptr);
    McNode* parent = t.el(root);
    McNode* mid = t.el(parent);
    McNode* gc = t.el(mid);
    gc->style_["margin-top"] = "20px";
    McNode* gt = t.txt(gc, "G");
    McNode* midTail = t.txt(mid, "midtail");
    McNode* tail = t.txt(parent, "tail");
    layoutTree(root, 400, m);

    check(approx(parent->box.contentRect.y, 20.0f) && approx(mid->box.contentRect.y, 0.0f) &&
              approx(gc->box.contentRect.y, 0.0f),
          "nested collapse: boxes stack from the parent's top");
    check(runsMatchRect(gt), "nested collapse: the grandchild's text");
    check(approx(midTail->box.contentRect.y, 20.0f) && runsMatchRect(midTail),
          "nested collapse: text beside the grandchild");
    check(approx(tail->box.contentRect.y, 40.0f) && runsMatchRect(tail),
          "nested collapse: text beside the middle box");
}

void testInlineBesideCollapsingChild() {
    McMetrics m;
    // An inline element's text is placed relative to the element, so moving
    // the element is enough; the text must not move twice.
    Tree t;
    McNode* root = t.el(nullptr);
    McNode* parent = t.el(root);
    McNode* child = t.el(parent);
    child->style_["margin-top"] = "20px";
    t.txt(child, "A");
    McNode* span = t.el(parent, "inline");
    McNode* spanText = t.txt(span, "span");
    layoutTree(root, 400, m);
    check(approx(span->box.contentRect.y, 20.0f), "inline beside collapse: the span at 20");
    check(approx(spanText->box.contentRect.y, 0.0f) && runsMatchRect(spanText),
          "inline beside collapse: its text stays at the span's top");
}

void set(McNode* n, std::initializer_list<std::pair<const char*, const char*>> props) {
    for (const auto& [name, value] : props) n->style_[name] = value;
}

// The positions are Chromium's.
void testMarginStruts() {
    McMetrics m;
    {
        // The largest and the most negative of all that adjoin, through empty
        // boxes and at any depth.
        Tree t;
        McNode* root = t.el(nullptr);
        McNode* first = t.el(root);
        set(first, {{"height", "10px"}, {"margin-bottom", "20px"}});
        McNode* empty = t.el(root);
        set(empty, {{"margin-top", "-15px"}, {"margin-bottom", "30px"}});
        McNode* outer = t.el(root);
        McNode* inner = t.el(outer);
        set(inner, {{"margin-top", "5px"}, {"height", "10px"}, {"margin-bottom", "-5px"}});
        McNode* last = t.el(root);
        set(last, {{"height", "10px"}, {"margin-top", "8px"}});
        layoutTree(root, 400, m);
        check(approx(empty->box.contentRect.y, 15.0f), "struts: an empty box stands where its top margin leaves it");
        check(approx(outer->box.contentRect.y, 25.0f) && approx(inner->box.contentRect.y, 0.0f),
              "struts: +30 and -15 collapse to 15");
        check(approx(last->box.contentRect.y, 38.0f), "struts: +8 and -5, the second out of the box before");
    }
    {
        Tree t;
        McNode* root = t.el(nullptr);
        McNode* parent = t.el(root);
        McNode* child = t.el(parent);
        set(child, {{"margin-top", "-10px"}, {"height", "30px"}});
        layoutTree(root, 400, m);
        check(approx(parent->box.contentRect.y, -10.0f) && approx(parent->box.contentRect.height, 30.0f),
              "struts: a negative margin goes out through the parent too");
    }
}

void testFloatsBesideBlocks() {
    McMetrics m;
    Tree t;
    McNode* root = t.el(nullptr);
    McNode* flt = t.el(root);
    set(flt, {{"float", "left"}, {"width", "100px"}, {"height", "30px"}});
    McNode* outer = t.el(root);
    set(outer, {{"padding-left", "20px"}});
    McNode* para = t.el(outer);
    McNode* text = t.txt(para, "aaaaaaaaaa bbbbbbbbbb cccccccccc dddddddddd eeeeeeeeee");
    McNode* wide = t.el(root);
    set(wide, {{"overflow", "hidden"}, {"width", "250px"}, {"height", "10px"}});
    layoutTree(root, 320, m);
    // Where a word went.
    const auto at = [&](const char* word, float x, float y) {
        for (const auto& run : text->box.textRuns)
            if (run.text == word) return approx(run.x, x) && approx(run.y, y);
        return false;
    };
    check(at("aaaaaaaaaa", 80, 0) && at("cccccccccc", 80, 20) && at("eeeeeeeeee", 0, 40),
          "floats: the lines of a block in a block beside one start at its edge, and below it at their own");
    check(approx(outer->box.contentRect.x, 20.0f) && approx(para->box.contentRect.width, 300.0f),
          "floats: the blocks keep their place and width");

    // The float goes: nothing of the paragraph is dirty, yet its lines move.
    set(flt, {{"height", "0px"}, {"width", "0px"}});
    markDirty(flt);
    layoutTree(root, 320, m);
    check(at("aaaaaaaaaa", 0, 0) && at("cccccccccc", 0, 20),
          "floats: lines are broken again when the float beside them changes");

    Tree u;
    root = u.el(nullptr);
    flt = u.el(root);
    set(flt, {{"float", "left"}, {"width", "100px"}, {"height", "30px"}});
    para = u.el(root);
    text = u.txt(para, "aaaaaaaaaaaaaaaaaaaaaaaaa");
    wide = u.el(root);
    set(wide, {{"overflow", "hidden"}, {"width", "250px"}, {"height", "10px"}});
    layoutTree(root, 320, m);
    check(text->box.textRuns.size() == 1 && approx(text->box.textRuns[0].y, 30.0f) &&
              approx(para->box.contentRect.height, 50.0f),
          "floats: a line with no room beside one goes below it");
}

// A box that keeps clear of a float has its percentages and margins of the
// whole width; only an auto width is what the float leaves.
void testBoxesBesideFloats() {
    McMetrics m;
    Tree t;
    McNode* root = t.el(nullptr);
    set(t.el(root), {{"float", "left"}, {"width", "100px"}, {"height", "50px"}});
    McNode* half = t.el(root);
    set(half, {{"overflow", "hidden"}, {"width", "50%"}, {"height", "10px"}});
    McNode* fills = t.el(root);
    set(fills, {{"overflow", "hidden"}, {"margin-left", "130px"}, {"height", "10px"}});
    McNode* wide = t.el(root);
    set(wide, {{"overflow", "hidden"}, {"width", "80%"}, {"height", "10px"}});
    layoutTree(root, 300, m);
    check(approx(half->box.contentRect.x, 100.0f) && approx(half->box.contentRect.width, 150.0f),
          "beside a float: a percentage width is of the container");
    check(approx(fills->box.contentRect.x, 130.0f) && approx(fills->box.contentRect.width, 170.0f),
          "beside a float: a margin wider than it is measured from the container's edge");
    check(approx(wide->box.contentRect.x, 0.0f) && approx(wide->box.contentRect.y, 50.0f),
          "beside a float: a box with no room goes below");
}

// An inline-block stands on the last line in it, whichever block that is in, and
// where the box is shorter than its lines too.
void testInlineBlockBaseline() {
    McMetrics m;
    const auto markY = [&](const char* height) {
        Tree t;
        McNode* root = t.el(nullptr);
        McNode* box = t.el(root);
        set(box, {{"display", "inline-block"}, {"height", height}});
        t.txt(t.el(box), "a");
        t.txt(t.el(box), "b");
        McNode* mark = t.el(root);
        set(mark, {{"display", "inline-block"}, {"width", "10px"}, {"height", "10px"}});
        layoutTree(root, 300, m);
        return mark->box.contentRect.y - box->box.contentRect.y;
    };
    // (20 px lines: the second one's baseline is 20 below the first one's.)
    check(approx(markY("auto"), markY("10px")), "inline-block: its baseline is its last line's, however high it is");
    check(markY("auto") > 20.0f, "inline-block: the last line is the second block's");
}

// Text straight in a flex container has lines of the container's line-height.
void testFlexTextLineHeight() {
    McMetrics m;
    for (const char* direction : {"row", "column"}) {
        Tree t;
        McNode* root = t.el(nullptr);
        set(root, {{"display", "flex"}, {"flex-direction", direction}, {"line-height", "50px"}});
        McNode* text = t.txt(root, "aa bb");
        layoutTree(root, 300, m);
        check(approx(root->box.contentRect.height, 50.0f), "flex text: a line is line-height high");
        check(text->box.textRuns.size() == 1 && text->box.textRuns[0].y > 0.0f &&
                  approx(text->box.textRuns[0].y * 2 + text->box.textRuns[0].height, 50.0f),
              "flex text: in the middle of its line");
    }
}

// A flex item's basis is the most it adds to a container as wide as its
// contents, and the least where it does not shrink; and a container's baseline
// is its first item's before position: relative moves it.
void testInlineFlexContents() {
    McMetrics m;
    const auto widthOf = [&](const char* grow, const char* shrink, const char* basis) {
        Tree t;
        McNode* root = t.el(nullptr);
        McNode* flex = t.el(root);
        set(flex, {{"display", "inline-flex"}});
        McNode* item = t.el(flex);
        set(item, {{"flex-grow", grow}, {"flex-shrink", shrink}, {"flex-basis", basis}});
        t.txt(item, "aaaa bb");
        layoutTree(root, 600, m);
        return flex->box.contentRect.width;
    };
    const float text = widthOf("0", "1", "auto");
    check(widthOf("0", "1", "10px") < text && widthOf("0", "1", "10px") > 10.0f,
          "inline-flex: an item that does not grow adds its basis, or its widest word");
    check(approx(widthOf("0", "1", "400px"), text), "inline-flex: one that may shrink adds no more than its contents");
    check(approx(widthOf("0", "0", "400px"), 400.0f), "inline-flex: one that may not shrink adds its basis");

    const auto topOf = [&](const char* position) {
        Tree t;
        McNode* root = t.el(nullptr);
        McNode* flex = t.el(root);
        set(flex, {{"display", "inline-flex"}});
        McNode* item = t.el(flex);
        set(item, {{"position", position}, {"top", "25px"}});
        t.txt(item, "a");
        t.txt(root, "b");
        layoutTree(root, 600, m);
        return flex->box.contentRect.y;
    };
    check(approx(topOf("relative"), topOf("static")), "inline-flex: a moved item leaves its baseline where it was");
}

} // namespace

void testMarginCollapse() {
    printf("--- margin collapsing: parent-child geometry ---\n");
    testTextBesideCollapsingChild();
    testTextBesideNestedCollapse();
    testInlineBesideCollapsingChild();
    testMarginStruts();
    testFloatsBesideBlocks();
    testBoxesBesideFloats();
    testInlineBlockBaseline();
    testFlexTextLineHeight();
    testInlineFlexContents();
}
