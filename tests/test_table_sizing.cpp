// The sums of table layout, with the numbers of web-platform-tests' css-tables
// pages (the tentative redistribution ones above all).

#include "test_table_sizing.h"
#include "test_helpers.h"
#include "layout/table_sizing.h"
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace htmlayout::layout;

namespace {

TableColumn autoCol(float min, float max) { return {min, max, -1.0f, false, false}; }
TableColumn given(float min, float width) { return {min, width > min ? width : min, -1.0f, true, false}; }
TableColumn percent(float fraction, float min, float max) { return {min, max, fraction, false, false}; }
TableColumn mergedCol() { return {0.0f, 0.0f, -1.0f, false, true}; }

void same(const std::string& what, const std::vector<float>& got, const std::vector<float>& want, float within = 0.6f) {
    bool ok = got.size() == want.size();
    for (size_t i = 0; ok && i < got.size(); i++) ok = std::abs(got[i] - want[i]) < within;
    std::string text = what;
    if (!ok) {
        text += ":";
        for (float v : got) text += " " + std::to_string(v);
    }
    check(ok, text.c_str());
}

std::vector<float> minimums(const std::vector<TableColumn>& columns) {
    std::vector<float> out;
    for (const TableColumn& c : columns) out.push_back(c.min);
    return out;
}

std::vector<float> maximums(const std::vector<TableColumn>& columns) {
    std::vector<float> out;
    for (const TableColumn& c : columns) out.push_back(c.max);
    return out;
}

template <typename Measure>
std::vector<float> heights(const std::vector<Measure>& items) {
    std::vector<float> out;
    for (const Measure& m : items) out.push_back(m.height);
    return out;
}

void testColumns() {
    printf("--- table sizing: a width over columns ---\n");
    const std::vector<TableColumn> three = {autoCol(50, 100), given(50, 100), percent(0.4f, 50, 100)};
    same("below the minimums", shareColumnWidth(three, 1), {50, 50, 50});
    same("percentages first", shareColumnWidth(three, 166), {50, 50, 66.4f});
    same("then given lengths", shareColumnWidth(three, 216), {50, 79.6f, 86.4f});
    same("then the rest", shareColumnWidth(three, 300), {80, 100, 120});
    same("what is over goes to the column without a width", shareColumnWidth(three, 500), {200, 100, 200});
    same("percentages grow by what they lack",
         shareColumnWidth(std::vector<TableColumn>{autoCol(50, 100), given(50, 100), percent(0.25f, 50, 100), percent(0.4f, 50, 100)}, 220),
         {50, 50, 52.3f, 67.7f});
    same("given lengths grow before percentages",
         shareColumnWidth(std::vector<TableColumn>{given(50, 100), given(50, 100), percent(0.4f, 50, 100)}, 500), {150, 150, 200});
    same("percentages alone", shareColumnWidth(std::vector<TableColumn>{percent(0.1f, 40, 40), percent(0.2f, 50, 50), percent(0.4f, 50, 50)}, 700),
         {100, 200, 400});
    same("an empty column stays empty", shareColumnWidth(std::vector<TableColumn>{autoCol(75, 75), autoCol(13, 25), autoCol(0, 0)}, 300),
         {225, 75, 0});
    same("a merged column has no width", shareColumnWidth(std::vector<TableColumn>{autoCol(0, 0), mergedCol(), autoCol(0, 0)}, 100),
         {50, 0, 50});
    same("a width of 0 grows only among its like", shareColumnWidth(std::vector<TableColumn>{given(0, 0), given(0, 0)}, 100), {50, 50});
    same("a width of 0 beside a length", shareColumnWidth(std::vector<TableColumn>{given(0, 0), given(50, 50)}, 100), {0, 100});
    same("a width of 0 beside a percentage", shareColumnWidth(std::vector<TableColumn>{given(0, 0), percent(0.5f, 0, 0)}, 100), {0, 100});

    std::vector<TableColumn> over = {percent(0.1f, 40, 40), percent(0.2f, 50, 50), percent(0.4f, 50, 50), percent(1.0f, 50, 50)};
    limitColumnPercents(over, false);
    same("percentages past 100% are cut", shareColumnWidth(over, 600), {60, 120, 240, 180});
    std::vector<TableColumn> scaled = {percent(2.0f, 0, 0), percent(3.0f, 0, 0), percent(5.0f, 0, 0)};
    limitColumnPercents(scaled, true);
    same("or scaled in the fixed layout", shareColumnWidth(scaled, 100), {20, 30, 50});
    same("given lengths before percentages in the fixed layout",
         shareColumnWidth(std::vector<TableColumn>{percent(0.2f, 0, 0), percent(0.6f, 0, 0), given(60, 60)}, 100), {10, 30, 60});

    check(std::abs(columnsPercentWidth(std::vector<TableColumn>{autoCol(50, 100), given(50, 100), percent(0.2f, 50, 75)}) - 375.0f) < 0.1f,
          "the width that makes a percentage true");
    check(std::abs(columnsPercentWidth(std::vector<TableColumn>{percent(0.6f, 100, 100), given(100, 100)}) - 250.0f) < 0.1f,
          "the width that leaves the others their share");
    check(columnsPercentWidth(std::vector<TableColumn>{percent(0.5f, 100, 100), percent(0.5f, 100, 100), given(100, 100)}) >= kUnboundedTableWidth,
          "no width does when the percentages take all");
}

void testSpanningCells() {
    printf("--- table sizing: cells over several columns ---\n");
    const auto fitted = [](std::vector<TableColumn> columns, float min, float max, bool constrained = false) {
        fitSpanningCell(columns, min, max, constrained);
        return columns;
    };
    // width-distribution/colspan-fixed-column-min-content.html
    same("the given column takes what is needed", minimums(fitted({autoCol(10, 10), given(10, 100)}, 90, 90)), {10, 80});
    same("up to its width", minimums(fitted({autoCol(10, 10), given(10, 100)}, 105, 105)), {10, 95});
    same("then the other", minimums(fitted({autoCol(10, 10), given(10, 100)}, 150, 150)), {50, 100});
    same("two given columns", minimums(fitted({autoCol(40, 40), given(10, 50), given(10, 90)}, 150, 150)), {40, 40, 70});
    same("content wider than the width given", minimums(fitted({autoCol(10, 10), given(50, 30)}, 70, 70)), {20, 50});
    same("a column that can wrap stays narrow", minimums(fitted({autoCol(30, 60), given(10, 100)}, 90, 90)), {30, 60});
    // tentative/colspan-redistribution.html
    same("in proportion to max-content", minimums(fitted({autoCol(75, 75), autoCol(25, 25)}, 292, 292)), {219, 73});
    same("in proportion to percentages", minimums(fitted({percent(0.2f, 50, 50), percent(0.6f, 50, 50)}, 392, 392)), {98, 294});
    same("percentages below the minimum", minimums(fitted({percent(0.5f, 150, 150), percent(0.3f, 150, 150)}, 460, 460)), {280, 180});
    same("a percentage and a length", minimums(fitted({percent(0.4f, 20, 20), given(50, 50)}, 200, 200)), {80, 120});
    same("a cell without a width leaves given lengths", maximums(fitted({given(10, 50), given(10, 50)}, 50, 200)), {50, 50});
    same("one with a width does not", maximums(fitted({given(10, 50), given(10, 50)}, 50, 192, true)), {96, 96});

    std::vector<TableColumn> cumulative = {autoCol(50, 50), autoCol(50, 50), autoCol(50, 50)};
    fitSpanningCell(std::span<TableColumn>(cumulative).subspan(0, 2), 200, 200, false);
    fitSpanningCell(std::span<TableColumn>(cumulative).subspan(1, 2), 400, 400, false);
    same("cells one after another", minimums(cumulative), {100, 266.7f, 133.3f});

    std::vector<TableColumn> empty = {autoCol(0, 0), autoCol(0, 0)};
    fitSpanningPercent(empty, 0.2f);
    check(std::abs(empty[0].percent - 0.1f) < 0.001f && std::abs(empty[1].percent - 0.1f) < 0.001f, "a percentage over empty columns");
    std::vector<TableColumn> taken = {percent(0.2f, 20, 20), given(80, 80)};
    fitSpanningPercent(taken, 0.19f);
    check(taken[1].percent < 0.0f, "a percentage the columns already have");
}

void testRows() {
    printf("--- table sizing: a height over rows ---\n");
    const auto row = [](float height, bool constrained = false, float part = -1.0f) {
        return TableRowMeasure{height, part, constrained, false};
    };
    const auto grown = [](std::vector<TableRowMeasure> rows, float extra, float group) {
        shareRowHeight(rows, extra, group);
        return heights(rows);
    };
    // tentative/tbody-height-redistribution.html
    same("in proportion", grown({row(10), row(30)}, 60, 100), {25, 75});
    same("given rows stay", grown({row(10, true), row(20)}, 70, 100), {10, 90});
    same("percentages", grown({row(20, false, 0.25f), row(20, false, 0.5f), row(20)}, 40, 100), {25, 50, 25});
    same("empty rows when all others are given", grown({row(20, true), row(30, true), row(0)}, 50, 100), {20, 30, 50});
    same("rows that are all empty", grown({row(0), row(0), row(0)}, 75, 75), {25, 25, 25});
    same("a given height of 0 stays", grown({row(0, true), row(0), row(0)}, 50, 50), {0, 25, 25});
    same("given rows alone", grown({row(10, true), row(100, true)}, 30, 140), {12.7f, 127.3f});

    // tentative/rowspan-height-redistribution.html
    const auto spanned = [](std::vector<TableRowMeasure> rows, float extra) {
        shareSpanHeight(rows, extra);
        return heights(rows);
    };
    TableRowMeasure starts;
    starts.startsSpan = true;
    same("a span over rows, one empty", spanned({row(20), row(0), row(20)}, 60), {50, 0, 50});
    same("a span over given rows", spanned({row(20, true), row(20, true), row(40, true)}, 20), {25, 25, 50});
    same("a span over a given and a free row", spanned({row(30, true), row(20)}, 50), {30, 70});
    same("a span over empty rows", spanned({starts, row(0), row(0)}, 99), {0, 0, 99});
    same("a span over rows where others start", spanned({row(20), row(20), row(20), starts, starts, row(20)}, 220),
         {20, 20, 20, 110, 110, 20});

    const auto section = [](float height, bool body = true, bool constrained = false, float part = -1.0f) {
        return TableSectionMeasure{height, part, constrained, body};
    };
    const auto grownSections = [](std::vector<TableSectionMeasure> sections, float table) {
        float extra = table;
        for (const TableSectionMeasure& s : sections) extra -= s.height;
        shareSectionHeight(sections, extra, table);
        return heights(sections);
    };
    // tentative/table-height-redistribution.html
    same("a header alone", grownSections({section(0, false)}, 100), {100});
    same("an empty header and body", grownSections({section(0, false), section(0)}, 100), {0, 100});
    same("a given header and an empty body", grownSections({section(20, false, true), section(0)}, 100), {20, 80});
    same("a header and body of free rows", grownSections({section(10, false), section(10)}, 100), {50, 50});
    same("a percentage and a free body", grownSections({section(20, true, false, 0.4f), section(20)}, 100), {40, 60});
    same("a percentage and a given body", grownSections({section(20, true, false, 0.4f), section(40, true, true)}, 100), {40, 60});
    same("a given header and body", grownSections({section(20, false, true), section(30, true, true)}, 100), {20, 80});
}

void testTracks() {
    printf("--- table sizing: where the tracks are ---\n");
    const std::vector<TableTrack> tracks = {{20, false}, {0, true}, {30, false}};
    float end = 0.0f;
    same("a track that is not there takes no spacing", placeTableTracks(tracks, 10, 5, false, end), {15, 45, 45}, 0.01f);
    check(end == 85.0f, "the end of the tracks");
    same("right to left", placeTableTracks(tracks, 10, 5, true, end), {55, 55, 15}, 0.01f);
    check(end == 85.0f, "the end of the tracks, right to left");
    check(spannedTrackSize(tracks, 10) == 60.0f, "a cell over a track that is not there");
    placeTableTracks(std::vector<TableTrack>{{0, true}}, 10, 5, false, end);
    check(end == 5.0f, "no tracks, no spacing");
}

} // namespace

void testTableSizing() {
    testColumns();
    testSpanningCells();
    testRows();
    testTracks();
}
