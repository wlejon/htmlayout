// mtable: rows on their baselines, columns as wide as their widest cell, the
// whole centred on the math axis, with the spacing, alignment, line and frame
// attributes of MathML 3.

#include "css/length.h"
#include "layout/formatting_context.h"
#include "layout/math/math_build.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include <utility>

namespace htmlayout::layout::math {

namespace {

int spanOf(const LayoutNode* cell, const char* attribute, const char* html) {
    std::string_view v = cell->attribute(attribute);
    if (v.empty()) v = cell->attribute(html);
    int n = 0;
    for (const char c : v) {
        if (c < '0' || c > '9' || n > 1000) break;
        n = n * 10 + (c - '0');
    }
    return std::clamp(n, 1, 1000);
}

struct Cell {
    LayoutNode* node = nullptr;
    MathBoxPtr box;   // measured without its edges
    Edges edges;      // padding and border together
    size_t column = 0, columns = 1, rows = 1;
};
struct Row {
    LayoutNode* node = nullptr;
    std::vector<Cell> cells;
    float ascent = 0, descent = 0;
};

float leftEdge(const MathBox& b) { return b.margin.left + b.border.left + b.padding.left; }
float rightEdge(const MathBox& b) { return b.margin.right + b.border.right + b.padding.right; }
float topEdge(const MathBox& b) { return b.margin.top + b.border.top + b.padding.top; }
float bottomEdge(const MathBox& b) { return b.margin.bottom + b.border.bottom + b.padding.bottom; }

}  // namespace

void Builder::table(MathBox& b, const Face& f) {
    LayoutNode* n = b.node;
    std::vector<Row> rows;
    size_t columns = 0;
    std::vector<size_t> taken;   // rows still covered in each column by a cell above
    for (LayoutNode* rowNode : inFlow(n)) {
        if (tagOf(rowNode) != Tag::Mtr) continue;
        Row row;
        row.node = rowNode;
        size_t at = 0;
        const bool labelled = rowNode->tagName().size() > 3;   // mlabeledtr: its label is not shown
        bool label = labelled;
        for (LayoutNode* cellNode : inFlow(rowNode)) {
            if (label) {
                label = false;
                continue;
            }
            while (at < taken.size() && taken[at] > 0) ++at;
            Cell cell;
            cell.node = cellNode;
            cell.column = at;
            cell.columns = static_cast<size_t>(spanOf(cellNode, "columnspan", "colspan"));
            cell.rows = static_cast<size_t>(spanOf(cellNode, "rowspan", "rowspan"));
            at += cell.columns;
            if (taken.size() < at) taken.resize(at, 0);
            for (size_t c = cell.column; c < at; ++c) taken[c] = cell.rows;
            cell.box = element(cellNode);
            row.cells.push_back(std::move(cell));
        }
        for (size_t& t : taken)
            if (t > 0) --t;
        columns = std::max(columns, at);
        rows.push_back(std::move(row));
    }
    if (rows.empty()) return;

    const bool rtl = rightToLeft(n);   // the first column on the right
    // The spacing attributes stand for the cells' own padding: half on either
    // side of a gap, none at the table's edge.
    const std::vector<std::string_view> columnGaps = words(n->attribute("columnspacing"));
    const std::vector<std::string_view> rowGaps = words(n->attribute("rowspacing"));
    const auto columnGap = [&](size_t i) { return mathLength(nth(columnGaps, i), 0.8f * f.size, f.size, 0.8f * f.size); };
    const auto rowGap = [&](size_t i) {
        css::setLengthFontMetrics(0, f.xHeight);
        return mathLength(nth(rowGaps, i), f.xHeight, f.size, f.xHeight);
    };
    for (size_t r = 0; r < rows.size(); ++r) {
        for (Cell& cell : rows[r].cells) {
            Edges& p = cell.box->padding;
            const size_t last = cell.column + cell.columns;
            if (!columnGaps.empty()) {
                p.left = cell.column == 0 ? 0 : columnGap(cell.column - 1) / 2;
                p.right = last >= columns ? 0 : columnGap(last - 1) / 2;
                if (rtl) std::swap(p.left, p.right);
            }
            if (!rowGaps.empty()) {
                p.top = r == 0 ? 0 : rowGap(r - 1) / 2;
                p.bottom = r + cell.rows >= rows.size() ? 0 : rowGap(r + cell.rows - 1) / 2;
            }
            cell.box->width = cell.box->contentWidth + leftEdge(*cell.box) + rightEdge(*cell.box);
            cell.box->ascent = cell.box->contentAscent + topEdge(*cell.box);
            cell.box->descent = cell.box->contentDescent + bottomEdge(*cell.box);
        }
    }

    // Columns: single cells first, then what a spanning cell still wants is
    // shared among its columns.
    std::vector<float> widths(columns, 0);
    for (const Row& row : rows)
        for (const Cell& cell : row.cells)
            if (cell.columns == 1) widths[cell.column] = std::max(widths[cell.column], cell.box->width);
    for (const Row& row : rows)
        for (const Cell& cell : row.cells) {
            if (cell.columns == 1) continue;
            float have = 0;
            for (size_t c = 0; c < cell.columns; ++c) have += widths[cell.column + c];
            const float more = (cell.box->width - have) / static_cast<float>(cell.columns);
            if (more > 0)
                for (size_t c = 0; c < cell.columns; ++c) widths[cell.column + c] += more;
        }
    if (columns > 0 && flag(n->attribute("equalcolumns"), false))
        std::fill(widths.begin(), widths.end(), *std::max_element(widths.begin(), widths.end()));
    std::vector<float> lefts(columns + 1, 0);
    for (size_t c = 0; c < columns; ++c) lefts[c + 1] = lefts[c] + widths[c];

    // How a cell stands in its column and its row: by its own attribute, its
    // row's, the table's, or its style.
    const std::vector<std::string_view> tableColumns = words(n->attribute("columnalign"));
    const std::vector<std::string_view> tableRows = words(n->attribute("rowalign"));
    const auto columnAlign = [&](const Row& row, const Cell& cell) -> std::string_view {
        if (const std::string_view own = cell.node->attribute("columnalign"); !own.empty()) return own;
        if (const auto list = words(row.node->attribute("columnalign")); !list.empty()) return nth(list, cell.column);
        if (!tableColumns.empty()) return nth(tableColumns, cell.column);
        return styleVal(cell.node, Prop::TextAlign);
    };
    const auto rowAlign = [&](size_t r, const Cell& cell) -> std::string_view {
        if (const std::string_view own = cell.node->attribute("rowalign"); !own.empty()) return own;
        if (const std::string_view row = rows[r].node->attribute("rowalign"); !row.empty()) return row;
        return nth(tableRows, r);
    };
    const auto onBaseline = [&](size_t r, const Cell& cell) {
        const std::string_view a = rowAlign(r, cell);
        return a != "top" && a != "bottom" && a != "center";
    };

    // Rows: the cells on the baseline give a row its ascent and descent; the
    // rest only have to fit.
    for (size_t r = 0; r < rows.size(); ++r) {
        Row& row = rows[r];
        for (const Cell& cell : row.cells) {
            if (cell.rows > 1 || !onBaseline(r, cell)) continue;
            row.ascent = std::max(row.ascent, cell.box->ascent);
            row.descent = std::max(row.descent, cell.box->descent);
        }
        for (const Cell& cell : row.cells) {
            if (cell.rows > 1 || onBaseline(r, cell)) continue;
            const float lack = cell.box->ascent + cell.box->descent - (row.ascent + row.descent);
            if (lack <= 0) continue;
            row.ascent += lack / 2;
            row.descent += lack / 2;
        }
    }
    if (flag(n->attribute("equalrows"), false)) {
        float tallest = 0;
        for (const Row& row : rows) tallest = std::max(tallest, row.ascent + row.descent);
        for (Row& row : rows) {
            const float lack = tallest - row.ascent - row.descent;
            row.ascent += lack / 2;
            row.descent += lack / 2;
        }
    }
    for (size_t r = 0; r < rows.size(); ++r)
        for (const Cell& cell : rows[r].cells) {
            if (cell.rows == 1) continue;
            const size_t end = std::min(r + cell.rows, rows.size());
            float have = 0;
            for (size_t i = r; i < end; ++i) have += rows[i].ascent + rows[i].descent;
            const float lack = cell.box->ascent + cell.box->descent - have;
            if (lack > 0) rows[end - 1].descent += lack;
        }

    const std::string_view frame = n->attribute("frame");
    const bool framed = equalsNoCase(frame, "solid") || equalsNoCase(frame, "dashed");
    const float rule = std::max(1.0f, f.constant(Constant::FractionRuleThickness));
    float sideways = 0, upright = 0;
    if (framed) {
        const std::vector<std::string_view> spacing = words(n->attribute("framespacing"));
        sideways = rule + mathLength(nth(spacing, 0), 0.4f * f.size, f.size, 0.4f * f.size);
        upright = rule + mathLength(nth(spacing, 1), 0.5f * f.xHeight, f.size, 0.5f * f.xHeight);
    }

    float height = 2 * upright;
    for (const Row& row : rows) height += row.ascent + row.descent;
    const float inner = lefts.back();
    b.contentWidth = inner + 2 * sideways;

    // Which line of the table is on the baseline: its middle on the axis,
    // unless `align` says otherwise ("baseline 1" is the first row's).
    const std::vector<std::string_view> align = words(n->attribute("align"));
    float ascent = height / 2 + f.constant(Constant::AxisHeight);
    if (!align.empty()) {
        int which = 0;
        if (align.size() > 1) which = std::atoi(std::string(align[1]).c_str());
        if (which < 0) which += static_cast<int>(rows.size()) + 1;
        if (which >= 1 && which <= static_cast<int>(rows.size())) {
            float y = upright;
            for (int i = 0; i + 1 < which; ++i) y += rows[static_cast<size_t>(i)].ascent + rows[static_cast<size_t>(i)].descent;
            const Row& row = rows[static_cast<size_t>(which - 1)];
            const float tall = row.ascent + row.descent;
            ascent = align[0] == "top" ? y : align[0] == "bottom" ? y + tall
                     : align[0] == "center" ? y + tall / 2
                                            : y + row.ascent;
        } else if (align[0] == "top") {
            ascent = 0;
        } else if (align[0] == "bottom") {
            ascent = height;
        } else if (align[0] == "center" || align[0] == "baseline") {
            ascent = height / 2;
        }
    }
    b.contentAscent = ascent;
    b.contentDescent = height - ascent;

    // Lines and frame.
    const std::vector<std::string_view> columnLines = words(n->attribute("columnlines"));
    const std::vector<std::string_view> rowLines = words(n->attribute("rowlines"));
    const auto drawn = [](std::string_view style) { return !style.empty() && !equalsNoCase(style, "none"); };
    for (size_t c = 1; c < columns; ++c)
        if (drawn(nth(columnLines, c - 1)))
            b.paint.rules.push_back({sideways + lefts[c] - rule / 2, -ascent, rule, height});
    if (framed) {
        b.paint.rules.push_back({0, -ascent, b.contentWidth, rule});
        b.paint.rules.push_back({0, height - ascent - rule, b.contentWidth, rule});
        b.paint.rules.push_back({0, -ascent, rule, height});
        b.paint.rules.push_back({b.contentWidth - rule, -ascent, rule, height});
    }

    float y = upright - ascent;  // the top of the row, from the table's baseline
    for (size_t r = 0; r < rows.size(); ++r) {
        Row& row = rows[r];
        const float tall = row.ascent + row.descent;
        if (r > 0 && drawn(nth(rowLines, r - 1))) b.paint.rules.push_back({0, y - rule / 2, b.contentWidth, rule});
        auto rowBox = std::make_unique<MathBox>();
        rowBox->node = row.node;
        rowBox->x = sideways;
        rowBox->y = y + row.ascent;
        rowBox->width = rowBox->contentWidth = inner;
        rowBox->ascent = rowBox->contentAscent = row.ascent;
        rowBox->descent = rowBox->contentDescent = row.descent;
        for (Cell& cell : row.cells) {
            MathBox& c = *cell.box;
            float cellHeight = 0;
            for (size_t i = r; i < std::min(r + cell.rows, rows.size()); ++i) cellHeight += rows[i].ascent + rows[i].descent;
            const float cellWidth = lefts[cell.column + cell.columns] - lefts[cell.column];

            // Its box fills its place in the grid; what is in it is moved.
            const std::string_view across = columnAlign(row, cell);
            const float room = cellWidth - c.width;
            const bool toLeft = across == "left" || (across == "start" && !rtl) || (across == "end" && rtl);
            const bool toRight = across == "right" || (across == "end" && !rtl) || (across == "start" && rtl);
            shiftInside(c, toLeft ? 0 : toRight ? room : room / 2, 0);
            c.contentWidth += room;
            c.width = cellWidth;

            // Its baseline, from the top of the row.
            const std::string_view along = rowAlign(r, cell);
            const float spare = cellHeight - c.ascent - c.descent;
            float baseline = row.ascent;
            if (along == "top") baseline = c.ascent;
            else if (along == "bottom") baseline = c.ascent + spare;
            else if (along == "center" || cell.rows > 1) baseline = c.ascent + spare / 2;
            c.contentAscent = baseline - topEdge(c);
            c.contentDescent = cellHeight - baseline - bottomEdge(c);
            c.ascent = baseline;
            c.descent = cellHeight - baseline;
            c.x = lefts[cell.column];
            if (rtl) c.x = inner - c.x - c.width;
            c.y = baseline - row.ascent;
            rowBox->children.push_back(std::move(cell.box));
        }
        b.children.push_back(std::move(rowBox));
        y += tall;
    }
}

}  // namespace htmlayout::layout::math
