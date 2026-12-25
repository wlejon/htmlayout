#include "layout/grid_place.h"
#include "css/properties.h"
#include "layout/style_cache.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <sstream>

namespace htmlayout::layout {

namespace {

struct LineRef {
    enum class Kind { Auto, Line, Span } kind = Kind::Auto;
    int n = 0;               // 0: none written
    std::string name;
};

LineRef parseRef(const std::string& value) {
    LineRef ref;
    if (value.empty() || value == "auto") return ref;
    ref.kind = LineRef::Kind::Line;
    std::istringstream in(value);
    for (std::string w; in >> w;) {
        if (w == "span") {
            ref.kind = LineRef::Kind::Span;
            continue;
        }
        const size_t digits = w[0] == '-' || w[0] == '+' ? 1 : 0;
        if (w.size() > digits && std::isdigit(static_cast<unsigned char>(w[digits])) &&
            w.find_first_not_of("0123456789.", digits) == std::string::npos) {
            const double v = std::strtod(w.c_str(), nullptr);
            ref.n = static_cast<int>(std::lround(std::clamp(v, -1.0 * kMaxGridLine, 1.0 * kMaxGridLine)));
        } else {
            ref.name = w;
        }
    }
    if (ref.kind == LineRef::Kind::Span) ref.n = std::max(1, ref.n);
    else if (ref.n == 0 && ref.name.empty()) ref.kind = LineRef::Kind::Auto;
    return ref;
}

// Does line `i` carry `name`, written on it or implied by a named area?
bool lineNamed(const GridLines& g, int i, const std::string& name) {
    if (g.names && i >= 0 && i < static_cast<int>(g.names->size())) {
        const auto& at = (*g.names)[static_cast<size_t>(i)];
        if (std::find(at.begin(), at.end(), name) != at.end()) return true;
    }
    if (!g.areas) return false;
    for (const char* side : {"-start", "-end"}) {
        const std::string_view suffix = side;
        if (name.size() <= suffix.size() || !std::string_view(name).ends_with(suffix)) continue;
        const auto it = g.areas->find(name.substr(0, name.size() - suffix.size()));
        if (it == g.areas->end()) continue;
        const bool first = suffix == "-start";
        const int line = g.columns ? (first ? it->second.colStart : it->second.colEnd)
                                   : (first ? it->second.rowStart : it->second.rowEnd);
        if (line == i) return true;
    }
    return false;
}

int clampLine(int v) { return std::clamp(v, -kMaxGridLine, kMaxGridLine); }

// The nth line named `name` from the start, or from the end for a negative n;
// every implicit line past that edge has the name too.
int nthNamed(const GridLines& g, int n, const std::string& name) {
    const int step = n > 0 ? 1 : -1;
    int left = std::abs(n);
    for (int i = n > 0 ? 0 : g.count; i >= 0 && i <= g.count; i += step)
        if (lineNamed(g, i, name) && --left == 0) return i;
    return clampLine(n > 0 ? g.count + left : -left);
}

int lineOf(const GridLines& g, const LineRef& ref, bool start) {
    if (ref.name.empty()) return clampLine(ref.n > 0 ? ref.n - 1 : g.count + 1 + ref.n);
    if (ref.n != 0) return nthNamed(g, ref.n, ref.name);
    // A name alone is first the edge of the area so named.
    const std::string edge = ref.name + (start ? "-start" : "-end");
    for (int i = 0; i <= g.count; ++i)
        if (lineNamed(g, i, edge)) return i;
    return nthNamed(g, 1, ref.name);
}

// Counting from `from` towards `step`, the nth line named so; past the
// explicit grid every line counts.
int spanTo(const GridLines& g, int from, int step, const LineRef& ref) {
    if (ref.name.empty()) return clampLine(from + step * ref.n);
    int left = ref.n;
    for (int i = from + step; std::abs(i) <= kMaxGridLine; i += step) {
        const bool outside = step > 0 ? i > g.count : i < 0;
        if ((outside || lineNamed(g, i, ref.name)) && --left == 0) return i;
    }
    return clampLine(from + step * ref.n);
}

// Which cells are taken, by major track (the one auto-placement goes on to).
class Occupancy {
public:
    bool free(int major, int minor, int majorSpan, int minorSpan) const {
        for (int a = major; a < major + majorSpan && a < static_cast<int>(taken_.size()); ++a) {
            const auto& line = taken_[static_cast<size_t>(a)];
            for (int b = minor; b < minor + minorSpan && b < static_cast<int>(line.size()); ++b)
                if (line[static_cast<size_t>(b)]) return false;
        }
        return true;
    }
    void take(int major, int minor, int majorSpan, int minorSpan) {
        if (static_cast<int>(taken_.size()) < major + majorSpan) taken_.resize(static_cast<size_t>(major + majorSpan));
        for (int a = major; a < major + majorSpan; ++a) {
            auto& line = taken_[static_cast<size_t>(a)];
            if (static_cast<int>(line.size()) < minor + minorSpan) line.resize(static_cast<size_t>(minor + minorSpan), 0);
            std::fill_n(line.begin() + minor, minorSpan, uint8_t{1});
        }
    }

private:
    std::vector<std::vector<uint8_t>> taken_;
};

}  // namespace

PlacementValues placementValues(const LayoutNode* node) {
    PlacementValues v{styleVal(node, Prop::GridRowStart), styleVal(node, Prop::GridRowEnd),
                      styleVal(node, Prop::GridColumnStart), styleVal(node, Prop::GridColumnEnd)};
    const auto take = [&](Prop p, const char* name) {
        const std::string& value = styleVal(node, p);
        if (value.empty() || value == "auto") return;
        for (const auto& d : css::expandShorthand(name, value)) {
            if (d.property == "grid-row-start") v.rowStart = d.value;
            else if (d.property == "grid-row-end") v.rowEnd = d.value;
            else if (d.property == "grid-column-start") v.colStart = d.value;
            else if (d.property == "grid-column-end") v.colEnd = d.value;
        }
    };
    take(Prop::GridArea, "grid-area");
    take(Prop::GridRow, "grid-row");
    take(Prop::GridColumn, "grid-column");
    return v;
}

AxisPlace resolvePlacement(const std::string& startValue, const std::string& endValue, const GridLines& g) {
    using Kind = LineRef::Kind;
    LineRef start = parseRef(startValue), end = parseRef(endValue);
    AxisPlace out;
    if (start.kind != Kind::Line && end.kind != Kind::Line) {
        // A name to span to means nothing with no line to count from.
        const LineRef& span = start.kind == Kind::Span ? start : end;
        if (span.kind == Kind::Span && span.name.empty()) out.span = std::max(1, span.n);
        return out;
    }
    int a = 0, b = 0;
    if (start.kind == Kind::Line) {
        a = lineOf(g, start, true);
        if (end.kind == Kind::Line) b = lineOf(g, end, false);
        else b = end.kind == Kind::Span ? spanTo(g, a, 1, end) : a + 1;
    } else {
        b = lineOf(g, end, false);
        a = start.kind == Kind::Span ? spanTo(g, b, -1, start) : b - 1;
    }
    if (a > b) std::swap(a, b);
    if (a == b) ++b;
    out.placed = true;
    out.start = a;
    out.span = b - a;
    return out;
}

void autoPlace(std::vector<PlacedItem>& items, bool columnFlow, bool dense,
               int& rows, int& cols, int& rowOffset, int& colOffset) {
    // Lines before the explicit grid are implicit tracks in front of it.
    int firstRow = 0, firstCol = 0;
    for (const PlacedItem& it : items) {
        if (it.row.placed) firstRow = std::min(firstRow, it.row.start);
        if (it.col.placed) firstCol = std::min(firstCol, it.col.start);
    }
    rowOffset = -firstRow;
    colOffset = -firstCol;
    rows += rowOffset;
    cols += colOffset;
    const auto keep = [](AxisPlace& p, int offset) {
        if (p.placed) p.start = std::min(p.start + offset, kMaxGridLine - 1);
        p.span = std::clamp(p.span, 1, kMaxGridLine - (p.placed ? p.start : 0));
    };
    for (PlacedItem& it : items) {
        keep(it.row, rowOffset);
        keep(it.col, colOffset);
    }

    const auto majorOf = [&](PlacedItem& it) -> AxisPlace& { return columnFlow ? it.col : it.row; };
    const auto minorOf = [&](PlacedItem& it) -> AxisPlace& { return columnFlow ? it.row : it.col; };
    Occupancy taken;
    const auto settle = [&](PlacedItem& it, int major, int minor) {
        AxisPlace &a = majorOf(it), &b = minorOf(it);
        a.start = std::min(major, kMaxGridLine - 1);
        a.span = std::min(a.span, kMaxGridLine - a.start);
        b.start = std::min(minor, kMaxGridLine - 1);
        b.span = std::min(b.span, kMaxGridLine - b.start);
        a.placed = b.placed = true;
        taken.take(a.start, b.start, a.span, b.span);
    };

    int minorCount = std::max(1, columnFlow ? rows : cols);
    std::vector<PlacedItem*> inMajor, rest;
    for (PlacedItem& it : items) {
        const AxisPlace &a = majorOf(it), &b = minorOf(it);
        minorCount = std::max(minorCount, b.placed ? b.start + b.span : b.span);
        if (a.placed && b.placed) settle(it, a.start, b.start);
        else if (a.placed) inMajor.push_back(&it);
        else rest.push_back(&it);
    }

    // Items held to a row (a column, in column flow) and free along it.
    std::vector<int> cursors;
    for (PlacedItem* it : inMajor) {
        const AxisPlace &a = majorOf(*it), &b = minorOf(*it);
        const size_t line = static_cast<size_t>(a.start);
        if (cursors.size() <= line) cursors.resize(line + 1, 0);
        int at = dense ? 0 : cursors[line];
        while (at < kMaxGridLine - 1 && !taken.free(a.start, at, a.span, b.span)) ++at;
        settle(*it, a.start, at);
        cursors[line] = at + b.span;
        minorCount = std::max(minorCount, b.start + b.span);
    }

    // The others in order, the cursor never going back unless dense.
    int major = 0, minor = 0;
    for (PlacedItem* it : rest) {
        const AxisPlace &a = majorOf(*it), &b = minorOf(*it);
        if (dense) major = minor = 0;
        if (b.placed) {
            if (b.start < minor) ++major;
            minor = b.start;
            while (major < kMaxGridLine - 1 && !taken.free(major, minor, a.span, b.span)) ++major;
        } else {
            while (major < kMaxGridLine - 1 &&
                   (minor + b.span > minorCount || !taken.free(major, minor, a.span, b.span))) {
                if (++minor + b.span > minorCount) {
                    minor = 0;
                    ++major;
                }
            }
        }
        settle(*it, major, minor);
    }

    for (const PlacedItem& it : items) {
        rows = std::max(rows, it.row.start + it.row.span);
        cols = std::max(cols, it.col.start + it.col.span);
    }
    rows = std::min(rows, kMaxGridLine);
    cols = std::min(cols, kMaxGridLine);
}

namespace {

// One axis of an abspos box's area, as the padding box's start edge and size.
void areaAxis(const std::string& startValue, const std::string& endValue, const GridUsedAxis& used,
              const GridAreas& areas, bool columns, float padStart, float paddingBox, float& from, float& size) {
    using Kind = LineRef::Kind;
    const GridLines g{&used.names, &areas, used.explicitCount, columns};
    LineRef start = parseRef(startValue), end = parseRef(endValue);
    // A span with no line to count from is auto.
    if (start.kind == Kind::Span && end.kind != Kind::Line) start.kind = Kind::Auto;
    if (end.kind == Kind::Span && start.kind != Kind::Line) end.kind = Kind::Auto;
    const int last = static_cast<int>(used.sizes.size());
    bool hasStart = start.kind != Kind::Auto, hasEnd = end.kind != Kind::Auto;
    int a = 0, b = 0;
    if (start.kind == Kind::Line) a = lineOf(g, start, true);
    if (end.kind == Kind::Line) b = lineOf(g, end, false);
    if (start.kind == Kind::Span) a = spanTo(g, b, -1, start);
    if (end.kind == Kind::Span) b = spanTo(g, a, 1, end);
    if (hasStart && hasEnd) {
        if (a > b) std::swap(a, b);
        else if (a == b) hasEnd = false;
    }
    a += used.explicitStart;
    b += used.explicitStart;
    if (a < 0 || a > last) hasStart = false;
    if (b < 0 || b > last) hasEnd = false;
    // The start line is the near edge of the track after it, the end line the
    // far edge of the track before it: the gutter between is outside.
    const auto farEdge = [&](int track) {
        const size_t i = static_cast<size_t>(track);
        return used.starts[i] + used.sizes[i];
    };
    float lo = 0, hi = paddingBox;
    if (hasStart && last > 0) lo = padStart + (a < last ? used.starts[static_cast<size_t>(a)] : farEdge(last - 1));
    if (hasEnd && last > 0) hi = padStart + (b > 0 ? farEdge(b - 1) : used.starts[0]);
    from = lo;
    size = std::max(0.0f, hi - lo);
}

}  // namespace

Rect gridAreaOf(const LayoutNode* child, const LayoutBox& box, const GridUsed& used) {
    const float width = box.contentRect.width + box.padding.left + box.padding.right;
    const float height = box.contentRect.height + box.padding.top + box.padding.bottom;
    const PlacementValues v = placementValues(child);
    Rect r;
    areaAxis(v.colStart, v.colEnd, used.columns, used.areas,
             true, used.rtl ? box.padding.right : box.padding.left, width, r.x, r.width);
    areaAxis(v.rowStart, v.rowEnd, used.rows, used.areas,
             false, box.padding.top, height, r.y, r.height);
    if (used.rtl) r.x = width - r.x - r.width;
    return r;
}

} // namespace htmlayout::layout
