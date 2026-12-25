// Placing the boxes an anchor holds: finding the anchor, working out each
// position option's values, trying them, and laying out the one that fits.
#include "layout/abs_internal.h"
#include "layout/anchor.h"
#include "layout/flow_axes.h"
#include "layout/formatting_context.h"
#include "layout/style_cache.h"
#include "css/properties.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <unordered_map>
#include <utility>

namespace htmlayout::layout {

namespace {

std::vector<LayoutNode*> g_anchored;   // see anchoredBoxes(); one tree at a time, as every pass global

constexpr float kInf = std::numeric_limits<float>::infinity();

constexpr std::array<Prop, css::PosPropCount> kProps = {
    Prop::Top, Prop::Right, Prop::Bottom, Prop::Left,
    Prop::MarginTop, Prop::MarginRight, Prop::MarginBottom, Prop::MarginLeft,
    Prop::Width, Prop::Height, Prop::MinWidth, Prop::MinHeight, Prop::MaxWidth, Prop::MaxHeight,
};

// A property layout has no slot for, or `initial`.
std::string_view rawStyle(const LayoutNode* node, std::string_view prop, std::string_view initial) {
    const auto& cs = node->computedStyle();
    const auto it = cs.find(prop);
    return it == cs.end() || it->second.empty() ? initial : std::string_view(it->second);
}

bool isAuto(const std::string& v) { return v.empty() || v == "auto"; }

// One axis of a position option, in layout's plain coordinates.
struct AxisFit {
    float lo = 0, hi = 0;                    // the inset-modified containing block
    bool loMoves = false, hiMoves = false;   // that edge goes where the anchor goes
    float blockLo = 0, blockHi = 0;          // the box's real containing block
    float anchorMid = 0;
    css::SelfAlignment align;
    bool aligned = false;                    // between two offsets: `align` says where
    bool endFirst = false;                   // the start side is the high one

    float size() const { return hi - lo; }
    float place(float size) const;
};

// One position option worked out against its anchor.
struct Option {
    css::PositionStyle style;   // every value free of anchor functions
    AbsoluteBlock block;        // the containing block, or position-area's part of it
    AxisFit x, y;
    AnchorStance stance;
    bool hasDefault = false;    // stance.anchor is the default anchor
    bool missing = false;       // names an anchor there is not
};

float AxisFit::place(float boxSize) const {
    return placeAligned(align, {lo, hi, blockLo, blockHi, anchorMid, endFirst}, boxSize);
}

class AnchorPlacer {
public:
    AnchorPlacer(LayoutNode* root, const Viewport& viewport, TextMetrics& metrics, std::vector<LayoutNode*>& pending)
        : viewport_(viewport), metrics_(metrics), pending_(pending), root_(root) {
        indexNames(root);
    }

    void run() {
        while (!pending_.empty()) {
            bool progress = false;
            for (size_t i = 0; i < pending_.size();) {
                if (place(i, /*forced=*/false)) progress = true;
                else ++i;
            }
            // What is left hangs on one another in a ring: the first goes
            // without the anchors that wait for it.
            if (!progress) place(0, /*forced=*/true);
        }
    }

private:
    // ---- Names ----

    void indexNames(LayoutNode* node) {
        if (!node || node->isTextNode()) return;
        const std::string& display = styleVal(node, Prop::Display);
        if (display == "none") return;
        if (rawStyle(node, "anchor-scope", "none") != "none") anyScope_ = true;
        if (const std::string_view names = rawStyle(node, "anchor-name", "none"); names != "none" && display != "contents")
            for (std::string& n : css::splitTopLevel(names, ',')) named_[std::move(n)].push_back(node);
        indexNames(node->pseudoBefore());
        for (LayoutNode* c : node->children()) indexNames(c);
        indexNames(node->pseudoAfter());
    }

    // The nearest node from `node` up whose anchor-scope keeps `name` to itself.
    const LayoutNode* scopeOf(const LayoutNode* node, std::string_view name) const {
        if (!anyScope_) return nullptr;
        for (const LayoutNode* p = node; p; p = p->parent()) {
            const std::string_view s = rawStyle(p, "anchor-scope", "none");
            if (s != "none" && (s == "all" || css::dashedListHas(s, name))) return p;
        }
        return nullptr;
    }

    // Not laid out yet: in, or under, a box still waiting for its own anchor.
    bool waiting(const LayoutNode* node) const {
        for (const LayoutNode* p = node; p; p = p->parent())
            if (std::find(pending_.begin(), pending_.end(), p) != pending_.end()) return true;
        return false;
    }

    static bool within(const LayoutNode* node, const LayoutNode* ancestor) {
        for (const LayoutNode* p = node; p; p = p->parent())
            if (p == ancestor) return true;
        return false;
    }

    // Is `node` positioned, through its containing blocks, against `block`?
    bool reaches(LayoutNode* node, const LayoutNode* block) const {
        if (!block) return true;
        for (LayoutNode* p = node; p;) {
            const std::string& pos = styleVal(p, Prop::Position);
            const bool fixed = pos == "fixed";
            p = fixed || pos == "absolute" ? absoluteBlockOf(p, fixed, viewport_).node : p->parent();
            if (p == block) return true;
        }
        return false;
    }

    // ---- One box ----

    struct Target {
        LayoutNode* node = nullptr;
        AbsoluteBlock block;
        PaintShift shift;
        float fontSize = 16.0f;
        css::FlowSides blockSides, selfSides;
        bool forced = false, wait = false;
    };

    // The last element named `name` that this box may hang on.
    LayoutNode* findNamed(Target& t, const std::string& name) const {
        const auto it = named_.find(name);
        if (it == named_.end()) return nullptr;
        const LayoutNode* scope = scopeOf(t.node->parent(), name);
        for (auto a = it->second.rbegin(); a != it->second.rend(); ++a) {
            if (within(*a, t.node) || scopeOf(*a, name) != scope || !reaches(*a, t.block.node)) continue;
            if (waiting(*a)) {
                if (t.forced) continue;
                t.wait = true;
                return nullptr;
            }
            return *a;
        }
        return nullptr;
    }

    LayoutNode* defaultAnchor(Target& t, const std::string& value) const {
        if (value.starts_with("--")) return findNamed(t, value);
        if (value == "none") return nullptr;
        LayoutNode* a = t.node->implicitAnchor();
        if (!a || within(a, t.node) || styleVal(a, Prop::Display) == "none") return nullptr;
        if (waiting(a)) {
            t.wait = !t.forced;
            return nullptr;
        }
        return a;
    }

    // An anchor's border box where it paints, in the box's own coordinates.
    static Rect anchorRect(const Target& t, LayoutNode* anchor) {
        const Offset at = computeAbsolutePosition(anchor);
        const PaintShift s = paintShift(anchor, true);
        const LayoutBox& b = anchor->box;
        return {at.x + (s.x - t.shift.x) - b.padding.left - b.border.left,
                at.y + (s.y - t.shift.y) - b.padding.top - b.border.top, b.fullWidth(), b.fullHeight()};
    }

    css::PositionStyle ownStyle(const Target& t) const {
        css::PositionStyle s;
        for (size_t i = 0; i < css::PosPropCount; ++i) s.v[i] = styleVal(t.node, kProps[i]);
        const bool vertical = t.blockSides.vertical;
        (vertical ? s.alignY : s.alignX) =
            css::parseSelfAlignment(styleVal(t.node, Prop::JustifySelf), true, t.blockSides, t.selfSides);
        (vertical ? s.alignX : s.alignY) =
            css::parseSelfAlignment(styleVal(t.node, Prop::AlignSelf), false, t.blockSides, t.selfSides);
        css::parsePositionArea(rawStyle(t.node, "position-area", "none"), t.blockSides, t.selfSides, s.area);
        s.anchor = rawStyle(t.node, "position-anchor", "auto");
        return s;
    }

    // The value of one anchor function in property `i` of `o`.
    bool resolveCall(Target& t, Option& o, size_t i, const css::AnchorCall& call, float& px) const {
        const bool isX = i == css::PosLeft || i == css::PosRight || i == css::PosMarginLeft || i == css::PosMarginRight ||
                         i == css::PosWidth || i == css::PosMinWidth || i == css::PosMaxWidth;
        const bool isInset = i <= css::PosLeft;
        if (!call.size && !isInset) return false;
        LayoutNode* anchor = call.name.empty() ? (o.hasDefault ? o.stance.anchor : nullptr) : findNamed(t, call.name);
        if (!anchor) {
            o.missing = true;
            return false;
        }
        const Rect r = anchorRect(t, anchor);
        const std::string& arg = call.arg;
        if (call.size) {
            const bool down = (arg.starts_with("self-") ? t.selfSides : t.blockSides).vertical;
            if (arg.empty()) px = isX ? r.width : r.height;
            else if (arg == "width") px = r.width;
            else if (arg == "height") px = r.height;
            else if (arg == "inline" || arg == "self-inline") px = down ? r.height : r.width;
            else if (arg == "block" || arg == "self-block") px = down ? r.width : r.height;
            else return false;
            return true;
        }

        const bool lowProp = i == css::PosLeft || i == css::PosTop;
        const bool flip = css::startsHigh(t.blockSides, isX), selfFlip = css::startsHigh(t.selfSides, isX);
        float along = 0.0f;   // 0 the anchor's low edge, 1 its high one
        if (arg == "center") along = 0.5f;
        else if (arg == "inside") along = lowProp ? 0.0f : 1.0f;
        else if (arg == "outside") along = lowProp ? 1.0f : 0.0f;
        else if (arg == (isX ? "left" : "top")) along = 0.0f;
        else if (arg == (isX ? "right" : "bottom")) along = 1.0f;
        else if (arg == "start" || arg == "end") along = (arg == "start") != flip ? 0.0f : 1.0f;
        else if (arg == "self-start" || arg == "self-end") along = (arg == "self-start") != selfFlip ? 0.0f : 1.0f;
        else if (!arg.empty() && arg.back() == '%') {
            along = std::strtof(arg.c_str(), nullptr) / 100.0f;
            if (flip) along = 1.0f - along;
        } else return false;

        // A box with no default anchor follows the first it is placed by.
        if (!o.stance.anchor) o.stance.anchor = anchor;
        if (anchor == o.stance.anchor) {
            AxisFit& axis = isX ? o.x : o.y;
            (isX ? o.stance.followX : o.stance.followY) = true;
            (lowProp ? axis.loMoves : axis.hiMoves) = true;
        }
        const float edge = (isX ? r.x : r.y) + along * (isX ? r.width : r.height);
        const float blockLo = isX ? o.block.x : o.block.y;
        const float blockHi = blockLo + (isX ? o.block.width : o.block.height);
        px = lowProp ? edge - blockLo : blockHi - edge;
        return true;
    }

    Option resolve(Target& t, css::PositionStyle style) const {
        Option o;
        o.style = std::move(style);
        o.block = t.block;
        o.x.blockLo = t.block.x;
        o.x.blockHi = t.block.x + t.block.width;
        o.y.blockLo = t.block.y;
        o.y.blockHi = t.block.y + t.block.height;
        o.x.endFirst = css::startsHigh(t.blockSides, true);
        o.y.endFirst = css::startsHigh(t.blockSides, false);

        o.stance.anchor = defaultAnchor(t, o.style.anchor);
        o.hasDefault = o.stance.anchor != nullptr;
        if (o.style.anchor.starts_with("--") && !o.hasDefault) o.missing = true;
        Rect ar;
        if (o.hasDefault) ar = anchorRect(t, o.stance.anchor);
        o.x.anchorMid = ar.x + ar.width * 0.5f;
        o.y.anchorMid = ar.y + ar.height * 0.5f;

        const css::PositionArea& area = o.style.area;
        const bool useArea = area.set && o.hasDefault;
        if (area.set && !o.hasDefault) o.missing = true;
        if (useArea) {
            const float xs[4] = {std::min(o.x.blockLo, ar.x), ar.x, ar.x + ar.width, std::max(o.x.blockHi, ar.x + ar.width)};
            const float ys[4] = {std::min(o.y.blockLo, ar.y), ar.y, ar.y + ar.height,
                                 std::max(o.y.blockHi, ar.y + ar.height)};
            o.block.x = xs[area.x0];
            o.block.width = xs[area.x1 + 1] - xs[area.x0];
            o.block.y = ys[area.y0];
            o.block.height = ys[area.y1 + 1] - ys[area.y0];
            o.x.loMoves = area.x0 > 0;
            o.x.hiMoves = area.x1 < 2;
            o.y.loMoves = area.y0 > 0;
            o.y.hiMoves = area.y1 < 2;
            o.stance.followX = o.stance.followY = true;
        }

        for (size_t i = 0; i < css::PosPropCount; ++i) {
            std::string& v = o.style.v[i];
            if (!css::mentionsAnchor(v)) continue;
            std::string out;
            const bool ok = css::substituteAnchors(
                v, [&](const css::AnchorCall& c, float& px) { return resolveCall(t, o, i, c, px); }, out);
            v = ok ? std::move(out) : css::initialValue(css::kPosPropNames[i]);
        }

        finishAxis(t, o.x, o.style.v[css::PosLeft], o.style.v[css::PosRight], o.style.v[css::PosMarginLeft],
                   o.style.v[css::PosMarginRight], o.style.alignX, useArea, o.hasDefault, area.x0, area.x1,
                   o.block.x, o.block.width, o.stance.followX);
        finishAxis(t, o.y, o.style.v[css::PosTop], o.style.v[css::PosBottom], o.style.v[css::PosMarginTop],
                   o.style.v[css::PosMarginBottom], o.style.alignY, useArea, o.hasDefault, area.y0, area.y1,
                   o.block.y, o.block.height, o.stance.followY);

        if (o.stance.anchor) {
            const PaintShift s = paintShift(o.stance.anchor, true);
            o.stance.snapX = s.x - t.shift.x;
            o.stance.snapY = s.y - t.shift.y;
        }
        return o;
    }

    // One axis once its offsets are lengths: the alignment in force, and the
    // block the offsets leave.
    static void finishAxis(const Target& t, AxisFit& axis, std::string& lo, std::string& hi, std::string& marginLo,
                           std::string& marginHi, css::SelfAlignment align, bool useArea, bool hasDefault, int c0, int c1,
                           float blockLo, float blockSize, bool& follows) {
        const bool centred = align.at == css::SelfAlign::AnchorCenter && hasDefault;
        if (align.at == css::SelfAlign::AnchorCenter && !hasDefault) align.at = css::SelfAlign::Center;
        if (useArea && align.at == css::SelfAlign::Normal) align.at = css::areaAlignment(c0, c1);
        if (useArea || centred) {
            // Auto offsets and margins are nothing, and the alignment places the box.
            for (std::string* v : {&lo, &hi, &marginLo, &marginHi})
                if (isAuto(*v)) *v = "0px";
        }
        if (centred) follows = true;
        const bool hasLo = !isAuto(lo), hasHi = !isAuto(hi);
        axis.align = align;
        axis.aligned = hasLo && hasHi && align.at != css::SelfAlign::Normal && align.at != css::SelfAlign::Stretch;
        axis.lo = blockLo + (hasLo ? resolveLength(lo, blockSize, t.fontSize) : 0.0f);
        axis.hi = blockLo + blockSize - (hasHi ? resolveLength(hi, blockSize, t.fontSize) : 0.0f);
    }

    // ---- Trying one ----

    static std::string numbers(std::initializer_list<float> vs) {
        std::string out;
        char buf[32];
        for (float v : vs) {
            std::snprintf(buf, sizeof(buf), "%.9g;", static_cast<double>(v));
            out += buf;
        }
        return out;
    }

    // Everything but the box's content that says how large it comes out and where.
    static std::string measureKey(const Target& t, const Option& o) {
        std::string k;
        for (const std::string& v : o.style.v) { k += v; k += ';'; }
        const Offset parent = computeAbsolutePosition(t.node->parent());
        k += numbers({o.block.x, o.block.y, o.block.width, o.block.height, parent.x + t.node->staticPosX,
                      parent.y + t.node->staticPosY, o.x.aligned ? 1.0f : 0.0f, o.y.aligned ? 1.0f : 0.0f,
                      o.x.anchorMid, o.y.anchorMid, static_cast<float>(o.x.align.at), static_cast<float>(o.y.align.at)});
        return k;
    }

    // What the box's own layout reads that no input of beginLayoutNode() carries.
    static std::string layoutKey(const Option& o) {
        std::string k;
        for (size_t i = css::PosMarginTop; i < css::PosPropCount; ++i) { k += o.style.v[i]; k += ';'; }
        const bool pinned = !isAuto(o.style.v[css::PosTop]) && !isAuto(o.style.v[css::PosBottom]) && !o.y.aligned;
        k += pinned ? numbers({o.y.size()}) : "-";
        // (The width is what is stretched so in a vertical flow.)
        if (flowsInUse() && !o.x.aligned) k += numbers({o.x.size()});
        return k;
    }

    // Undo this pass's visit of the box and all in it, so the next option finds
    // it as a new pass would.
    static void forgetVisit(LayoutNode* node) {
        if (!node) return;
        node->lastLayoutPass = 0;
        for (LayoutNode* c : node->children()) forgetVisit(c);
        forgetVisit(node->pseudoBefore());
        forgetVisit(node->pseudoAfter());
    }

    // Lay the box out by `o` and put it there. Returns its margin box.
    Rect lay(Target& t, AnchorState& state, const Option& o) const {
        LayoutNode* node = t.node;
        state.values = o.style.v;
        buildStyleCache(node);
        for (size_t i = 0; i < css::PosPropCount; ++i)
            node->styleCache->slot[static_cast<size_t>(kProps[i])] = &state.values[i];
        if (node->lastLayoutPass == currentLayoutPass()) forgetVisit(node);
        if (std::string key = layoutKey(o); key != state.laidKey) {
            state.laidKey = std::move(key);
            node->box.dirty = true;
            node->cachedMinContentW = -1.0f;
            node->cachedMaxContentW = node->crossContentW = -1.0f;
        }
        const AlignedAxes aligned{o.x.aligned, o.y.aligned};
        layoutAbsoluteChild(node, o.block, metrics_, &aligned);

        const Offset parent = computeAbsolutePosition(node->parent());
        Rect m = node->box.marginBox();
        if (o.x.aligned) node->box.contentRect.x += o.x.place(m.width) - (m.x + parent.x);
        if (o.y.aligned) node->box.contentRect.y += o.y.place(m.height) - (m.y + parent.y);
        m = node->box.marginBox();
        m.x += parent.x;
        m.y += parent.y;
        return m;
    }

    // How far a box at [at, at + size] may go along this axis and stay inside.
    static void range(const AxisFit& axis, float at, float size, float& lo, float& hi) {
        constexpr float kSlack = 0.05f;
        const float roomLo = axis.lo - at, roomHi = axis.hi - (at + size);
        // An edge that goes with the box is either respected or never is.
        const bool never = (axis.loMoves && roomLo > kSlack) || (axis.hiMoves && roomHi < -kSlack);
        lo = never ? kInf : axis.loMoves ? -kInf : roomLo;
        hi = never ? -kInf : axis.hiMoves ? kInf : roomHi;
    }

    static AnchorStance stanceAt(const Option& o, const Rect& m) {
        AnchorStance s = o.stance;
        range(o.x, m.x, m.width, s.minDx, s.maxDx);
        range(o.y, m.y, m.height, s.minDy, s.maxDy);
        return s;
    }

    // The options in the order to try them, the box's own style first unless
    // position-try-order wants the roomiest.
    static std::vector<size_t> tryOrder(const std::vector<Option>& options, std::string_view order, bool vertical) {
        std::vector<size_t> out(options.size());
        for (size_t i = 0; i < out.size(); ++i) out[i] = i;
        const bool byWidth = order == "most-width" || order == (vertical ? "most-block-size" : "most-inline-size");
        const bool byHeight = order == "most-height" || order == (vertical ? "most-inline-size" : "most-block-size");
        if (byWidth || byHeight)
            std::stable_sort(out.begin(), out.end(), [&](size_t a, size_t b) {
                return byWidth ? options[a].x.size() > options[b].x.size() : options[a].y.size() > options[b].y.size();
            });
        return out;
    }

    // Place pending_[at] and take it off the list; what in it hangs on anchors
    // of its own joins the end. False when it has to wait for another.
    bool place(size_t at, bool forced) {
        Target t;
        t.node = pending_[at];
        t.forced = forced;
        LayoutNode* node = t.node;
        t.block = absoluteBlockOf(node, styleVal(node, Prop::Position) == "fixed", viewport_);
        t.shift = paintShift(node, false);
        t.fontSize = resolveLength(styleVal(node, Prop::FontSize), 16.0f, 16.0f);
        if (t.fontSize <= 0.0f) t.fontSize = 16.0f;
        t.blockSides = css::flowSides((t.block.node ? t.block.node : root_)->computedStyle());
        t.selfSides = css::flowSides(node->computedStyle());

        const css::PositionStyle own = ownStyle(t);
        std::vector<Option> options;
        options.push_back(resolve(t, own));
        const std::string_view fallbacks = rawStyle(node, "position-try-fallbacks", "none");
        for (const css::TryOption& f : css::parseTryFallbacks(fallbacks)) {
            css::PositionStyle s = own;
            if (!f.area.empty()) css::parsePositionArea(f.area, t.blockSides, t.selfSides, s.area);
            if (!f.rule.empty()) {
                const css::PositionTryRule* rule = node->positionTryRule(f.rule);
                if (!rule) continue;
                css::applyTryRule(s, *rule, node->computedStyle(), t.blockSides);
            }
            for (css::TryTactic tactic : f.tactics) css::applyTryTactic(s, tactic, t.blockSides);
            options.push_back(resolve(t, std::move(s)));
        }
        if (t.wait) return false;

        if (!node->anchorState) node->anchorState = std::make_shared<AnchorState>();
        AnchorState& state = *node->anchorState;
        if (state.options != fallbacks) {
            state.options = fallbacks;
            state.lastFitted = -1;
        }
        // What an option came to last time stands while nothing in the box has changed.
        const bool clean = !node->box.dirty;
        std::vector<AnchorState::Measured> measured(options.size());

        auto placement = std::make_shared<AnchorPlacement>();
        size_t used = 0, laid = options.size();
        std::vector<AnchorStance> stances(options.size());
        if (options.size() > 1) {
            for (size_t i : tryOrder(options, rawStyle(node, "position-try-order", "normal"), t.blockSides.vertical)) {
                measured[i].key = measureKey(t, options[i]);
                if (clean && i < state.measured.size() && state.measured[i].key == measured[i].key) {
                    measured[i].marginBox = state.measured[i].marginBox;
                } else {
                    measured[i].marginBox = lay(t, state, options[i]);
                    laid = i;
                }
                stances[i] = stanceAt(options[i], measured[i].marginBox);
                if (stances[i].fits(0.0f, 0.0f)) {
                    placement->fitted = true;
                    used = i;
                    break;
                }
                placement->refused.push_back(stances[i]);
            }
            if (placement->fitted) state.lastFitted = static_cast<int>(used);
            else if (state.lastFitted >= 0 && static_cast<size_t>(state.lastFitted) < options.size())
                used = static_cast<size_t>(state.lastFitted);
        }
        const Option& o = options[used];
        if (laid != used) stances[used] = stanceAt(o, lay(t, state, o));
        state.measured = std::move(measured);

        placement->stance = stances[used];
        placement->hasOptions = options.size() > 1;
        if (!placement->hasOptions) placement->fitted = placement->stance.fits(0.0f, 0.0f);
        placement->block = t.block.node;
        for (const std::string& w : css::splitTopLevel(rawStyle(node, "position-visibility", "anchors-visible"), ' ')) {
            if (w == "anchors-visible") placement->hideWithAnchor = o.hasDefault;
            else if (w == "anchors-valid") placement->missing = o.missing;
            else if (w == "no-overflow") placement->hideOnOverflow = true;
        }
        node->box.anchor = std::move(placement);
        g_anchored.push_back(node);

        pending_.erase(pending_.begin() + static_cast<std::ptrdiff_t>(at));
        std::vector<LayoutNode*> nested;
        layoutAbsoluteElementsRecursive(node, viewport_, metrics_, nested);
        pending_.insert(pending_.end(), nested.begin(), nested.end());
        node->subtreeHasPositioned = 1;   // its hit bounds are derived again each pass
        return true;
    }

    const Viewport& viewport_;
    TextMetrics& metrics_;
    std::vector<LayoutNode*>& pending_;
    LayoutNode* root_;
    std::unordered_map<std::string, std::vector<LayoutNode*>> named_;   // in tree order
    bool anyScope_ = false;
};

}  // namespace

const std::vector<LayoutNode*>& anchoredBoxes() { return g_anchored; }

bool isAnchored(const LayoutNode* child) {
    if (rawStyle(child, "position-area", "none") != "none") return true;
    if (rawStyle(child, "position-try-fallbacks", "none") != "none") return true;
    if (rawStyle(child, "position-anchor", "auto").starts_with("--")) return true;
    for (Prop p : kProps)
        if (css::mentionsAnchor(styleVal(child, p))) return true;
    return css::mentionsAnchor(styleVal(child, Prop::AlignSelf)) ||
           css::mentionsAnchor(styleVal(child, Prop::JustifySelf));
}

void layoutAnchoredBoxes(LayoutNode* root, const Viewport& viewport, TextMetrics& metrics,
                         std::vector<LayoutNode*>& pending) {
    g_anchored.clear();
    if (pending.empty()) return;
    AnchorPlacer(root, viewport, metrics, pending).run();
    // Nothing has scrolled since; this finds which of them are hidden.
    for (LayoutNode* node : g_anchored) followAnchor(node);
}

}  // namespace htmlayout::layout
