#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace htmlayout::layout {

// What the last layoutTree() call actually did. Reset at the top of every pass,
// so after one it describes exactly that pass.
//
// This is the signal for "is the incremental layout actually incremental".
// Wall-clock alone can't tell a slow pass from a big one: a change to a single
// element that comes back with `laidOut` in the thousands did not reuse the
// tree, and no amount of making layout faster will fix that — something
// upstream invalidated more than it had to.
struct LayoutStats {
    uint32_t laidOut = 0;   // ran a formatting context (first visit this pass)
    uint32_t reused  = 0;   // handed back its cached subtree untouched
    // Every layoutNodeInner() call, including the re-entrant ones: a flex or grid
    // container lays an item out to measure it, then again to push the resolved
    // size through. `visits` far above `laidOut` means the pass is dominated by
    // that re-measurement, not by the nodes that actually changed.
    uint32_t visits  = 0;
    // Same-pass re-visits answered from the box because every input — width,
    // height, override, and the preset the parent wrote in — equalled the last
    // visit's. A flex tree visits each level from every visit of its parent,
    // so without this the count doubles per level of nesting.
    uint32_t revisitsSkipped = 0;
    // Of the containers with a long run of block children (long_flow.h): the
    // children the flow was run over, and those whose bounds were looked at.
    // Neither follows the length of the list when one child changes in place.
    uint32_t flowSteps = 0;
    uint32_t flowBounds = 0;
    // The three passes layoutTree() runs, separately: only the first is
    // incremental, so a pass whose cost doesn't move with `laidOut` is being
    // spent in one of the other two.
    double treeMs = 0;        // in-flow layout (incremental)
    double absoluteMs = 0;    // positioning absolute/fixed boxes
    double hitBoundsMs = 0;   // caching per-node subtree hit bounds

    // Every styleVal() map lookup during the pass. Layout re-derives all of a
    // node's style from string keys on every visit, so this scales with
    // visits × properties-consulted — the constant factor of the pass.
    uint64_t styleLookups = 0;

    // How many of those found nothing and fell back to the property's initial
    // value. A miss is not the cheap case: it probes the style map, fails, and
    // then does a *second* hash lookup in the property registry to find the
    // initial value. The cascade only stores what it set, and layout asks every
    // node for all 79 properties it knows about, so the miss rate is high and
    // sets the real cost of a lookup — not the hit rate.
    uint64_t styleMisses = 0;

    // measureWidth() calls layout made, and how many of those the per-pass
    // MeasureCache had to forward to the consumer's shaper. Shaping is the most
    // expensive thing layout asks anyone to do, so the gap between these two is
    // the work the cache is absorbing; `textShaped` is what the consumer pays.
    uint64_t textMeasures = 0;
    uint64_t textShaped   = 0;

    // resolveLength() calls: every one re-parses a value out of its text, since
    // the style map stores what the stylesheet said rather than what it meant.
    // Sits next to styleLookups because the two together are the price of style
    // being strings — one to find the value, one to turn it back into a number.
    uint64_t lengthResolves = 0;

    // Why beginLayoutNode() declined to reuse, by first failing condition.
    // `reused` low with laidOut high is only half a diagnosis — these say
    // whether the invalidation was real dirt or a changed layout input
    // (available width/height, flex override) cascading down a clean tree.
    uint32_t reuseFailDirty    = 0;
    uint32_t reuseFailAvailW   = 0;
    uint32_t reuseFailAvailH   = 0;
    uint32_t reuseFailOverride = 0;
};
const LayoutStats& lastLayoutStats();

// Internal: the counters the layout pass writes through.
LayoutStats& layoutStatsMut();

#ifdef HTMLAYOUT_STYLE_PROFILE
// Which properties layout actually reads, and how often. `styleLookups` says the
// pass spends 10ms finding values in a map; this says *which* values, so the set
// that gets a typed field is chosen from the profile rather than from counting
// call sites in the source (the two disagree badly — a property read once inside
// a per-child loop outweighs one read at twenty different sites).
//
// Off by default: recording costs more than the lookup it measures.
void recordStyleLookup(std::string_view prop, const char* file, unsigned line);
// Both cuts of the same data: which property, and which line asked for it. They
// disagree, and the disagreement is the finding — a property read once per child
// inside a loop shows up nowhere in the source and everywhere in the profile.
std::vector<std::pair<std::string, uint64_t>> styleLookupHistogram();     // by property
std::vector<std::pair<std::string, uint64_t>> styleLookupSiteHistogram(); // by call site
void resetStyleLookupHistogram();
#endif

} // namespace htmlayout::layout
