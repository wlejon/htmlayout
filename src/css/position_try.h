#pragma once
// The @position-try rules of a cascade (CSS Anchor Positioning 1 §6.4), by
// name. Cascade derives from it: addStylesheet() fills it, clear() empties it.
#include "css/parser.h"
#include <string_view>
#include <vector>

namespace htmlayout::css {

class PositionTryRules {
public:
    // The rule named `name` (with its dashes), the last added winning. Null
    // when no sheet has one. Valid until the next addStylesheet() or clear().
    const PositionTryRule* positionTry(std::string_view name) const;

protected:
    void addPositionTries(const Stylesheet& sheet, const MediaContext* media);
    void clearPositionTries() { positionTries_.clear(); }

private:
    std::vector<PositionTryRule> positionTries_;
};

}  // namespace htmlayout::css
