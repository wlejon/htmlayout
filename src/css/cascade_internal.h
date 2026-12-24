#pragma once
// Which of two matched declarations wins (CSS Cascade 5 §6). Internal to css/:
// the cascade sorts by it, and explain() tells by which step a loser lost.
#include "css/cascade.h"

namespace htmlayout::css {

/// The element's presentation attributes (cascade.cpp).
void collectPresentationAttrs(const ElementRef& elem, std::vector<std::pair<std::string_view, std::string_view>>& out);
/// `value` with its var()s replaced; "unset" when one has no value.
std::string substituteVars(const std::string& value, const ComputedStyle& style, const ComputedStyle* parentStyle);

enum class CascadeStep : uint8_t { Importance, Origin, Layer, Specificity, Order };

// The first step that tells `a` from `b` (anything with important, origin,
// layerOrder, specificity and order), and whether `a` applies before `b`, so
// that `b` wins.
template <typename M>
CascadeStep cascadeStep(const M& a, const M& b, bool& before) {
    const auto tell = [&](CascadeStep step, bool b4) { before = b4; return step; };

    // Important declarations come after normal ones (applied last = wins)
    if (a.important != b.important) return tell(CascadeStep::Importance, !a.important);

    // Origin ordering (CSS Cascade L5):
    //   Normal:    UA < User < Author  (author wins)
    //   Important: Author < User < UA  (UA wins)
    if (a.origin != b.origin) {
        const int ra = static_cast<int>(a.origin), rb = static_cast<int>(b.origin);
        return tell(CascadeStep::Origin, a.important ? ra > rb : ra < rb);
    }

    // Layer ordering (-1 = unlayered). Normal: unlayered beats layered, later
    // layers beat earlier. !important: the other way round.
    if (a.layerOrder != b.layerOrder) {
        const bool normal = a.layerOrder == -1 ? false : b.layerOrder == -1 ? true : a.layerOrder < b.layerOrder;
        return tell(CascadeStep::Layer, a.important ? !normal : normal);
    }

    // Higher specificity wins (comes later), then the later in source order.
    if (a.specificity != b.specificity) return tell(CascadeStep::Specificity, a.specificity < b.specificity);
    return tell(CascadeStep::Order, a.order < b.order);
}

template <typename M>
bool cascadesBefore(const M& a, const M& b) {
    bool before = false;
    cascadeStep(a, b, before);
    return before;
}

}  // namespace htmlayout::css
