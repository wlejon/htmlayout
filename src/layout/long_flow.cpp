#include "layout/long_flow.h"
#include "layout/flow_memo.h"
#include "layout/formatting_context.h"
#include "layout/layout_stats.h"
#include "layout/multicol.h"
#include "layout/style_cache.h"
#include "layout/text_parts.h"
#include <algorithm>
#include <memory>
#include <utility>

namespace htmlayout::layout {

using layout::styleVal;

namespace {

size_t g_threshold = 32;

using Kind = FlowEntry::Kind;
using Indices = std::vector<uint32_t>;

bool isOut(const FlowEntry& e) { return e.kind == Kind::Out; }
bool isLoose(const FlowEntry& e) { return isOut(e) || e.positioned == 1 || e.positioned == 3; }

// The sorted union of some index lists.
Indices joined(std::initializer_list<const Indices*> lists) {
    Indices out;
    size_t n = 0;
    for (const Indices* l : lists) n += l->size();
    out.reserve(n);
    for (const Indices* l : lists) out.insert(out.end(), l->begin(), l->end());
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

void clearChanges(FlowMemo& m) {
    constexpr uint8_t keep = static_cast<uint8_t>(~(FlowEntry::kFresh | FlowEntry::kMoved));
    for (uint32_t i : m.fresh) m.entries[i].flags &= keep;
    for (uint32_t i : m.moved) m.entries[i].flags &= keep;
    m.fresh.clear();
    m.moved.clear();
}

// Changes an earlier pass made that its bounds walk never came to (the
// container was hidden, say) leave what the entries hold of the later passes
// out of date.
void beginPass(FlowMemo& m) {
    const uint32_t pass = currentLayoutPass();
    if (m.pass == pass) return;
    m.pass = pass;
    if (m.fresh.empty() && m.moved.empty()) return;
    m.posKnown = false;
    m.hitsKnown = false;
    clearChanges(m);
}

void setFresh(FlowMemo& m, uint32_t i) {
    FlowEntry& e = m.entries[i];
    if (e.flags & FlowEntry::kFresh) return;
    e.flags |= FlowEntry::kFresh;
    m.fresh.push_back(i);
}

void setMoved(FlowMemo& m, uint32_t i) {
    FlowEntry& e = m.entries[i];
    if (e.flags & (FlowEntry::kFresh | FlowEntry::kMoved)) return;
    e.flags |= FlowEntry::kMoved;
    m.moved.push_back(i);
}

bool blankText(std::string_view t) {
    for (char c : t)
        if (c != ' ' && c != '\t' && c != '\n' && c != '\r') return false;
    return true;
}

bool startsWith(const std::string& s, std::string_view prefix) {
    return std::string_view(s).substr(0, prefix.size()) == prefix;
}

// Whether the container itself is of the kind this path lays out. Its children
// are judged one at a time, in classify().
bool containerQualifies(LayoutNode* node, size_t childCount) {
    if (childCount < g_threshold) return false;
    const std::string_view tag = node->tagName();
    if (tag == "fieldset" || tag == "FIELDSET" || tag == "button" || tag == "BUTTON") return false;
    if (node->pseudoBefore() || node->pseudoAfter()) return false;
    // A cell's contents are moved by the row that aligns them.
    if (startsWith(styleVal(node, Prop::Display), "table")) return false;
    if (LayoutNode* p = node->parent(); p && startsWith(styleVal(p, Prop::Display), "table")) return false;
    return !isMulticolContainer(node) && !partStylesInUse();
}

bool blanksCollapse(const LayoutNode* node) {
    const std::string& ws = styleVal(node, Prop::WhiteSpace);
    return ws.empty() || ws == "normal" || ws == "nowrap";
}

struct FlowRun {
    LayoutNode* node;
    const LongFlowInputs& in;
    TextMetrics& metrics;
    FlowMemo& m;
    std::span<LayoutNode* const> kids;

    // What sort of child this is. False: one the ordinary path has to take.
    static bool classify(LayoutNode* child, FlowEntry& e) {
        const std::string& display = styleVal(child, Prop::Display);
        e.flags &= static_cast<uint8_t>(~FlowEntry::kStacked);
        e.relY = 0.0f;
        if (display == "none") { e.kind = Kind::Hidden; return true; }
        if (display == "contents" || startsWith(display, "inline")) return false;
        const std::string& pos = styleVal(child, Prop::Position);
        const std::string& z = styleVal(child, Prop::ZIndex);
        const bool positioned = pos == "relative" || pos == "sticky" || pos == "absolute" || pos == "fixed";
        if (positioned || (!z.empty() && z != "auto" && z != "0")) e.flags |= FlowEntry::kStacked;
        if (pos == "absolute" || pos == "fixed") { e.kind = Kind::Out; return true; }
        if (styleVal(child, Prop::XFlowCollapse) == "collapse") return false;
        const std::string& flt = styleVal(child, Prop::Float);
        if (flt == "left" || flt == "right") return false;
        const std::string& clear = styleVal(child, Prop::Clear);
        if (clear == "left" || clear == "right" || clear == "both") return false;
        e.kind = Kind::Block;
        return true;
    }

    // Lay a child out in the content width, as layoutBlock() does, and take
    // down what it does to the flow. False: floats came out of it, which only
    // the ordinary path carries on to the next children.
    bool measure(LayoutNode* child, uint32_t i) {
        child->viewportHeight = node->viewportHeight;
        child->availableHeight = in.childAvailableHeight;
        if (child->lastLayoutPass == currentLayoutPass()) {
            // The height a last visit left in the box is an answer and not a
            // decision of ours: ask afresh, unless it answers this very question.
            const std::string& h = styleVal(child, Prop::Height);
            const bool answered = !child->box.dirty && child->visitPresetH == 0.0f &&
                                  child->visitPresetW == child->box.contentRect.width &&
                                  child->cachedAvailWidth == in.childAvailable &&
                                  child->cachedAvailHeight == child->availableHeight &&
                                  child->cachedOverrideWidth == child->overrideContentWidth;
            if ((h.empty() || h == "auto") && !answered) child->box.contentRect.height = 0.0f;
        }
        const uint32_t visits = layoutStatsMut().visits;
        layoutNode(child, in.childAvailable, metrics);
        if (layoutStatsMut().visits != visits) setFresh(m, i);
        if (!child->box.escapedFloats.empty()) return false;

        FlowEntry& e = m.entries[i];
        const LayoutBox& b = child->box;
        e.marginTop = b.margin.top;
        e.marginBottom = b.margin.bottom;
        e.padTop = b.padding.top;
        e.borderTop = b.border.top;
        e.advance = b.border.top + b.padding.top + b.contentRect.height + b.padding.bottom + b.border.bottom;
        e.relY = 0.0f;
        const bool empty = b.contentRect.height == 0 && b.padding.top == 0 && b.padding.bottom == 0 &&
                           b.border.top == 0 && b.border.bottom == 0 && getLayoutChildren(child).empty();
        e.kind = empty ? Kind::Empty : Kind::Block;

        float x = b.margin.left + b.padding.left + b.border.left;
        if (!empty && styleVal(child, Prop::Position) == "relative") {
            float fs = resolveLength(styleVal(child, Prop::FontSize), in.fontSize, in.fontSize);
            if (fs <= 0) fs = in.fontSize;
            const auto given = [](const std::string& v) { return v != "auto" && !v.empty(); };
            const std::string& top = styleVal(child, Prop::Top);
            const std::string& left = styleVal(child, Prop::Left);
            const std::string& bottom = styleVal(child, Prop::Bottom);
            const std::string& right = styleVal(child, Prop::Right);
            if (given(top)) e.relY = resolveLength(top, 0, fs);
            else if (given(bottom)) e.relY = -resolveLength(bottom, 0, fs);
            if (given(left)) x += resolveLength(left, in.childAvailable, fs);
            else if (given(right)) x -= resolveLength(right, in.childAvailable, fs);
        }
        if (child->box.contentRect.x != x) {
            child->box.contentRect.x = x;
            setMoved(m, i);
        }
        return true;
    }

    // A dirty or new child: its sort, and its size where it has one.
    bool renew(LayoutNode* child, uint32_t i) {
        FlowEntry& e = m.entries[i];
        if (!classify(child, e)) return false;
        if (e.kind == Kind::Hidden) {
            clearHiddenBox(child);
            child->box.dirty = false;   // cleared; it is looked at again once it is marked
            setFresh(m, i);
            return true;
        }
        if (e.kind == Kind::Out) {
            setFresh(m, i);
            return true;
        }
        return measure(child, i);
    }

    bool blank(LayoutNode* child, uint32_t i) {
        if (!blankText(child->textContent()) || !blanksCollapse(node)) return false;
        child->box = LayoutBox{};
        FlowEntry& e = m.entries[i];
        e.kind = Kind::Blank;
        setFresh(m, i);
        return true;
    }

    // Go through every child, keeping what is known of those that did not change.
    bool rebuild(bool sameInputs) {
        std::vector<FlowEntry> old;
        if (m.valid) {
            for (uint32_t i : m.hitDirty) m.entries[i].flags |= FlowEntry::kFresh;
            old = std::move(m.entries);
        } else {
            m.posKnown = m.hitsKnown = true;   // of no entry yet, and each will be fresh
        }
        m.hitDirty.clear();
        m.dirty.clear();
        m.fresh.clear();
        m.moved.clear();
        m.chunks.clear();
        m.entries.assign(kids.size(), FlowEntry{});
        for (uint32_t i = 0; i < kids.size(); ++i) {
            LayoutNode* child = kids[i];
            if (!child) return false;
            FlowEntry& e = m.entries[i];
            const FlowEntry* was = child->flowIndex < old.size() && old[child->flowIndex].node == child
                                       ? &old[child->flowIndex] : nullptr;
            if (was) {
                e = *was;
                e.flags &= static_cast<uint8_t>(~(FlowEntry::kFresh | FlowEntry::kMoved));
                if (was->flags & FlowEntry::kFresh) setFresh(m, i);
                else if (was->flags & FlowEntry::kMoved) setMoved(m, i);
            } else {
                setFresh(m, i);
            }
            e.node = child;
            child->flowIndex = i;
            if (child->isTextNode()) {
                if (!blank(child, i)) return false;
            } else if (!was || child->box.dirty) {
                if (!renew(child, i)) return false;
            } else if (e.kind == Kind::Block || e.kind == Kind::Empty) {
                if (sameInputs) layoutStatsMut().reused++;
                else if (!measure(child, i)) return false;
            }
        }
        m.loose.clear();
        m.contained = m.escapes = m.stacked = 0;
        for (uint32_t i = 0; i < m.entries.size(); ++i) {
            const FlowEntry& e = m.entries[i];
            if (isLoose(e)) m.loose.push_back(i);
            if (e.positioned == 2) ++m.contained;
            if (e.flags & FlowEntry::kEscapes) ++m.escapes;
            if (e.flags & FlowEntry::kStacked) ++m.stacked;
        }
        return true;
    }

    struct State {
        float cursor = 0.0f, margin = 0.0f;
        bool first = true;
    };

    // The flow past one child: margins collapse as in layoutBlock().
    void step(State& s, uint32_t i) {
        FlowEntry& e = m.entries[i];
        e.cursorIn = s.cursor;
        e.marginIn = s.margin;
        e.firstIn = s.first;
        switch (e.kind) {
        case Kind::Block: {
            float gap = e.marginTop;
            if (!s.first)
                gap = std::max({s.margin, e.marginTop, 0.0f}) + std::min({s.margin, e.marginTop, 0.0f});
            s.cursor += gap;
            e.y = s.cursor + e.padTop + e.borderTop;
            e.y += e.relY;
            s.cursor += e.advance;
            s.margin = e.marginBottom;
            s.first = false;
            break;
        }
        case Kind::Empty: {
            const float self = std::max(e.marginTop, e.marginBottom);
            const float gap = s.first ? self : std::max(s.margin, self);
            s.first = false;
            s.margin = gap;
            s.cursor += gap;
            e.y = s.cursor;
            s.cursor -= gap;
            break;
        }
        case Kind::Out:
            kids[i]->staticPosX = 0.0f;
            kids[i]->staticPosY = s.cursor;
            kids[i]->staticPosPass = currentLayoutPass();
            break;
        case Kind::Hidden:
        case Kind::Blank:
            e.y = 0.0f;
            break;
        }
        ++layoutStatsMut().flowSteps;
    }

    void place(uint32_t i) {
        const FlowEntry& e = m.entries[i];
        if (isOut(e)) return;
        const float y = e.y - m.shift;
        LayoutBox& b = kids[i]->box;
        if (b.contentRect.y == y) return;
        b.contentRect.y = y;
        setMoved(m, i);
    }

    // Run the flow from the first of `changed` (sorted; every child when null),
    // resting wherever it stands as it did.
    void run(const Indices* changed) {
        const uint32_t n = static_cast<uint32_t>(m.entries.size());
        // The first child's margin goes out through a container with nothing
        // between the two.
        float shift = 0.0f;
        hadFirst = false;
        for (const FlowEntry& e : m.entries) {
            if (e.kind != Kind::Block && e.kind != Kind::Empty) continue;
            hadFirst = e.kind == Kind::Block;
            if (hadFirst && !in.establishesBFC && node->box.padding.top == 0 && node->box.border.top == 0 &&
                e.marginTop > 0)
                shift = e.marginTop;
            break;
        }
        const bool shifted = shift != m.shift;
        m.shift = shift;

        size_t next = 0;
        uint32_t i = changed ? (changed->empty() ? n : (*changed)[0]) : 0;
        State s;
        if (changed && i < n) s = {m.entries[i].cursorIn, m.entries[i].marginIn, m.entries[i].firstIn};
        bool toEnd = i < n || !changed;
        while (i < n) {
            if (changed) {
                if (next < changed->size() && (*changed)[next] == i) {
                    ++next;
                } else if (const FlowEntry& e = m.entries[i];
                           e.cursorIn == s.cursor && e.marginIn == s.margin && e.firstIn == s.first) {
                    if (next == changed->size()) { toEnd = false; break; }
                    i = (*changed)[next];
                    s = {m.entries[i].cursorIn, m.entries[i].marginIn, m.entries[i].firstIn};
                    continue;
                }
            }
            step(s, i);
            place(i);
            ++i;
        }
        if (toEnd) {
            m.endCursor = s.cursor;
            m.endMargin = s.margin;
            m.endFirst = s.first;
        }
        if (shifted)
            for (uint32_t k = 0; k < n; ++k) place(k);
    }

    bool hadFirst = false;
};

void takeInputs(FlowMemo& m, const LongFlowInputs& in, float viewportHeight) {
    m.childAvailable = in.childAvailable;
    m.childAvailableHeight = in.childAvailableHeight;
    m.viewportHeight = viewportHeight;
    m.fontSize = in.fontSize;
}

// The memo, if it describes the node's children as they are.
FlowMemo* currentMemo(const LayoutNode* node) {
    FlowMemo* m = node->flowMemo.get();
    if (!m || !m->valid || m->selfDirty || m->entries.size() != node->children().size()) return nullptr;
    return m;
}

void addRect(FlowExtents& to, const Rect& r) {
    if ((r.width > 0 || r.height > 0) && r.width >= 0) to.add(r.x, r.y, r.x + r.width, r.y + r.height);
}

void takeReach(FlowMemo& m, uint32_t i, const LayoutNode* child) {
    FlowEntry& e = m.entries[i];
    e.reach = FlowReach{};
    addRect(e.reach.grow, child->box.hitBounds);
    addRect(e.reach.scroll, child->box.scrollBounds);
    if (!e.reach.scroll.empty()) e.reach.right = std::max(0.0f, e.reach.scroll.maxX);
    if (e.kind == Kind::Block || e.kind == Kind::Empty) {
        const Rect mb = child->box.marginBox();
        if (mb.width >= 0.0f) e.reach.right = std::max(e.reach.right, mb.x + mb.width);
    }
    const bool escapes = child->escapeAbsBounds.width >= 0.0f || child->escapeFixedBounds.width >= 0.0f;
    if (escapes != ((e.flags & FlowEntry::kEscapes) != 0)) {
        e.flags ^= FlowEntry::kEscapes;
        if (escapes) ++m.escapes;
        else --m.escapes;
    }
}

void takeChunk(FlowMemo& m, size_t chunk) {
    FlowReach all;
    const size_t end = std::min(m.entries.size(), (chunk + 1) * FlowMemo::kChunk);
    for (size_t i = chunk * FlowMemo::kChunk; i < end; ++i) all.add(m.entries[i].reach);
    m.chunks[chunk] = all;
}

}  // namespace

void setLongFlowThreshold(size_t children) { g_threshold = children; }

bool layoutLongFlow(LayoutNode* node, const LongFlowInputs& in, TextMetrics& metrics, float& cursorY) {
    const std::span<LayoutNode* const> kids = node->children();
    if (!containerQualifies(node, kids.size())) {
        dropFlowMemo(node);
        return false;
    }
    if (!node->flowMemo) node->flowMemo = std::make_unique<FlowMemo>();
    FlowMemo& m = *node->flowMemo;
    beginPass(m);

    const bool sameInputs = m.valid && m.childAvailable == in.childAvailable &&
                            m.childAvailableHeight == in.childAvailableHeight &&
                            m.viewportHeight == node->viewportHeight && m.fontSize == in.fontSize;
    takeInputs(m, in, node->viewportHeight);

    FlowRun flow{node, in, metrics, m, kids};
    if (sameInputs && !m.selfDirty && m.entries.size() == kids.size()) {
        const Indices changed = joined({&m.dirty});
        m.dirty.clear();
        layoutStatsMut().reused += static_cast<uint32_t>(kids.size() - changed.size());
        for (uint32_t i : changed) {
            const bool stacked = (m.entries[i].flags & FlowEntry::kStacked) != 0;
            if (kids[i]->isTextNode() || !flow.renew(kids[i], i)) {
                dropFlowMemo(node);
                return false;
            }
            const bool now = (m.entries[i].flags & FlowEntry::kStacked) != 0;
            if (now && !stacked) ++m.stacked;
            else if (stacked && !now) --m.stacked;
        }
        flow.run(&changed);
    } else {
        if (!flow.rebuild(sameInputs)) {
            dropFlowMemo(node);
            return false;
        }
        flow.run(nullptr);
    }
    m.valid = true;
    m.selfDirty = false;
    m.textsKept = false;

    cursorY = m.endCursor;
    if (!m.endFirst) cursorY += m.endMargin;
    LayoutBox& box = node->box;
    box.escapedFloats.clear();
    if (!in.establishesBFC && flow.hadFirst) {
        if (m.shift > 0) {
            box.margin.top = std::max(box.margin.top, m.shift);
            cursorY -= m.shift;
        }
        if (box.padding.bottom == 0 && box.border.bottom == 0 && in.autoHeight && m.endMargin > 0) {
            box.margin.bottom = std::max(box.margin.bottom, m.endMargin);
            cursorY -= m.endMargin;
        }
    }
    return true;
}

void noteFlowDirty(LayoutNode* parent, const LayoutNode* child) {
    FlowMemo* m = parent ? parent->flowMemo.get() : nullptr;
    if (!m || m->selfDirty) return;
    const uint32_t i = child->flowIndex;
    if (i >= m->entries.size() || m->entries[i].node != child || m->dirty.size() > m->entries.size()) {
        m->selfDirty = true;
        return;
    }
    if (m->dirty.empty() || m->dirty.back() != i) m->dirty.push_back(i);
}

void noteFlowSelfDirty(LayoutNode* node) {
    if (node && node->flowMemo) node->flowMemo->selfDirty = true;
}

void noteFlowClaim(LayoutNode* node) {
    FlowMemo* m = node->flowMemo.get();
    if (m && node->box.dirty && m->dirty.empty()) m->selfDirty = true;
}

bool flowKeepsTexts(const LayoutNode* node) {
    FlowMemo* m = currentMemo(node);
    if (!m) return false;
    m->textsKept = true;
    return true;
}

void dropFlowMemo(LayoutNode* node) {
    if (!node || !node->flowMemo) return;
    const bool kept = node->flowMemo->textsKept;
    node->flowMemo.reset();
    if (!kept) return;
    for (LayoutNode* child : node->children())
        if (child && child->isTextNode()) child->box = LayoutBox{};
}

int8_t worsePositioned(int8_t a, int8_t b) {
    const auto rank = [](int8_t c) { return c == 1 ? 3 : c == 3 ? 2 : c == 2 ? 1 : 0; };
    return rank(a) >= rank(b) ? a : b;
}

bool walkFlowPositioned(LayoutNode* node, const std::function<int8_t(LayoutNode*)>& visit, int8_t& worst) {
    FlowMemo* m = currentMemo(node);
    if (!m || !m->dirty.empty()) return false;
    beginPass(*m);
    const std::span<LayoutNode* const> kids = node->children();
    const auto look = [&](uint32_t i) {
        FlowEntry& e = m->entries[i];
        const int8_t code = kids[i]->isTextNode() ? int8_t{0} : visit(kids[i]);
        if (e.positioned == 2) --m->contained;
        if (code == 2) ++m->contained;
        e.positioned = code;
    };
    if (m->posKnown) {
        const Indices todo = joined({&m->fresh, &m->loose});
        for (uint32_t i : todo) look(i);
        m->loose.clear();
        for (uint32_t i : todo)
            if (isLoose(m->entries[i])) m->loose.push_back(i);
    } else {
        for (uint32_t i = 0; i < kids.size(); ++i) look(i);
        m->loose.clear();
        for (uint32_t i = 0; i < kids.size(); ++i)
            if (isLoose(m->entries[i])) m->loose.push_back(i);
        m->posKnown = true;
    }
    worst = m->contained > 0 ? 2 : 0;
    for (uint32_t i : m->loose) worst = worsePositioned(worst, m->entries[i].positioned);
    return true;
}

FlowFold foldFlowHitBounds(LayoutNode* node, FlowHitVisit visit, FlowReach& out) {
    FlowMemo* m = currentMemo(node);
    if (!m || !m->dirty.empty()) {
        // The walk goes round the entries: what they say of the bounds is old.
        if (node->flowMemo) node->flowMemo->hitsKnown = false;
        return FlowFold::None;
    }
    beginPass(*m);
    const std::span<LayoutNode* const> kids = node->children();
    const uint32_t n = static_cast<uint32_t>(kids.size());
    const bool positioned = node->subtreeHasPositioned != 0;
    const bool all = !m->hitsKnown || (positioned && !m->posKnown);

    static const Indices none;
    m->visited.clear();
    if (!all) m->visited = joined({&m->fresh, &m->moved, &m->hitDirty, positioned ? &m->loose : &none});
    m->visitedAll = all;
    m->visitedPass = currentLayoutPass();

    const auto look = [&](uint32_t i) {
        const FlowEntry& e = m->entries[i];
        visit(kids[i], !all && !(e.flags & FlowEntry::kFresh) && e.positioned == 2);
        takeReach(*m, i, kids[i]);
        ++layoutStatsMut().flowBounds;
    };
    if (all) {
        for (uint32_t i = 0; i < n; ++i) look(i);
    } else {
        for (uint32_t i : m->visited) look(i);
    }
    clearChanges(*m);
    m->hitDirty.clear();
    m->hitsKnown = true;

    const size_t chunks = (n + FlowMemo::kChunk - 1) / FlowMemo::kChunk;
    if (all || m->chunks.size() != chunks) {
        m->chunks.assign(chunks, FlowReach{});
        for (size_t c = 0; c < chunks; ++c) takeChunk(*m, c);
    } else {
        size_t last = chunks;
        for (uint32_t i : m->visited) {
            const size_t c = i / FlowMemo::kChunk;
            if (c != last) takeChunk(*m, c);
            last = c;
        }
    }

    bool outOfFlow = m->escapes > 0;
    if (positioned) {
        if (all) {
            for (const FlowEntry& e : m->entries) outOfFlow = outOfFlow || isOut(e);
        } else {
            for (uint32_t i : m->loose) outOfFlow = outOfFlow || isOut(m->entries[i]);
        }
    }
    if (outOfFlow) return FlowFold::Visited;
    for (const FlowReach& c : m->chunks) out.add(c);
    return FlowFold::Folded;
}

const std::vector<uint32_t>* longFlowVisited(const LayoutNode* node) {
    const FlowMemo* m = currentMemo(node);
    if (!m || m->visitedPass != currentLayoutPass() || m->visitedAll) return nullptr;
    return &m->visited;
}

bool flowChildrenAt(const LayoutNode* node, float x, float y, std::vector<LayoutNode*>& out) {
    const FlowMemo* m = currentMemo(node);
    if (!m || !m->hitsKnown || m->escapes || m->stacked || !m->hitDirty.empty() || !m->fresh.empty() ||
        !m->moved.empty() || m->chunks.size() * FlowMemo::kChunk < m->entries.size())
        return false;
    const auto holds = [x, y](const FlowExtents& e) {
        constexpr float kSlack = 1.0f;   // the child's own bounds decide
        return !e.empty() && x >= e.minX - kSlack && x <= e.maxX + kSlack && y >= e.minY - kSlack &&
               y <= e.maxY + kSlack;
    };
    const std::span<LayoutNode* const> kids = node->children();
    for (size_t c = m->chunks.size(); c-- > 0;) {
        if (!holds(m->chunks[c].grow)) continue;
        const size_t begin = c * FlowMemo::kChunk;
        for (size_t i = std::min(m->entries.size(), begin + FlowMemo::kChunk); i-- > begin;)
            if (holds(m->entries[i].reach.grow)) out.push_back(kids[i]);
    }
    return true;
}

void markHitBoundsDirty(LayoutNode* node) {
    const LayoutNode* child = nullptr;
    for (LayoutNode* n = node; n; child = n, n = n->parent()) {
        n->box.hitBounds.width = -1.0f;
        FlowMemo* m = n->flowMemo.get();
        if (!m || !child) continue;
        const uint32_t i = child->flowIndex;
        if (i < m->entries.size() && m->entries[i].node == child && m->hitDirty.size() <= m->entries.size()) {
            if (m->hitDirty.empty() || m->hitDirty.back() != i) m->hitDirty.push_back(i);
        } else {
            m->hitsKnown = false;
        }
    }
}

}  // namespace htmlayout::layout
