#include "layout/grid_sizing.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace htmlayout::layout {

namespace {

constexpr float kInfinite = std::numeric_limits<float>::infinity();
constexpr float kSlack = 0.001f;
using Kind = TrackBreadth::Kind;

struct Track {
    float base = 0, limit = 0;
    float planned = 0, incurred = 0;
    bool growable = false;      // infinitely, for the step after the one that set its limit
    bool frozen = false;
    bool spanned = false;       // by an item of the group whose step this is
};

bool intrinsic(const TrackBreadth& b) {
    return b.kind == Kind::Auto || b.kind == Kind::MinContent || b.kind == Kind::MaxContent;
}

class Sizer {
public:
    Sizer(const TrackAxis& axis, const std::vector<TrackItem>& items)
        : axis_(axis), sizes_(*axis.tracks), items_(items), tracks_(sizes_.size()) {}

    std::vector<float> run() {
        initialize();
        resolveIntrinsic();
        maximize();
        expandFlexible();
        if (axis_.stretch) stretchAuto();
        std::vector<float> out;
        out.reserve(tracks_.size());
        for (const Track& t : tracks_) out.push_back(t.base);
        return out;
    }

private:
    // Which contribution a step takes, and what it grows.
    enum class Step : uint8_t { Minimum, ContentMin, MaxContentMin, IntrinsicMax, MaxContentMax };

    bool collapsed(size_t i) const { return i < axis_.collapsed->size() && (*axis_.collapsed)[i]; }
    bool flexible(size_t i) const { return !collapsed(i) && sizes_[i].max.kind == Kind::Fr; }
    float gutters() const { return gutterTotal(tracks_.size(), *axis_.collapsed, axis_.gap); }

    // The gutters an item spans, which its contribution includes.
    float spannedGutters(const TrackItem& it) const {
        int open = 0;
        for (int i = it.start; i < it.start + it.span; ++i) open += !collapsed(static_cast<size_t>(i));
        return open > 1 ? axis_.gap * static_cast<float>(open - 1) : 0.0f;
    }

    void initialize() {
        for (size_t i = 0; i < tracks_.size(); ++i) {
            if (collapsed(i)) continue;
            const TrackSize& s = sizes_[i];
            Track& t = tracks_[i];
            t.base = s.min.kind == Kind::Length ? s.min.value : 0.0f;
            if (s.max.kind == Kind::Length) t.limit = std::max(s.max.value, t.base);
            else if (s.max.kind == Kind::Fr) t.limit = t.base;
            else t.limit = kInfinite;
        }
    }

    // The most its tracks can hold when every one has a fixed maximum (or a
    // fit-content() argument, where `fit` says those count), else infinite.
    float fixedRoom(const TrackItem& it, bool fit) const {
        float room = spannedGutters(it);
        for (int i = it.start; i < it.start + it.span; ++i) {
            if (collapsed(static_cast<size_t>(i))) continue;
            const TrackSize& s = sizes_[static_cast<size_t>(i)];
            if (s.max.kind == Kind::Length) room += s.max.value;
            else if (fit && s.fitLimit >= 0) room += s.fitLimit;
            else return kInfinite;
        }
        return room;
    }

    // The outer size of a minimum contribution (§6.6): an automatic minimum is
    // the content's where a spanned track's minimum is auto, and, over several
    // tracks, none is flexible.
    float minimumOf(const TrackItem& it) const {
        if (!it.automaticMinimum) return it.minimum;
        bool autoMin = false, flex = false;
        for (int i = it.start; i < it.start + it.span; ++i) {
            const TrackSize& s = sizes_[static_cast<size_t>(i)];
            autoMin |= s.min.kind == Kind::Auto;
            flex |= s.max.kind == Kind::Fr;
        }
        if (!autoMin || (it.span > 1 && flex)) return it.edges;
        return std::max(it.edges, std::min(it.minContent, fixedRoom(it, false)));
    }

    float contribution(const TrackItem& it, Step step) const {
        switch (step) {
            case Step::Minimum:
                // (§12.5.1 has this of a min-content constraint too; browsers
                // take the plain minimum there.)
                if (axis_.constraint == SizeConstraint::MaxContent)
                    return std::max(minimumOf(it), std::min(it.minContent, fixedRoom(it, true)));
                return minimumOf(it);
            case Step::ContentMin:
            case Step::IntrinsicMax: return it.minContent;
            case Step::MaxContentMin:
            case Step::MaxContentMax: return it.maxContent;
        }
        return 0;
    }

    bool affects(Step step, size_t i) const {
        const TrackSize& s = sizes_[i];
        switch (step) {
            case Step::Minimum: return intrinsic(s.min);
            case Step::ContentMin: return s.min.kind == Kind::MinContent || s.min.kind == Kind::MaxContent;
            case Step::MaxContentMin:
                return s.min.kind == Kind::MaxContent ||
                       (axis_.constraint == SizeConstraint::MaxContent && s.min.kind == Kind::Auto && s.fitLimit < 0 &&
                        s.max.kind != Kind::Length);
            case Step::IntrinsicMax: return intrinsic(s.max);
            case Step::MaxContentMax: return s.max.kind == Kind::MaxContent || s.max.kind == Kind::Auto;
        }
        return false;
    }

    static bool growsLimit(Step s) { return s == Step::IntrinsicMax || s == Step::MaxContentMax; }

    // How large a step may make the track before it goes beyond limits.
    float roomLimit(size_t i, bool limits) const {
        const Track& t = tracks_[i];
        const float fit = sizes_[i].fitLimit;
        if (!limits) return fit >= 0 ? std::min(t.limit, std::max(fit, t.base)) : t.limit;
        if (fit >= 0) return std::max(fit, t.base);
        return t.limit == kInfinite || t.growable ? kInfinite : t.limit;
    }

    // Distributes `space` equally over `into`, freezing each at its limit;
    // what no one could take.
    float distribute(float space, const std::vector<size_t>& into, bool limits) {
        for (size_t i : into) tracks_[i].frozen = false;
        size_t open = into.size();
        while (space > kSlack && open > 0) {
            const float share = space / static_cast<float>(open);
            float spent = 0;
            for (size_t i : into) {
                Track& t = tracks_[i];
                if (t.frozen) continue;
                const float now = (limits ? (t.limit == kInfinite ? t.base : t.limit) : t.base) + t.incurred;
                const float left = std::max(0.0f, roomLimit(i, limits) - now);
                const float add = std::min(share, left);
                t.incurred += add;
                spent += add;
                if (left <= share) {
                    t.frozen = true;
                    --open;
                }
            }
            space -= spent;
        }
        return space > kSlack ? space : 0.0f;
    }

    // One step over a group of items that span as many tracks (§12.5.1).
    void grow(Step step, const std::vector<const TrackItem*>& group) {
        const bool limits = growsLimit(step);
        for (Track& t : tracks_) {
            t.planned = 0;
            t.spanned = false;
        }
        std::vector<size_t> affected, beyond;
        for (const TrackItem* it : group) {
            affected.clear();
            float space = contribution(*it, step) - spannedGutters(*it);
            for (int k = it->start; k < it->start + it->span; ++k) {
                const size_t i = static_cast<size_t>(k);
                if (collapsed(i)) continue;
                const Track& t = tracks_[i];
                space -= limits && t.limit != kInfinite ? t.limit : t.base;
                if (affects(step, i)) affected.push_back(i);
            }
            if (affected.empty()) continue;
            for (size_t i : affected) {
                tracks_[i].incurred = 0;
                tracks_[i].spanned = true;
            }
            float left = distribute(std::max(0.0f, space), affected, limits);
            if (left > 0) {
                beyond.clear();
                for (size_t i : affected) {
                    const TrackBreadth& max = sizes_[i].max;
                    const bool wanted = step == Step::MaxContentMin
                        ? max.kind == Kind::MaxContent || max.kind == Kind::Auto : intrinsic(max);
                    if (wanted) beyond.push_back(i);
                }
                if (beyond.empty() && !limits) beyond = affected;
                // A limit is not taken past a fit-content() argument.
                if (limits) std::erase_if(beyond, [&](size_t i) { return sizes_[i].fitLimit >= 0; });
                for (size_t i : beyond) tracks_[i].incurred += left / static_cast<float>(beyond.size());
            }
            for (size_t i : affected) tracks_[i].planned = std::max(tracks_[i].planned, tracks_[i].incurred);
        }
        for (size_t i = 0; i < tracks_.size(); ++i) {
            Track& t = tracks_[i];
            if (collapsed(i)) continue;
            if (!limits) {
                t.base += t.planned;
                continue;
            }
            t.growable = false;
            if (!affects(step, i)) continue;
            if (t.limit == kInfinite) {
                if (!t.spanned) continue;
                t.limit = t.base + t.planned;
                t.growable = step == Step::IntrinsicMax;
            } else {
                t.limit += t.planned;
            }
        }
    }

    void raiseLimits() {
        for (Track& t : tracks_) t.limit = std::max(t.limit, t.base);
    }

    void growAll(const std::vector<const TrackItem*>& group) {
        for (Step s : {Step::Minimum, Step::ContentMin, Step::MaxContentMin}) grow(s, group);
        raiseLimits();
        for (Step s : {Step::IntrinsicMax, Step::MaxContentMax}) grow(s, group);
        raiseLimits();
    }

    // Items that cross a flexible track: only those tracks grow, by their factors.
    void growFlexible(const std::vector<const TrackItem*>& group) {
        for (Step step : {Step::Minimum, Step::ContentMin, Step::MaxContentMin}) {
            for (Track& t : tracks_) t.planned = 0;
            for (const TrackItem* it : group) {
                float space = contribution(*it, step) - spannedGutters(*it);
                float factors = 0;
                int count = 0;
                for (int k = it->start; k < it->start + it->span; ++k) {
                    const size_t i = static_cast<size_t>(k);
                    if (collapsed(i)) continue;
                    space -= tracks_[i].base;
                    if (!flexible(i) || !affects(step, i)) continue;
                    factors += sizes_[i].max.value;
                    ++count;
                }
                if (space <= 0 || count == 0) continue;
                for (int k = it->start; k < it->start + it->span; ++k) {
                    const size_t i = static_cast<size_t>(k);
                    if (!flexible(i) || !affects(step, i)) continue;
                    const float part = factors > 0 ? sizes_[i].max.value / factors : 1.0f / static_cast<float>(count);
                    tracks_[i].planned = std::max(tracks_[i].planned, space * part);
                }
            }
            for (Track& t : tracks_) t.base += t.planned;
        }
        raiseLimits();
    }

    void resolveIntrinsic() {
        std::vector<const TrackItem*> plain, crossing;
        for (const TrackItem& it : items_) {
            bool any = false, flex = false;
            for (int i = it.start; i < it.start + it.span; ++i) {
                const TrackSize& s = sizes_[static_cast<size_t>(i)];
                any |= intrinsic(s.min) || intrinsic(s.max);
                flex |= flexible(static_cast<size_t>(i));
            }
            if (flex) crossing.push_back(&it);
            else if (any) plain.push_back(&it);
        }
        std::stable_sort(plain.begin(), plain.end(),
                         [](const TrackItem* a, const TrackItem* b) { return a->span < b->span; });
        std::vector<const TrackItem*> group;
        for (size_t i = 0; i < plain.size();) {
            group.clear();
            const int span = plain[i]->span;
            for (; i < plain.size() && plain[i]->span == span; ++i) group.push_back(plain[i]);
            growAll(group);
        }
        if (!crossing.empty()) growFlexible(crossing);
        for (Track& t : tracks_)
            if (t.limit == kInfinite) t.limit = t.base;
    }

    float total() const {
        float sum = gutters();
        for (const Track& t : tracks_) sum += t.base;
        return sum;
    }

    // The free space grows the bases equally towards the limits.
    void maximize() {
        if (axis_.constraint == SizeConstraint::MinContent) return;
        // (Rows go past a max-height where none is flexible, as in browsers.)
        if (axis_.available < 0) {
            float full = gutters();
            bool anyFlexible = false;
            for (size_t i = 0; i < tracks_.size(); ++i) {
                full += tracks_[i].limit;
                anyFlexible |= flexible(i);
            }
            if (!anyFlexible || axis_.maxSize < 0 || full <= axis_.maxSize) {
                for (Track& t : tracks_) t.base = t.limit;
                return;
            }
        }
        std::vector<size_t> all;
        for (size_t i = 0; i < tracks_.size(); ++i) {
            tracks_[i].incurred = 0;
            if (!flexible(i) && tracks_[i].limit > tracks_[i].base) all.push_back(i);
        }
        const float room = axis_.available >= 0 ? axis_.available : axis_.maxSize;
        distribute(room - total(), all, false);
        for (size_t i : all) tracks_[i].base += tracks_[i].incurred;
    }

    // The size of an fr that fills `space` with the tracks from `first` (§12.7.1).
    float frSize(size_t first, size_t last, float space) const {
        std::vector<uint8_t> fixed(last - first, 0);
        for (;;) {
            float left = space, factors = 0;
            for (size_t i = first; i < last; ++i) {
                if (flexible(i) && !fixed[i - first]) factors += sizes_[i].max.value;
                else left -= tracks_[i].base;
            }
            const float fr = std::max(0.0f, left) / std::max(factors, 1.0f);
            bool again = false;
            for (size_t i = first; i < last; ++i) {
                if (!flexible(i) || fixed[i - first] || !(fr * sizes_[i].max.value < tracks_[i].base - kSlack)) continue;
                fixed[i - first] = 1;
                again = true;
            }
            if (!again) return fr;
        }
    }

    void expandFlexible() {
        const size_t n = tracks_.size();
        bool any = false;
        for (size_t i = 0; i < n; ++i) any |= flexible(i);
        if (!any || axis_.constraint == SizeConstraint::MinContent) return;
        float fr = 0;
        if (axis_.available >= 0) {
            fr = frSize(0, n, axis_.available - gutters());
        } else {
            for (size_t i = 0; i < n; ++i)
                if (flexible(i)) fr = std::max(fr, tracks_[i].base / std::max(1.0f, sizes_[i].max.value));
            for (const TrackItem& it : items_) {
                bool crosses = false;
                for (int i = it.start; i < it.start + it.span; ++i) crosses |= flexible(static_cast<size_t>(i));
                if (!crosses) continue;
                fr = std::max(fr, frSize(static_cast<size_t>(it.start), static_cast<size_t>(it.start + it.span),
                                         it.maxContent - spannedGutters(it)));
            }
            float full = gutters();
            for (size_t i = 0; i < n; ++i)
                full += flexible(i) ? std::max(tracks_[i].base, fr * sizes_[i].max.value) : tracks_[i].base;
            if (axis_.minSize >= 0 && full < axis_.minSize) fr = frSize(0, n, axis_.minSize - gutters());
            else if (axis_.maxSize >= 0 && full > axis_.maxSize) fr = frSize(0, n, axis_.maxSize - gutters());
        }
        for (size_t i = 0; i < n; ++i)
            if (flexible(i)) tracks_[i].base = std::max(tracks_[i].base, fr * sizes_[i].max.value);
    }

    void stretchAuto() {
        const float room = axis_.available >= 0 ? axis_.available : axis_.minSize;
        if (room < 0 || axis_.constraint != SizeConstraint::None) return;
        const auto stretches = [&](size_t i) {
            return !collapsed(i) && sizes_[i].max.kind == Kind::Auto && sizes_[i].fitLimit < 0;
        };
        size_t count = 0;
        for (size_t i = 0; i < tracks_.size(); ++i) count += stretches(i);
        const float space = room - total();
        if (count == 0 || space <= 0) return;
        for (size_t i = 0; i < tracks_.size(); ++i)
            if (stretches(i)) tracks_[i].base += space / static_cast<float>(count);
    }

    const TrackAxis& axis_;
    const std::vector<TrackSize>& sizes_;
    const std::vector<TrackItem>& items_;
    std::vector<Track> tracks_;
};

}  // namespace

float gutterTotal(size_t tracks, const std::vector<uint8_t>& collapsed, float gap) {
    size_t open = 0;
    for (size_t i = 0; i < tracks; ++i) open += !(i < collapsed.size() && collapsed[i]);
    return open > 1 ? gap * static_cast<float>(open - 1) : 0.0f;
}

std::vector<float> sizeTracks(const TrackAxis& axis, const std::vector<TrackItem>& items) {
    return Sizer(axis, items).run();
}

} // namespace htmlayout::layout
