#include "layout/table.h"
#include "layout/table_structure.h"
#include "layout/formatting_context.h"
#include "layout/style_util.h"
#include "layout/style_cache.h"
#include <algorithm>
#include <span>
#include <string>
#include <vector>

namespace htmlayout::layout {

using layout::styleVal;

namespace {

// One table while it is laid out: its columns, then its cells and rows, then
// where everything is.
class TableLayout {
public:
    TableLayout(LayoutNode* node, float availableWidth, TextMetrics& metrics)
        : node_(node), box_(node->box), available_(availableWidth), metrics_(metrics) {}

    void run() {
        // A height is there on entry when a flex or grid container or the
        // absolute pass has settled one; otherwise it is what this table came
        // to when it was last laid out in this pass.
        if (box_.contentRect.height > 0.0f && box_.contentRect.height != box_.flowHeight) preset_ = box_.contentRect.height;
        fontSize_ = resolveLength(styleVal(node_, Prop::FontSize), 16.0f, 16.0f);
        if (fontSize_ <= 0.0f) fontSize_ = 16.0f;
        const float edgesOf = edgeBasis(node_, available_);
        box_.margin = resolveEdges(node_, kMarginProps, edgesOf, fontSize_);
        ts_ = buildTableStructure(node_, available_, metrics_);
        // In border-collapse mode the border is drawn on the cells' edges and
        // overlaps them: its outer half is within the content box.
        const TableEdges edges = tableEdges(node_, edgesOf, fontSize_);
        box_.padding = edges.padding;
        box_.border = edges.border;
        edgesH_ = box_.padding.left + box_.padding.right + box_.border.left + box_.border.right;
        edgesV_ = box_.padding.top + box_.padding.bottom + box_.border.top + box_.border.bottom;
        if (cols() > 0) {
            spacingH_ = ts_.borderSpacingH;
            spacingV_ = ts_.borderSpacingV;
        }

        sizeColumns();
        layoutCaptions();
        measureRows();
        shareHeight();
        placeRows();
        placeColumns();
        placeCells();
        if (styleVal(node_, Prop::Display) == "table") shareInlineMargins(node_, available_);
    }

private:
    bool borderBox() const { return styleVal(node_, Prop::BoxSizing) == "border-box"; }
    size_t cols() const { return ts_.numCols; }
    size_t rowCount() const { return ts_.numRows; }
    float insetH() const { return ts_.collapseInset.left + ts_.collapseInset.right; }
    float insetV() const { return ts_.collapseInset.top + ts_.collapseInset.bottom; }

    float spanned(const std::vector<TableTrack>& tracks, size_t first, size_t count, float spacing) const {
        return spannedTrackSize(std::span<const TableTrack>(tracks).subspan(first, count), spacing);
    }

    // ---- Widths ----

    void sizeColumns() {
        const std::vector<TableColumn> columns = usesFixedLayout(node_) ? fixedTableColumns(ts_) : ts_.columns;
        const float beside = widthBesideColumns(ts_, columns);
        const float least = std::max(columnsMinWidth(columns) + beside, ts_.captionMin - edgesH_);
        const float room = std::max(0.0f, available_ - box_.margin.left - box_.margin.right - edgesH_);

        const std::string& asked = styleVal(node_, Prop::Width);
        if (node_->overrideContentWidth >= 0.0f) {
            // The width a flex container or the absolute pass settled on.
            width_ = node_->overrideContentWidth;
        } else {
            if (asked.empty() || asked == "auto" || asked == "fit-content") {
                // Shrink-to-fit, where the percentages have a say as well.
                width_ = std::min(room, columnsPercentWidth(columns) + beside);
            } else if (isIntrinsicSizingKeyword(asked) || isStretchKeyword(asked)) {
                width_ = intrinsicKeywordWidth(node_, asked, room, metrics_);
            } else {
                width_ = resolveLength(asked, available_, fontSize_);
                width_ += borderBox() ? -edgesH_ : insetH();
            }
            // (The outer halves of collapsed borders are beside a content width.)
            const float inset = borderBox() ? 0.0f : insetH();
            width_ = holdWidth(node_, std::max(0.0f, width_ - inset), available_, fontSize_, metrics_) + inset;
        }
        width_ = std::max(width_, least);
        // What percentages of the cells' padding are of.
        cellBasis_ = std::max(0.0f, width_ - insetH());

        const std::vector<float> widths = shareColumnWidth(columns, std::max(0.0f, width_ - beside));
        for (size_t c = 0; c < cols(); c++) {
            const bool hidden = c < ts_.colInfos.size() && ts_.colInfos[c].hidden;
            wholeCols_.push_back({widths[c], columns[c].merged});
            shownCols_.push_back({widths[c], columns[c].merged || hidden});
            if (hidden && !columns[c].merged) width_ = std::max(0.0f, width_ - widths[c] - spacingH_);
        }
    }

    // ---- Captions ----

    // They stand outside the table's border, as wide as it is with it.
    void layoutCaptions() {
        for (LayoutNode* caption : ts_.captions) {
            layoutNode(caption, width_ + edgesH_, metrics_);
            const float height = caption->box.fullHeight() + caption->box.margin.top + caption->box.margin.bottom;
            (atBottom(caption) ? below_ : above_) += height;
        }
        box_.captionsAbove = above_;
        box_.captionsBelow = below_;
        float top = -box_.padding.top - box_.border.top;
        for (LayoutNode* caption : ts_.captions)
            if (!atBottom(caption)) placeCaption(caption, top);
    }

    static bool atBottom(const LayoutNode* caption) { return styleVal(caption, Prop::CaptionSide) == "bottom"; }

    void placeCaption(LayoutNode* caption, float& y) const {
        LayoutBox& b = caption->box;
        b.contentRect.x = b.margin.left + b.padding.left + b.border.left - box_.padding.left - box_.border.left;
        b.contentRect.y = y + b.margin.top + b.padding.top + b.border.top;
        y += b.fullHeight() + b.margin.top + b.margin.bottom;
    }

    // ---- Heights ----

    // Lays a cell out over its columns; `height` is its content height where
    // that is settled. Otherwise it is as high as what is in it, whatever
    // height it is given.
    void layoutCell(const CellInfo& ci, float height) {
        LayoutNode* cell = ci.node;
        const float width = spanned(wholeCols_, ci.gridCol, ci.colspan, spacingH_);
        float layoutWidth = width;
        Edges half;
        if (ts_.collapse) {
            // The cell flows its content inside its whole border, but has only
            // half of each shared one: it is given the difference besides.
            cellSharedHalfBorders(ts_, cell, ci.gridRow, ci.gridCol, ci.colspan, ci.rowspan,
                                  half.left, half.right, half.top, half.bottom);
            layoutWidth += getCellBorderL(cell, ts_.fontSize) + getCellBorderR(cell, ts_.fontSize) - half.left - half.right;
        }
        cell->availableHeight = 0.0f;
        setEdgeBasis(cell, cellBasis_);
        // (A table may be laid out more than once in a pass, and leaves its
        // cells stretched.)
        cell->box.contentRect.width = 0.0f;
        cell->box.contentRect.height = std::max(0.0f, height);
        cell->box.clampHidden = false;
        cell->overrideContentHeight = height;
        layoutNode(cell, layoutWidth, metrics_);
        cell->overrideContentHeight = -1.0f;
        LayoutBox& b = cell->box;
        if (ts_.collapse) b.border = half;
        // A width on a cell is for its columns; the cell fills them.
        b.contentRect.width = std::max(0.0f, width - b.padding.left - b.padding.right - b.border.left - b.border.right -
                                                 b.margin.left - b.margin.right);
    }

    static float edgesV(const LayoutBox& b) {
        return b.margin.top + b.margin.bottom + b.padding.top + b.padding.bottom + b.border.top + b.border.bottom;
    }

    // The least border box a cell can have: its contents moved down to the
    // row's baseline, or the height it is given.
    float cellHeight(const CellInfo& ci) const {
        const LayoutBox& b = ci.node->box;
        float height = belowBaseline(ci) + std::max(b.contentRect.height, b.flowHeight) + edgesV(b);
        if (const float given = tableLength(ci.node, Prop::Height, cellFontSize(ci.node, fontSize_)).px; given >= 0.0f)
            height = std::max(height, styleVal(ci.node, Prop::BoxSizing) == "border-box" ? given : given + edgesV(b));
        return height;
    }

    // How far below its top a cell has the baseline it shares with those of its
    // row that are aligned by it: its first line's, or the end of contents
    // without one. None for a cell aligned otherwise, or empty.
    static float baselineOf(const LayoutNode* cell) {
        const std::string& align = styleVal(cell, Prop::VerticalAlign);
        if (align == "top" || align == "middle" || align == "bottom") return kNoBaseline;
        const LayoutBox& b = cell->box;
        const float top = b.border.top + b.padding.top;
        if (hasBaseline(b.firstBaselineOffset)) return top + b.firstBaselineOffset;
        const auto isThere = [](const LayoutNode* child) {
            if (child->isTextNode()) return !child->box.textRuns.empty();
            const std::string& position = styleVal(child, Prop::Position);
            return styleVal(child, Prop::Display) != "none" && position != "absolute" && position != "fixed";
        };
        const std::vector<LayoutNode*> children = getLayoutChildren(const_cast<LayoutNode*>(cell));
        return std::any_of(children.begin(), children.end(), isThere) ? top + std::max(0.0f, b.flowHeight) : kNoBaseline;
    }

    void findRowBaselines() {
        rowBaselines_.assign(rowCount(), kNoBaseline);
        for (const CellInfo& ci : ts_.cellInfos) {
            float& shared = rowBaselines_[ci.gridRow];
            shared = std::max(shared, baselineOf(ci.node));
        }
    }

    // How far a cell's contents move down to its row's.
    float belowBaseline(const CellInfo& ci) const {
        const float own = baselineOf(ci.node);
        return hasBaseline(own) ? std::max(0.0f, rowBaselines_[ci.gridRow] - own) : 0.0f;
    }

    void measureRows() {
        rows_.resize(rowCount());
        for (size_t r = 0; r < rowCount(); r++) {
            if (LayoutNode* row = ts_.rows[r].rowNode) ask(row, rows_[r].height, rows_[r].percent, rows_[r].constrained);
        }
        std::vector<const CellInfo*> tall;
        for (const CellInfo& ci : ts_.cellInfos) {
            // The cell is stretched and its content moved below, and in
            // collapse mode its border overwritten: it is laid out afresh each
            // time the table is (what is in it may still be reused).
            ci.node->box.dirty = true;
            layoutCell(ci, LayoutNode::kHeightAsAuto);
        }
        findRowBaselines();
        for (const CellInfo& ci : ts_.cellInfos) {
            TableRowMeasure& row = rows_[ci.gridRow];
            if (ci.rowspan > 1) {
                tall.push_back(&ci);
                row.startsSpan = true;
                continue;
            }
            row.height = std::max(row.height, cellHeight(ci));
            float unused = 0.0f;
            ask(ci.node, unused, row.percent, row.constrained);
        }

        std::stable_sort(tall.begin(), tall.end(), [](const CellInfo* a, const CellInfo* b) {
            return a->gridRow != b->gridRow ? a->gridRow < b->gridRow : a->rowspan < b->rowspan;
        });
        for (const CellInfo* ci : tall) {
            const std::span<TableRowMeasure> over = std::span<TableRowMeasure>(rows_).subspan(ci->gridRow, ci->rowspan);
            shareSpanHeight(over, cellHeight(*ci) - rowsHeight(over));
        }
    }

    // The height a row or cell sets: a length, or a part of what is above it.
    void ask(LayoutNode* part, float& height, float& percent, bool& constrained) const {
        const TableLength given = tableLength(part, Prop::Height, cellFontSize(part, fontSize_));
        if (given.px >= 0.0f) {
            height = std::max(height, given.px);
            constrained = true;
        }
        percent = std::max(percent, given.percent);
    }

    float rowsHeight(std::span<const TableRowMeasure> rows) const {
        float sum = 0.0f;
        for (const TableRowMeasure& row : rows) sum += row.height;
        return rows.empty() ? 0.0f : sum + spacingV_ * static_cast<float>(rows.size() - 1);
    }

    // The height asked of the rows and what surrounds them; negative for none.
    float askedHeight() const {
        const auto resolved = [&](Prop p) {
            const float h = resolveHeight(node_, styleVal(node_, p), fontSize_);
            return h < 0.0f ? -1.0f : std::max(0.0f, borderBox() ? h - edgesV_ : h + insetV());
        };
        float height = resolved(Prop::Height);
        if (height < 0.0f && preset_ >= 0.0f) return std::max(0.0f, preset_ - above_ - below_);
        if (const float hi = resolved(Prop::MaxHeight); hi >= 0.0f && height >= 0.0f) height = std::min(height, hi);
        return std::max(height, resolved(Prop::MinHeight));
    }

    // Gives the row groups, and in them the rows, the height the table and the
    // groups are set beyond what the cells need.
    void shareHeight() {
        const std::vector<TableSection>& sections = ts_.sections;
        std::vector<TableSectionMeasure> measures(sections.size());
        const auto rowsOf = [&](size_t s) {
            return std::span<TableRowMeasure>(rows_).subspan(sections[s].firstRow, sections[s].rowCount);
        };
        float natural = insetV();
        for (size_t s = 0; s < sections.size(); s++) {
            const std::span<TableRowMeasure> rows = rowsOf(s);
            TableSectionMeasure& m = measures[s];
            m.height = rowsHeight(rows);
            m.constrained = std::all_of(rows.begin(), rows.end(), [](const TableRowMeasure& r) { return r.constrained; });
            if (LayoutNode* group = sections[s].groupNode) {
                const std::string& display = styleVal(group, Prop::Display);
                m.body = display != "table-header-group" && display != "table-footer-group";
                const float before = m.height;
                ask(group, m.height, m.percent, m.constrained);
                shareRowHeight(rows, m.height - before, m.height);
            }
            natural += m.height + spacingV_;
        }
        if (!sections.empty()) natural += spacingV_;
        natural_ = natural + above_ + below_;

        // Groups without rows are as high as they are set, and what is there
        // without a column keeps the spacing of one off the table's height.
        if (rowCount() == 0)
            for (const EmptyGroup& group : ts_.emptyGroups) natural += std::max(0.0f, tableLength(group.node, Prop::Height, fontSize_).px);
        natural_ = natural + above_ + below_;
        asked_ = askedHeight();
        unspaced_ = cols() == 0 ? std::min(2.0f * ts_.borderSpacingV, std::max(0.0f, asked_ - natural)) : 0.0f;
        if (asked_ > natural) {
            const float around = insetV() + (sections.empty() ? 0.0f : spacingV_ * static_cast<float>(sections.size() + 1));
            std::vector<float> before;
            for (const TableSectionMeasure& m : measures) before.push_back(m.height);
            shareSectionHeight(measures, asked_ - natural - unspaced_, asked_ - around);
            for (size_t s = 0; s < sections.size(); s++)
                shareRowHeight(rowsOf(s), measures[s].height - before[s], measures[s].height);
        }
        for (size_t r = 0; r < rowCount(); r++) {
            const TableRow& row = ts_.rows[r];
            const LayoutNode* part = row.rowNode ? row.rowNode : row.groupNode;
            const bool hidden = part && styleVal(part, Prop::Visibility) == "collapse";
            wholeRows_.push_back({rows_[r].height, false});
            shownRows_.push_back({rows_[r].height, hidden});
            anyRowHidden_ = anyRowHidden_ || hidden;
        }
    }

    // ---- Places ----

    // The box of a row, row group or column: it has no edges of its own.
    static void setPart(LayoutNode* part, const Rect& rect) {
        part->box.margin = part->box.padding = part->box.border = {};
        part->box.contentRect = rect;
        part->lastLayoutPass = currentLayoutPass();
    }

    void placeRows() {
        // The grid starts inside the outer half of the collapsed border, and
        // the row groups at the first column.
        const float top = above_ + ts_.collapseInset.top;
        float end = top;
        rowAt_ = placeTableTracks(shownRows_, spacingV_, top, false, end);
        const float used = end + ts_.collapseInset.bottom - above_;
        gridHeight_ = anyRowHidden_ ? used : std::max({used, asked_, natural_ - above_ - below_});
        partsX_ = spacingH_ + ts_.collapseInset.left;
        const float partsWidth = std::max(0.0f, width_ - 2.0f * spacingH_ - insetH());

        for (const RowGroup& group : ts_.rowGroups) {
            const size_t count = group.lastRow - group.firstRow + 1;
            size_t first = group.firstRow;
            while (first < group.lastRow && shownRows_[first].absent) ++first;
            setPart(group.node, {partsX_, rowAt_[first], partsWidth, spanned(shownRows_, group.firstRow, count, spacingV_)});
        }
        // One without rows is where they would be.
        for (const EmptyGroup& group : ts_.emptyGroups) {
            const float y = group.before < rowCount() ? rowAt_[group.before] - spacingV_
                          : rowCount() > 0            ? end - spacingV_
                                                      : top;
            const bool alone = rowCount() == 0 && &group == &ts_.emptyGroups.front();
            setPart(group.node, {partsX_, y, partsWidth, alone ? std::max(0.0f, std::max(asked_, natural_ - above_ - below_) - unspaced_) : 0.0f});
        }
        // A row is placed in its group, where it has one.
        for (size_t r = 0; r < rowCount(); r++) {
            const TableRow& row = ts_.rows[r];
            if (!row.rowNode) continue;
            const float height = shownRows_[r].absent ? 0.0f : shownRows_[r].size;
            if (row.groupNode) setPart(row.rowNode, {0.0f, rowAt_[r] - row.groupNode->box.contentRect.y, partsWidth, height});
            else setPart(row.rowNode, {partsX_, rowAt_[r], partsWidth, height});
        }
    }

    // <col> and <colgroup> boxes are the bands of their columns, as high as the
    // rows.
    void placeColumns() {
        float end = 0.0f;
        colAt_ = placeTableTracks(shownCols_, spacingH_, ts_.collapseInset.left,
                                  styleVal(node_, Prop::Direction) == "rtl", end);
        const float top = rowCount() > 0 ? rowAt_[0] : 0.0f;
        const float height = rowCount() > 0 ? spanned(shownRows_, 0, rowCount(), spacingV_) : 0.0f;
        const size_t placed = std::min(ts_.colInfos.size(), cols());

        // The columns [i, j) of `same` as one band.
        const auto band = [&](size_t i, size_t j) {
            float lo = colAt_[i], hi = lo;
            bool any = false;
            for (size_t c = i; c < j; c++) {
                if (shownCols_[c].absent) continue;
                lo = any ? std::min(lo, colAt_[c]) : colAt_[c];
                hi = any ? std::max(hi, colAt_[c] + shownCols_[c].size) : colAt_[c] + shownCols_[c].size;
                any = true;
            }
            return Rect{lo, top, hi - lo, height};
        };
        // (At the table's corner.)
        const auto clear = [this](LayoutNode* part) {
            part->box = LayoutBox{};
            part->box.contentRect.x = -box_.padding.left - box_.border.left;
            part->box.contentRect.y = -box_.padding.top - box_.border.top;
            part->lastLayoutPass = currentLayoutPass();
        };
        // Columns of a table without rows have no place.
        for (size_t i = placed; i < ts_.colInfos.size(); i++)
            if (LayoutNode* col = ts_.colInfos[i].colNode) clear(col);
        for (LayoutNode* group : ts_.colGroups) {
            size_t first = 0;
            while (first < placed && ts_.colInfos[first].colGroupNode != group) ++first;
            size_t last = first;
            while (last < placed && ts_.colInfos[last].colGroupNode == group) ++last;
            if (first == last) clear(group);
            else setPart(group, band(first, last));
        }
        for (size_t i = 0; i < placed;) {
            LayoutNode* col = ts_.colInfos[i].colNode;
            size_t j = i + 1;
            while (col && j < placed && ts_.colInfos[j].colNode == col) ++j;
            const bool none = std::all_of(wholeCols_.begin() + i, wholeCols_.begin() + j, [](const TableTrack& t) { return t.absent; });
            if (col && none) {
                clear(col);
            } else if (col) {
                Rect r = band(i, j);
                if (r.width <= 0.0f || r.height <= 0.0f) {   // no area: not down among the rows
                    r.y = -box_.padding.top - box_.border.top;
                    r.height = 0.0f;
                }
                if (const LayoutNode* group = ts_.colInfos[i].colGroupNode) {
                    r.x -= group->box.contentRect.x;
                    r.y -= group->box.contentRect.y;
                }
                setPart(col, r);
            }
            i = j;
        }
    }

    // How far down the contents of the first row's cells can reach.
    float firstRowEnd() const {
        float end = 0.0f;
        for (const CellInfo& ci : ts_.cellInfos)
            if (ci.gridRow == 0) end = std::max(end, shownRows_[0].size - ci.node->box.padding.bottom - ci.node->box.border.bottom);
        return end;
    }

    // Whether what is in a cell depends on the height the cell comes to.
    static bool wantsHeight(LayoutNode* cell) {
        for (LayoutNode* child : getLayoutChildren(cell)) {
            if (child->isTextNode()) continue;
            for (Prop p : {Prop::Height, Prop::MinHeight, Prop::MaxHeight}) {
                const std::string& v = styleVal(child, p);
                if (v.find('%') != std::string::npos || isStretchKeyword(v)) return true;
            }
        }
        return false;
    }

    // The content height a cell is given, no less than its own.
    float wholeHeight(const CellInfo& ci) const {
        const LayoutBox& b = ci.node->box;
        return std::max(b.contentRect.height, spanned(wholeRows_, ci.gridRow, ci.rowspan, spacingV_) - edgesV(b));
    }

    void placeCells() {
        // That height is one percentages in it are of where the cell sets a
        // height, or the table does and that made the cell higher.
        const std::string& own = styleVal(node_, Prop::Height);
        const bool tableSets = !own.empty() && own != "auto";
        bool again = false;
        for (const CellInfo& ci : ts_.cellInfos) {
            const bool sets = tableLength(ci.node, Prop::Height, fontSize_).px >= 0.0f ||
                              (tableSets && wholeHeight(ci) > ci.node->box.contentRect.height + 0.01f);
            if (!sets || !wantsHeight(ci.node)) continue;
            layoutCell(ci, wholeHeight(ci));
            again = true;
        }
        if (again) findRowBaselines();

        for (const CellInfo& ci : ts_.cellInfos) {
            LayoutNode* cell = ci.node;
            LayoutBox& b = cell->box;
            const float whole = wholeHeight(ci);
            if (hasBaseline(baselineOf(cell))) shiftContentY(cell, belowBaseline(ci));
            else alignContent(cell, whole);
            b.contentRect.height = whole;
            hideInCollapsed(ci);

            // Its place is about its parent: the row, the group of an anonymous
            // row, or the table.
            const TableRow& row = ts_.rows[ci.gridRow];
            float x = colAt_[ci.gridCol], y = rowAt_[ci.gridRow];
            // (From right to left the last column it is over is the first.)
            for (size_t c = ci.gridCol; c < ci.gridCol + ci.colspan; c++)
                if (!shownCols_[c].absent) x = std::min(x, colAt_[c]);
            if (row.rowNode) {
                x -= partsX_;
                y = 0.0f;
            } else if (row.groupNode) {
                x -= partsX_;
                y -= row.groupNode->box.contentRect.y;
            }
            b.contentRect.x = x + b.margin.left + b.padding.left + b.border.left;
            b.contentRect.y = y + b.margin.top + b.padding.top + b.border.top;
            cell->lastLayoutPass = currentLayoutPass();
        }
        for (const auto& cell : ts_.anonymousCells) cell->placeChildren();

        float y = above_ + gridHeight_ + box_.padding.bottom + box_.border.bottom;
        for (LayoutNode* caption : ts_.captions)
            if (atBottom(caption)) placeCaption(caption, y);
        box_.contentRect.width = width_;
        box_.contentRect.height = above_ + gridHeight_ + below_;
        box_.flowHeight = natural_;
        // The table's baseline is its first row's, or that row's end.
        box_.baselineOffset = box_.firstBaselineOffset = kNoBaseline;
        if (rowCount() > 0)
            box_.baselineOffset = box_.firstBaselineOffset =
                rowAt_[0] + (hasBaseline(rowBaselines_[0]) ? rowBaselines_[0] : firstRowEnd());
    }

    // Moves the content of a cell this high to where vertical-align has it.
    static void alignContent(LayoutNode* cell, float height) {
        // The height of the line boxes, not of the boxes in them: a 14px
        // inline-block on a 20px line is centred with its line.
        float content = std::max(0.0f, cell->box.flowHeight);
        if (cell->box.flowHeight < 0.0f) for (const LayoutNode* child : getLayoutChildren(cell)) {
            if (!child->isTextNode()) {
                // (Placed after the table is.)
                const std::string& position = styleVal(child, Prop::Position);
                if (position == "absolute" || position == "fixed") continue;
            }
            const LayoutBox& c = child->box;
            content = std::max(content, c.contentRect.y + c.contentRect.height + c.padding.bottom + c.border.bottom + c.margin.bottom);
        }
        const float spare = height - content;
        if (spare <= 0.0f) return;
        const std::string& align = styleVal(cell, Prop::VerticalAlign);
        if (align == "middle") shiftContentY(cell, spare / 2.0f);
        else if (align == "bottom") shiftContentY(cell, spare);
    }

    // Takes the rows and columns with `visibility: collapse` off a cell; one
    // that is in no other is not drawn.
    void hideInCollapsed(const CellInfo& ci) {
        LayoutBox& b = ci.node->box;
        const auto cut = [](const std::vector<TableTrack>& whole, const std::vector<TableTrack>& shown, size_t first,
                            size_t count, bool& all) {
            bool any = false;
            all = true;
            for (size_t i = first; i < first + count; i++) {
                any = any || shown[i].absent != whole[i].absent;
                all = all && shown[i].absent;
            }
            all = all && any;
            return any;
        };
        bool all = false;
        if (cut(wholeCols_, shownCols_, ci.gridCol, ci.colspan, all)) {
            const float edges = b.margin.left + b.margin.right + b.padding.left + b.padding.right + b.border.left + b.border.right;
            b.contentRect.width = std::max(0.0f, spanned(shownCols_, ci.gridCol, ci.colspan, spacingH_) - edges);
            if (all) b.clampHidden = true;
        }
        if (cut(wholeRows_, shownRows_, ci.gridRow, ci.rowspan, all)) {
            b.contentRect.height = std::max(0.0f, spanned(shownRows_, ci.gridRow, ci.rowspan, spacingV_) - edgesV(b));
            if (all) b.clampHidden = true;
        }
    }

    LayoutNode* node_;
    LayoutBox& box_;
    const float available_;
    TextMetrics& metrics_;
    TableStructure ts_;
    float fontSize_ = 16.0f;
    float edgesH_ = 0.0f, edgesV_ = 0.0f;       // the table's own padding and border
    float spacingH_ = 0.0f, spacingV_ = 0.0f;
    float preset_ = -1.0f;                      // the content height settled outside
    float width_ = 0.0f, cellBasis_ = 0.0f;
    float above_ = 0.0f, below_ = 0.0f;         // the heights of the captions
    float unspaced_ = 0.0f;
    float asked_ = -1.0f, natural_ = 0.0f, gridHeight_ = 0.0f;
    float partsX_ = 0.0f;                       // where rows and row groups start
    std::vector<TableRowMeasure> rows_;
    std::vector<float> rowBaselines_;           // below the top of each row
    // The tracks as they are sized, and without the collapsed ones.
    std::vector<TableTrack> wholeCols_, shownCols_, wholeRows_, shownRows_;
    std::vector<float> colAt_, rowAt_;
    bool anyRowHidden_ = false;
};

} // namespace

void layoutTable(LayoutNode* node, float availableWidth, TextMetrics& metrics) {
    if (node) TableLayout(node, availableWidth, metrics).run();
}

} // namespace htmlayout::layout
