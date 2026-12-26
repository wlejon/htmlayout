#include "layout/table_sizing.h"
#include <algorithm>

namespace htmlayout::layout {

namespace {

// Adds `extra` to the items `takes` picks, in proportion to `weight`, or evenly
// when their weights come to nothing. False when it picks none.
template <typename Items, typename Takes, typename Weight, typename Add>
bool shareOut(Items& items, float extra, Takes takes, Weight weight, Add add) {
    float total = 0.0f;
    size_t count = 0;
    for (size_t i = 0; i < items.size(); i++) {
        if (!takes(i)) continue;
        total += weight(i);
        ++count;
    }
    if (count == 0) return false;
    for (size_t i = 0; i < items.size(); i++) {
        if (!takes(i)) continue;
        add(i, total > 0.0f ? extra * (weight(i) / total) : extra / static_cast<float>(count));
    }
    return true;
}

// Raises the items with a percentage toward it, as far as `extra` goes, and
// returns what remains.
template <typename Item>
float growToPercents(std::span<Item> items, float extra, float whole) {
    // (No more than all of it together: the first ones have theirs.)
    std::vector<float> room(items.size(), 0.0f);
    float left = 1.0f, wanted = 0.0f;
    for (size_t i = 0; i < items.size(); i++) {
        if (items[i].percent < 0.0f) continue;
        const float percent = std::min(items[i].percent, left);
        left -= percent;
        room[i] = std::max(0.0f, percent * whole - items[i].height);
        wanted += room[i];
    }
    if (wanted <= 0.0f) return extra;
    const float given = std::min(extra, wanted);
    for (size_t i = 0; i < items.size(); i++) items[i].height += given * (room[i] / wanted);
    return extra - given;
}

} // namespace

std::vector<float> shareColumnWidth(std::span<const TableColumn> columns, float width, bool growConstrained) {
    const size_t n = columns.size();
    std::vector<float> widths(n, 0.0f);
    float used = 0.0f;
    for (size_t c = 0; c < n; c++) {
        if (columns[c].merged) continue;
        widths[c] = columns[c].min;
        used += widths[c];
    }

    // Three steps up: percentages, given lengths, max-content widths. The first
    // that does not fit is taken in part, by every column alike.
    for (int step = 0; step < 3; step++) {
        std::vector<float> next = widths;
        float sum = 0.0f;
        for (size_t c = 0; c < n; c++) {
            const TableColumn& col = columns[c];
            const int own = col.percent >= 0.0f ? 0 : col.constrained ? 1 : 2;
            if (!col.merged && own == step) next[c] = std::max(col.min, own == 0 ? col.percent * width : col.max);
            sum += next[c];
        }
        if (sum > width) {
            const float part = sum > used ? std::clamp((width - used) / (sum - used), 0.0f, 1.0f) : 0.0f;
            for (size_t c = 0; c < n; c++) widths[c] += (next[c] - widths[c]) * part;
            return widths;
        }
        widths = std::move(next);
        used = sum;
    }

    const float extra = width - used;
    if (extra <= 0.0f) return widths;
    const auto free = [&](size_t c) { return !columns[c].merged && columns[c].percent < 0.0f && !columns[c].constrained; };
    const auto given = [&](size_t c) { return !columns[c].merged && columns[c].percent < 0.0f && columns[c].constrained; };
    const auto byMax = [&](size_t c) { return columns[c].max; };
    const auto byPercent = [&](size_t c) { return columns[c].percent; };
    const auto add = [&](size_t c, float share) { widths[c] += share; };
    if (shareOut(columns, extra, free, byMax, add)) return widths;
    if (growConstrained && shareOut(columns, extra, [&](size_t c) { return given(c) && columns[c].max > 0.0f; }, byMax, add))
        return widths;
    if (shareOut(columns, extra, [&](size_t c) { return !columns[c].merged && columns[c].percent > 0.0f; }, byPercent, add))
        return widths;
    if (growConstrained)
        shareOut(columns, extra, [&](size_t c) { return !columns[c].merged; }, byMax, add);
    return widths;
}

void fitSpanningCell(std::span<TableColumn> columns, float cellMin, float cellMax, bool cellConstrained) {
    if (cellMin > columnsMinWidth(columns)) {
        const std::vector<float> widths = shareColumnWidth(columns, cellMin);
        for (size_t c = 0; c < columns.size(); c++) {
            columns[c].min = widths[c];
            columns[c].max = std::max(columns[c].max, widths[c]);
        }
    }
    if (cellMax > columnsMaxWidth(columns)) {
        std::vector<TableColumn> atMax(columns.begin(), columns.end());
        for (TableColumn& col : atMax) col.min = col.max;
        const std::vector<float> widths = shareColumnWidth(atMax, cellMax, cellConstrained);
        for (size_t c = 0; c < columns.size(); c++) columns[c].max = std::max(columns[c].max, widths[c]);
    }
}

void fitSpanningPercent(std::span<TableColumn> columns, float percent) {
    for (const TableColumn& col : columns)
        if (!col.merged && col.percent > 0.0f) percent -= col.percent;
    if (percent <= 0.0f) return;
    std::vector<float> shares(columns.size(), -1.0f);
    shareOut(columns, percent, [&](size_t c) { return !columns[c].merged && columns[c].percent < 0.0f; },
             [&](size_t c) { return columns[c].max; }, [&](size_t c, float share) { shares[c] = share; });
    for (size_t c = 0; c < columns.size(); c++)
        if (shares[c] > 0.0f) columns[c].percent = shares[c];
}

void limitColumnPercents(std::span<TableColumn> columns, bool fixedLayout) {
    if (fixedLayout) {
        float total = 0.0f;
        for (const TableColumn& col : columns) total += std::max(0.0f, col.percent);
        if (total <= 1.0f) return;
        for (TableColumn& col : columns)
            if (col.percent > 0.0f) col.percent /= total;
        return;
    }
    float left = 1.0f;
    for (TableColumn& col : columns) {
        if (col.percent < 0.0f) continue;
        col.percent = std::min(col.percent, left);
        left -= col.percent;
    }
}

float columnsMinWidth(std::span<const TableColumn> columns) {
    float sum = 0.0f;
    for (const TableColumn& col : columns)
        if (!col.merged) sum += col.min;
    return sum;
}

float columnsMaxWidth(std::span<const TableColumn> columns) {
    float sum = 0.0f;
    for (const TableColumn& col : columns)
        if (!col.merged) sum += std::max(col.min, col.max);
    return sum;
}

float columnsPercentWidth(std::span<const TableColumn> columns) {
    float widest = columnsMaxWidth(columns);
    float percents = 0.0f, others = 0.0f;
    for (const TableColumn& col : columns) {
        if (col.merged) continue;
        const float max = std::max(col.min, col.max);
        if (col.percent < 0.0f) {
            others += max;
        } else {
            percents += col.percent;
            if (max > 0.0f) widest = std::max(widest, col.percent > 0.0f ? max / col.percent : kUnboundedTableWidth);
        }
    }
    if (percents > 0.0f && others > 0.0f)
        widest = std::max(widest, percents < 1.0f ? others / (1.0f - percents) : kUnboundedTableWidth);
    return std::min(widest, kUnboundedTableWidth);
}

void shareRowHeight(std::span<TableRowMeasure> rows, float extra, float groupHeight) {
    if (extra <= 0.0f) return;
    extra = growToPercents(rows, extra, groupHeight);
    if (extra <= 0.0f) return;
    const auto byHeight = [&](size_t r) { return rows[r].height; };
    const auto add = [&](size_t r, float share) { rows[r].height += share; };
    const auto free = [&](size_t r) { return !rows[r].constrained && rows[r].percent < 0.0f; };
    if (shareOut(rows, extra, [&](size_t r) { return free(r) && rows[r].height > 0.0f; }, byHeight, add)) return;
    if (shareOut(rows, extra, free, byHeight, add)) return;
    if (shareOut(rows, extra, [&](size_t r) { return rows[r].percent < 0.0f; }, byHeight, add)) return;
    shareOut(rows, extra, [](size_t) { return true; }, byHeight, add);
}

void shareSpanHeight(std::span<TableRowMeasure> rows, float extra) {
    if (extra <= 0.0f || rows.empty()) return;
    const auto byHeight = [&](size_t r) { return rows[r].height; };
    const auto add = [&](size_t r, float share) { rows[r].height += share; };
    // Rows where another cell starts to span are likely to have to grow anyway.
    if (shareOut(rows, extra, [&](size_t r) { return r > 0 && rows[r].startsSpan; }, [](size_t) { return 0.0f; }, add)) return;
    if (shareOut(rows, extra, [&](size_t r) { return !rows[r].constrained && rows[r].height > 0.0f; }, byHeight, add)) return;
    if (shareOut(rows, extra, [&](size_t r) { return rows[r].height > 0.0f; }, byHeight, add)) return;
    rows.back().height += extra;
}

void shareSectionHeight(std::span<TableSectionMeasure> sections, float extra, float tableHeight) {
    if (extra <= 0.0f) return;
    extra = growToPercents(sections, extra, tableHeight);
    if (extra <= 0.0f) return;
    const auto byHeight = [&](size_t s) { return sections[s].height; };
    const auto add = [&](size_t s, float share) { sections[s].height += share; };
    const auto free = [&](size_t s) { return !sections[s].constrained && sections[s].percent < 0.0f; };
    if (shareOut(sections, extra, [&](size_t s) { return free(s) && sections[s].height > 0.0f; }, byHeight, add)) return;
    if (shareOut(sections, extra, [&](size_t s) { return free(s) && sections[s].body; }, byHeight, add)) return;
    if (shareOut(sections, extra, free, byHeight, add)) return;
    if (shareOut(sections, extra, [&](size_t s) { return sections[s].body && sections[s].percent < 0.0f; }, byHeight, add)) return;
    if (shareOut(sections, extra, [&](size_t s) { return sections[s].body; }, byHeight, add)) return;
    shareOut(sections, extra, [](size_t) { return true; }, byHeight, add);
}

std::vector<float> placeTableTracks(std::span<const TableTrack> tracks, float spacing, float start, bool reverse, float& end) {
    std::vector<float> at(tracks.size(), start);
    float cursor = start;
    bool any = false;
    for (size_t slot = 0; slot < tracks.size(); slot++) {
        const size_t i = reverse ? tracks.size() - 1 - slot : slot;
        if (tracks[i].absent) {
            // Where the next track would begin.
            at[i] = cursor + spacing;
            continue;
        }
        any = true;
        cursor += spacing;
        at[i] = cursor;
        cursor += tracks[i].size;
    }
    end = any ? cursor + spacing : start;
    return at;
}

float spannedTrackSize(std::span<const TableTrack> tracks, float spacing) {
    float size = 0.0f;
    size_t there = 0;
    for (const TableTrack& track : tracks) {
        if (track.absent) continue;
        size += track.size;
        ++there;
    }
    return there > 1 ? size + spacing * static_cast<float>(there - 1) : size;
}

} // namespace htmlayout::layout
