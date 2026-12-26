// Whole tables laid out: heights shared over rows, percentages, columns without
// cells, collapsed tracks, spans, anonymous rows and captions.

#include "test_tables.h"
#include "test_helpers.h"
#include "layout/box.h"
#include "layout/formatting_context.h"
#include <cmath>
#include <deque>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

using namespace htmlayout::layout;
using namespace htmlayout::css;

namespace {

using Styles = std::vector<std::pair<const char*, const char*>>;

struct TNode : public LayoutNode {
    TNode* parentNode = nullptr;
    std::vector<LayoutNode*> childNodes;
    ComputedStyle style_;
    std::unordered_map<std::string, std::string> attrs;
    std::string text;   // of a text node, which has no display

    TNode(const char* display, const Styles& styles) {
        style_["display"] = display;
        style_["position"] = "static";
        for (const char* p : {"width", "height", "min-width", "min-height"}) style_[p] = "auto";
        style_["max-width"] = "none";
        style_["max-height"] = "none";
        for (const char* s : {"top", "right", "bottom", "left"}) {
            const std::string side = s;
            style_["margin-" + side] = "0";
            style_["padding-" + side] = "0";
            style_["border-" + side + "-width"] = "0";
            style_["border-" + side + "-style"] = "none";
        }
        style_["border-collapse"] = "separate";
        style_["border-spacing"] = "0";
        style_["direction"] = "ltr";
        style_["font-size"] = "16px";
        for (const auto& [name, value] : styles) {
            const std::string n = name;
            if (n == "colspan" || n == "rowspan" || n == "span") attrs[n] = value;
            else style_[n] = value;
        }
    }

    std::string_view tagName() const override { return "div"; }
    bool isTextNode() const override { return !text.empty(); }
    std::string_view textContent() const override { return text; }
    LayoutNode* parent() const override { return parentNode; }
    std::span<LayoutNode* const> children() const override { return childNodes; }
    const ComputedStyle& computedStyle() const override { return style_; }
    std::string_view attribute(std::string_view name) const override {
        const auto it = attrs.find(std::string(name));
        return it == attrs.end() ? std::string_view{} : std::string_view(it->second);
    }
};

struct TMetrics : public TextMetrics {
    float measureWidth(std::string_view t, std::string_view, float, std::string_view) override {
        return static_cast<float>(t.size()) * 10.0f;
    }
    float lineHeight(std::string_view, float, std::string_view) override { return 20.0f; }
};

// A tree that owns its nodes.
struct Page {
    std::deque<TNode> nodes;
    TNode& root = add(nullptr, "block", {});

    TNode& add(TNode* parent, const char* display, const Styles& styles) {
        TNode& n = nodes.emplace_back(display, styles);
        n.parentNode = parent;
        if (parent) parent->childNodes.push_back(&n);
        return n;
    }
    // A cell with a block of this size in it.
    TNode& cell(TNode& row, const char* width, const char* height, const Styles& styles = {}) {
        TNode& c = add(&row, "table-cell", styles);
        add(&c, "block", {{"width", width}, {"height", height}});
        return c;
    }
    TNode& words(TNode& parent, const char* text) {
        TNode& n = add(&parent, "inline", {});
        n.text = text;
        return n;
    }
    void lay() {
        TMetrics metrics;
        layoutTree(&root, Viewport{800.0f, 600.0f}, metrics);
    }
};

bool near(float a, float b) { return std::abs(a - b) < 0.05f; }

void checkBox(const std::string& what, const TNode& n, const Rect& want) {
    const LayoutBox& b = n.box;
    const Rect got{b.contentRect.x - b.padding.left - b.border.left, b.contentRect.y - b.padding.top - b.border.top,
                   b.fullWidth(), b.fullHeight()};
    const bool ok = near(got.x, want.x) && near(got.y, want.y) && near(got.width, want.width) && near(got.height, want.height);
    const auto str = [](const Rect& r) {
        return std::to_string(r.x) + "," + std::to_string(r.y) + " " + std::to_string(r.width) + "x" + std::to_string(r.height);
    };
    check(ok, (what + (ok ? "" : ": " + str(got) + ", not " + str(want))).c_str());
}

void testHeights() {
    printf("--- tables: heights ---\n");
    Page p;
    TNode& table = p.add(&p.root, "table", {{"height", "100px"}, {"border-spacing", "10px"}});
    TNode& body = p.add(&table, "table-row-group", {});
    TNode& r1 = p.add(&body, "table-row", {});
    TNode& r2 = p.add(&body, "table-row", {{"height", "20px"}});
    TNode& a = p.cell(r1, "30px", "10px", {{"vertical-align", "bottom"}});
    p.cell(r2, "30px", "10px");
    p.lay();
    checkBox("a table keeps its height", table, {0, 0, 50, 100});
    checkBox("the row without a height takes the rest", r1, {0, 0, 30, 50});
    checkBox("the row with one keeps it", r2, {0, 60, 30, 20});
    checkBox("content at the bottom", *static_cast<TNode*>(a.childNodes[0]), {0, 40, 30, 10});

    table.style_["height"] = "10px";
    markDirty(&table);
    p.lay();
    checkBox("a height is a minimum", table, {0, 0, 50, 60});
    checkBox("and the rows are as high as they need", r1, {0, 0, 30, 10});

    table.style_["min-height"] = "80px";
    markDirty(&table);
    p.lay();
    checkBox("min-height", table, {0, 0, 50, 80});
}

// Captions stand outside the border and are as wide as it.
void testCaptions() {
    printf("--- tables: captions ---\n");
    Page p;
    TNode& table = p.add(&p.root, "table", {{"border-top-width", "4px"}, {"border-right-width", "4px"},
                                            {"border-bottom-width", "4px"}, {"border-left-width", "4px"},
                                            {"border-top-style", "solid"}, {"border-right-style", "solid"},
                                            {"border-bottom-style", "solid"}, {"border-left-style", "solid"}});
    TNode& above = p.add(&table, "table-caption", {{"height", "10px"}});
    TNode& below = p.add(&table, "table-caption", {{"height", "5px"}, {"caption-side", "bottom"}});
    TNode& row = p.add(&table, "table-row", {});
    p.cell(row, "50px", "20px");
    p.lay();
    checkBox("a caption above", above, {-4, -4, 58, 10});
    checkBox("a caption below", below, {-4, 34, 58, 5});
    checkBox("the row between the borders", row, {0, 10, 50, 20});
    check(table.box.captionsAbove == 10.0f && table.box.captionsBelow == 5.0f, "the border is around the grid");
}

// From right to left what does not fit reaches out to the left.
void testRightToLeft() {
    printf("--- tables: right to left ---\n");
    Page p;
    TNode& around = p.add(&p.root, "block", {{"direction", "rtl"}, {"width", "65px"}});
    TNode& narrow = p.add(&around, "table", {{"width", "40px"}});
    TNode& wide = p.add(&around, "table", {{"width", "90px"}});
    TNode& block = p.add(&around, "block", {{"width", "70px"}, {"height", "5px"}});
    p.lay();
    checkBox("a narrow table is at the right", narrow, {25, 0, 40, 0});
    checkBox("a wide one reaches out", wide, {-25, 0, 90, 0});
    checkBox("so does a block", block, {-5, 0, 70, 5});
}

void testPercentages() {
    printf("--- tables: percentages ---\n");
    Page p;
    TNode& table = p.add(&p.root, "table", {});
    TNode& row = p.add(&table, "table-row", {{"height", "60px"}});
    TNode& half = p.cell(row, "50px", "10px", {{"width", "25%"}});
    TNode& rest = p.cell(row, "30px", "10px", {{"height", "30px"}});
    TNode& tall = p.add(&rest, "block", {{"height", "100%"}, {"width", "5px"}});
    rest.childNodes.erase(rest.childNodes.begin());
    p.lay();
    checkBox("as wide as makes 25% true", table, {0, 0, 200, 60});
    checkBox("the percentage", half, {0, 0, 50, 60});
    checkBox("a height of the cell's", tall, {0, 0, 5, 60});
}

void testTracks() {
    printf("--- tables: columns and rows ---\n");
    {
        Page p;
        TNode& table = p.add(&p.root, "table", {{"border-spacing", "10px"}});
        p.add(&table, "table-column", {});
        TNode& hidden = p.add(&table, "table-column", {{"visibility", "collapse"}});
        p.add(&table, "table-column", {{"span", "2"}});
        TNode& r1 = p.add(&table, "table-row", {});
        p.cell(r1, "30px", "10px");
        TNode& gone = p.cell(r1, "40px", "10px");
        TNode& last = p.cell(r1, "50px", "10px");
        TNode& r2 = p.add(&table, "table-row", {{"visibility", "collapse"}});
        p.cell(r2, "30px", "25px");
        p.lay();
        checkBox("collapsed tracks and empty columns take no room", table, {0, 0, 110, 30});
        checkBox("the column after a collapsed one", last, {40, 0, 50, 10});
        check(gone.box.clampHidden && near(gone.box.fullWidth(), 0) && near(hidden.box.fullWidth(), 0), "a collapsed column is not drawn");
        checkBox("a collapsed row", r2, {10, 30, 90, 0});
    }
    {
        Page p;
        TNode& table = p.add(&p.root, "table", {});
        TNode& head = p.add(&table, "table-header-group", {});
        TNode& r1 = p.add(&head, "table-row", {});
        TNode& down = p.cell(r1, "30px", "10px", {{"rowspan", "3"}});
        p.cell(r1, "20px", "10px");
        TNode& body = p.add(&table, "table-row-group", {});
        TNode& r2 = p.add(&body, "table-row", {});
        TNode& next = p.cell(r2, "20px", "15px");
        p.lay();
        checkBox("a cell ends with its row group", down, {0, 0, 30, 10});
        checkBox("and leaves the next its column", next, {0, 0, 30, 15});
    }
    {
        Page p;
        TNode& table = p.add(&p.root, "table", {});
        TNode& a = p.cell(table, "30px", "10px");
        TNode& b = p.cell(table, "20px", "15px");
        TNode& group = p.add(&table, "table-row-group", {});
        TNode& c = p.cell(group, "25px", "5px");
        p.lay();
        checkBox("cells side by side in no row", a, {0, 0, 30, 15});
        checkBox("the second", b, {30, 0, 20, 15});
        checkBox("a cell in a row group", c, {0, 0, 30, 5});
    }
}

void testWidths() {
    printf("--- tables: widths ---\n");
    Page p;
    TNode& table = p.add(&p.root, "table", {{"min-width", "120px"}});
    TNode& caption = p.add(&table, "table-caption", {});
    p.add(&caption, "block", {{"width", "150px"}, {"height", "12px"}});
    TNode& row = p.add(&table, "table-row", {});
    TNode& limited = p.cell(row, "10px", "10px", {{"min-width", "40px"}, {"width", "20px"}});
    TNode& other = p.cell(row, "10px", "10px");
    p.lay();
    checkBox("no narrower than its caption", table, {0, 0, 150, 22});
    checkBox("a cell's min-width", limited, {0, 0, 40, 10});
    checkBox("the rest goes to the column without a width", other, {40, 0, 110, 10});

    // A cell's max-width is for its column alone: what is in the cell has all
    // of the column, and a cell held to nothing takes the room that is left.
    Page r;
    TNode& wide = r.add(&r.root, "table", {{"width", "200px"}});
    TNode& line = r.add(&wide, "table-row", {});
    TNode& held = r.cell(line, "300px", "10px", {{"width", "99%"}, {"max-width", "0"}});
    TNode& full = r.add(&held, "block", {{"height", "5px"}});
    TNode& last = r.cell(line, "50px", "10px");
    r.lay();
    checkBox("a cell with max-width: 0", held, {0, 0, 150, 15});
    checkBox("beside another", last, {150, 0, 50, 15});
    check(near(full.box.fullWidth(), 150), "and what is in it has the whole column");

    Page q;
    TNode& empty = q.add(&q.root, "table", {{"border-spacing", "10px"}});
    q.add(&empty, "table-column", {{"width", "50px"}});
    q.lay();
    checkBox("a table with a column alone", empty, {0, 0, 70, 0});
}

void testLoose() {
    printf("--- Tables: text and boxes loose in them ---\n");
    // They share an anonymous cell up to the next part of the table. (Text is
    // 10px a letter, on lines of 20px.)
    Page p;
    TNode& table = p.add(&p.root, "table", {{"border-spacing", "5px"}});
    p.words(table, " ");
    TNode& before = p.words(table, "abc ");
    TNode& box = p.add(&table, "inline-block", {{"width", "30px"}, {"height", "10px"}});
    TNode& row = p.add(&table, "table-row", {});
    p.words(row, " ");
    TNode& cell = p.cell(row, "20px", "10px");
    TNode& inRow = p.words(row, "de");
    TNode& after = p.words(table, "xy");
    p.lay();
    check(near(table.box.contentRect.width, 105) && near(table.box.contentRect.height, 80), "the table holds them");
    check(before.box.textRuns.size() == 1 && near(before.box.textRuns[0].x, 5) && near(before.box.textRuns[0].y, 5),
          "text of a table is in its first cell");
    checkBox("and the box after it on its line", box, {45, 11, 30, 10});
    checkBox("a cell is beside the text of its row", cell, {0, 0, 70, 20});
    check(inRow.box.textRuns.size() == 1 && near(inRow.box.textRuns[0].x, 75), "which is in another");
    check(after.box.textRuns.size() == 1 && near(after.box.textRuns[0].y, 55), "text after a row is in a row of its own");
}

void testBaselines() {
    printf("--- Tables: baselines ---\n");
    Page p;
    TNode& table = p.add(&p.root, "table", {});
    TNode& row = p.add(&table, "table-row", {});
    TNode& low = p.add(&row, "table-cell", {{"padding-top", "12px"}});
    p.words(low, "a");
    TNode& high = p.add(&row, "table-cell", {{"padding-bottom", "9px"}});
    TNode& word = p.words(high, "b");
    TNode& block = p.cell(row, "10px", "4px");
    TNode& top = p.add(&row, "table-cell", {{"vertical-align", "top"}});
    TNode& stays = p.words(top, "c");
    p.lay();
    // The first line of the lowest is at 12 + 16.
    checkBox("a row is as high as its cells on one baseline", row, {0, 0, 40, 41});
    check(near(word.box.textRuns.at(0).y, 12), "a cell's text comes down to its row's baseline");
    checkBox("a cell without a line stands on its contents' end", static_cast<TNode&>(*block.childNodes[0]), {0, 24, 10, 4});
    check(near(stays.box.textRuns.at(0).y, 0), "one aligned to the top stays there");

    Page q;
    TNode& line = q.add(&q.root, "inline-table", {});
    q.words(line, "abc");
    TNode& second = q.add(&line, "table-row", {});
    q.cell(second, "10px", "30px");
    TNode& beside = q.add(&q.root, "inline-block", {{"width", "10px"}, {"height", "10px"}});
    q.lay();
    checkBox("an inline table is on the line", line, {0, 0, 30, 50});
    checkBox("by its first row's baseline", beside, {30, 6, 10, 10});
}

} // namespace

void testTables() {
    testHeights();
    testCaptions();
    testRightToLeft();
    testPercentages();
    testTracks();
    testWidths();
    testLoose();
    testBaselines();
}
