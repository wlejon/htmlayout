#include "css/properties.h"

#include <array>
#include <utility>

namespace htmlayout::css {

static bool known(std::string_view name) {
    return !initialValueRef(name).empty() || shorthandProperties().count(name) != 0;
}

// The older names CSS still answers to (CSS Compat 4 §3, and the "legacy name
// aliases" of the modules). A -webkit- name is the property without it, where
// there is one and the prefixed name is not a property of its own.
std::string_view aliasedProperty(std::string_view name) {
    static constexpr std::array<std::pair<std::string_view, std::string_view>, 8> kRenamed{{
        {"grid-gap", "gap"}, {"grid-row-gap", "row-gap"}, {"grid-column-gap", "column-gap"},
        {"word-wrap", "overflow-wrap"}, {"-moz-user-select", "user-select"}, {"-moz-appearance", "appearance"},
        {"text-align-all", "text-align"}, {"font-width", "font-stretch"},
    }};
    if (name.size() < 8) return {};
    if (name[0] != '-' && name[0] != 'g' && name[0] != 'w' && name[0] != 't' && name[0] != 'f') return {};
    for (const auto& [old, now] : kRenamed) if (name == old) return now;
    constexpr std::string_view kPrefix = "-webkit-";
    if (!name.starts_with(kPrefix)) return {};
    const std::string_view plain = name.substr(kPrefix.size());
    // -webkit-box-*, -webkit-line-clamp, -webkit-mask*: their own.
    if (plain.starts_with("mask") || known(name)) return {};
    return known(plain) ? plain : std::string_view{};
}

}  // namespace htmlayout::css
