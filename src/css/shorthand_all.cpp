// `all` (CSS Cascade 5 §3.2): every property but `direction`, `unicode-bidi`
// and the custom ones, which takes the CSS-wide keywords alone.
#include "css/logical.h"
#include "css/shorthand_internal.h"

#include <algorithm>

namespace htmlayout::css {

namespace {

const std::vector<std::string>& resetByAll() {
    static const std::vector<std::string> names = [] {
        std::vector<std::string> out;
        const auto add = [&out](const std::string& name) {
            if (name != "direction" && name != "unicode-bidi" && !isLogicalProperty(name)) out.push_back(name);
        };
        for (const PropertyDef& def : knownProperties())
            if (!isShorthandProperty(def.name)) add(def.name);
        // What a shorthand is kept as may be in no table (`transition` whole,
        // beside its longhands).
        for (const std::string_view shorthand : shorthandProperties())
            if (shorthand != "all")
                for (const ExpandedDecl& d : expandShorthand(std::string(shorthand), "unset")) add(d.property);
        std::sort(out.begin(), out.end());
        out.erase(std::unique(out.begin(), out.end()), out.end());
        return out;
    }();
    return names;
}

}  // namespace

std::vector<ExpandedDecl> expandAllShorthand(const std::string& value) {
    std::vector<ExpandedDecl> out;
    out.reserve(resetByAll().size());
    for (const std::string& name : resetByAll()) out.push_back({name, value});
    return out;
}

}  // namespace htmlayout::css
