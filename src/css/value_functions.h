#pragma once
// The functions a declared value is rid of before anything reads it (CSS
// Values 5 §7 "arbitrary substitution functions", and the tree-counting and
// random ones): var(), attr(), if(), env(), sibling-index(), sibling-count(),
// random() and a @function's --name().
#include "css/custom_rules.h"
#include "css/selector.h"

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace htmlayout::css {

struct ValueContext {
    const ComputedStyle& style;               // the element's own, as far as it is known
    const ComputedStyle* parentStyle = nullptr;
    const ElementRef* elem = nullptr;         // null: attr() and its like take their fallbacks
    const CustomRules* rules = nullptr;       // for --name() and media()
    std::string_view property;                // whose value it is
    // Asked for a custom property before `style` is: false when it has no say,
    // else the value, null for one that has none. `style` is then not asked.
    const std::function<bool(std::string_view, const std::string*&)>* own = nullptr;
};

// Whether `value` holds any of them. A plain `attr(name)` counts, though in
// `content` it stays as it is: generated content reads it.
bool hasValueFunctions(std::string_view value);

// `value` with all of them replaced. `invalid` is set when one has nothing to
// give: the declaration is then invalid at computed-value time and acts as
// `unset`. (Nothing at all is a value too, of a custom property.)
std::string resolveValueFunctions(const std::string& value, const ValueContext& context, bool& invalid);

// The parts of `s` between `separator`s that stand outside parentheses,
// brackets, braces and quotes, trimmed. ' ' is any white space.
std::vector<std::string_view> topLevelParts(std::string_view s, char separator);

// `s` without the white space around it.
std::string_view trimmed(std::string_view s);

}  // namespace htmlayout::css
