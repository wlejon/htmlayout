#include "layout/hit_lines.h"
#include "layout/style_util.h"
#include "layout/style_cache.h"

#include <algorithm>
#include <string>
#include <vector>

namespace htmlayout::layout {

namespace {

// Grows the band `r` lies on, by its vertical centre, or starts a new one.
void addToLineBands(std::vector<Rect>& bands, const Rect& r) {
    if (r.width <= 0.0f || r.height <= 0.0f) return;
    const float mid = r.y + r.height * 0.5f;
    for (Rect& b : bands) {
        if (mid < b.y || mid > b.y + b.height) continue;
        const float x1 = std::max(b.x + b.width, r.x + r.width);
        const float y1 = std::max(b.y + b.height, r.y + r.height);
        b.x = std::min(b.x, r.x);
        b.y = std::min(b.y, r.y);
        b.width = x1 - b.x;
        b.height = y1 - b.y;
        return;
    }
    bands.push_back(r);
}

// The content of an inline box line by line: its text runs, and the boxes of
// what else stands on its lines. (ox, oy) is where the children's coordinates
// start; text runs share them.
void collectLineBands(const LayoutNode* node, float ox, float oy, std::vector<Rect>& bands) {
    for (LayoutNode* c : node->children()) {
        if (!c) continue;
        if (c->isTextNode()) {
            for (const PlacedTextRun& run : c->box.textRuns)
                addToLineBands(bands, {ox + run.x, oy + run.y, run.width, run.height});
            continue;
        }
        const std::string& display = styleVal(c, Prop::Display);
        const std::string& pos = styleVal(c, Prop::Position);
        if (display == "none" || pos == "absolute" || pos == "fixed") continue;
        const float cx = ox + c->box.contentRect.x, cy = oy + c->box.contentRect.y;
        if (display == "inline" && !c->children().empty()) {
            collectLineBands(c, cx, cy, bands);
        } else {
            addToLineBands(bands, {cx - c->box.padding.left - c->box.border.left,
                                   cy - c->box.padding.top - c->box.border.top,
                                   c->box.fullWidth(), c->box.fullHeight()});
        }
    }
}

} // namespace

bool onOwnLines(const LayoutNode* node, float x, float y,
                float offsetX, float offsetY, float absX, float absY) {
    const bool text = node->isTextNode();
    if (!text && styleVal(node, Prop::Display) != "inline") return true;
    std::vector<Rect> bands;
    if (text) {
        for (const PlacedTextRun& run : node->box.textRuns)
            addToLineBands(bands, {offsetX + run.x, offsetY + run.y, run.width, run.height});
    } else {
        collectLineBands(node, absX, absY, bands);
    }
    if (bands.size() < 2) return true;
    const LayoutBox& b = node->box;
    const float top = b.padding.top + b.border.top, bottom = b.padding.bottom + b.border.bottom;
    for (size_t i = 0; i < bands.size(); ++i) {
        // Inline padding stands before the first line and after the last.
        const float left = i == 0 ? b.padding.left + b.border.left : 0.0f;
        const float right = i + 1 == bands.size() ? b.padding.right + b.border.right : 0.0f;
        const Rect& r = bands[i];
        if (x >= r.x - left && x < r.x + r.width + right &&
            y >= r.y - top && y < r.y + r.height + bottom) return true;
    }
    return false;
}

} // namespace htmlayout::layout
