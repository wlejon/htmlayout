#pragma once
// An element's own custom properties computed (CSS Variables 1 §2, §3): the
// CSS-wide keywords and the roll-backs taken, var() and its like replaced,
// those in a cycle found, a registered one held to its syntax.
#include "css/value_functions.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace htmlayout::css {

struct CustomDeclaration {
    const std::string* property;
    const std::string* value;
    bool author = true;    // false: of the browser's or the user's sheet
    int layer = -1;        // -1 unlayered
    bool isInline = false;
    size_t rule = 0;       // which rule it is in, its place among the matched
};

// Writes to `style` the value of every custom property `declared`, the
// declarations in cascade order, the winner last. "" is the guaranteed-invalid
// value, which hides what the parent has; an empty value is " ".
// `style.inheritedVars` and `style.registered` are set already.
void computeCustomProperties(ComputedStyle& style, const std::vector<CustomDeclaration>& declared,
                             const ComputedStyle* parentStyle, const ElementRef* elem, const CustomRules* rules);

// Whether each var() in `value` is well formed: a custom property's name, or a
// function that gives one, and a fallback whose braces hold all of it.
bool referencesHold(std::string_view value);

}  // namespace htmlayout::css
