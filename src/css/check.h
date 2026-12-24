#pragma once
// Is a declaration one CSS has? What the parser marks (Declaration::problem),
// what @supports and CSS.supports() answer by, and what a consumer warns of.
#include <cstdint>
#include <string>
#include <string_view>

namespace htmlayout::css {

enum class DeclarationProblem : uint8_t {
    None,
    UnknownProperty,  // no such property here
    BadValue,         // a property there is, with a value it cannot take
};

// None when in doubt: a value is refused only where the property's values are
// few and known (keywords, colours, lengths). Custom properties, prefixed
// names and values, and values holding var(), env() or attr() always pass.
DeclarationProblem checkDeclaration(std::string_view property, std::string_view value);

// Whether this library or its host reads the property (so @supports says yes),
// a shorthand's longhands included. Lower case.
bool isReadProperty(std::string_view property);

// The property or keyword `property: value` probably meant; "" when none is near.
std::string nearestDeclaration(std::string_view property, std::string_view value);

}  // namespace htmlayout::css
