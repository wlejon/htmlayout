#pragma once
#include "css/properties.h"
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace htmlayout::css {

// Computed style: the final resolved CSS properties for one element.
//
// Keyed heterogeneously (see SvHash/SvEq in properties.h): layout reads this map
// hundreds of thousands of times per pass, almost always with a string literal,
// and a plain std::string-keyed map would build — and for any name longer than
// the 15-char small-string limit, heap-allocate — a key on every single read.
using StyleMap = std::unordered_map<std::string, std::string, SvHash, SvEq>;

// What the @property rules and CSS.registerProperty() say of custom
// properties. Built once for a cascade and shared by every style of it.
struct RegisteredVars {
    StyleMap syntax;    // every registered name, and its syntax ("*" for any)
    StyleMap initials;  // the initial values of those that have one
    std::unordered_set<std::string, SvHash, SvEq> ownOnly;  // `inherits: false`
};

// The map holds what the element itself computed: the properties its rules set
// and the ordinary inherited values copied from its parent. Custom properties
// (`--*`) are the exception. A design-token sheet declares a hundred of them on
// :root and every element inherits all of them, and copying that set into every
// element's map was the single largest cost of resolving a style — a hundred
// string insertions, and a hundred destructions when the style was replaced,
// per element, for values that are identical down the whole tree. So inherited
// custom properties are not in the map. They are a flat set shared by pointer
// (`inheritedVars`): an element that declares none hands its children the very
// pointer it was handed, and only an element that declares some builds a new
// set (its inherited set plus its own) — once, for all of its children.
//
// Two consequences for readers. `find("--x")` on the map answers only for an
// element's OWN declarations; the value an element actually sees is
// `customProperty("--x")`. And a change to an ancestor's custom properties
// shows up on a descendant as a different `inheritedVars` pointer, which is
// what a consumer's restyle scoping compares (the pointer is kept stable when
// the set's contents do not change — see stableChildVarsFrom).
class ComputedStyle : public StyleMap {
public:
    using StyleMap::StyleMap;
    ComputedStyle() = default;
    ComputedStyle(const StyleMap& m) : StyleMap(m) {}
    ComputedStyle(StyleMap&& m) : StyleMap(std::move(m)) {}

    // Custom properties inherited from ancestors (never this element's own).
    std::shared_ptr<const StyleMap> inheritedVars;
    // The registered custom properties; null when there are none.
    std::shared_ptr<const RegisteredVars> registered;

    static bool isCustom(std::string_view name) {
        return name.size() >= 2 && name[0] == '-' && name[1] == '-';
    }

    // The custom property `name` as this element sees it: its own declaration
    // first, then the inherited set, then a registered one's initial value.
    // Null when none defines it.
    const std::string* customProperty(std::string_view name) const {
        auto it = find(name);
        if (it != end()) return &it->second;
        if (inheritedVars) {
            auto vit = inheritedVars->find(name);
            if (vit != inheritedVars->end()) return &vit->second;
        }
        if (registered) {
            auto rit = registered->initials.find(name);
            if (rit != registered->initials.end()) return &rit->second;
        }
        return nullptr;
    }

    // The set this element's children inherit: its own custom properties laid
    // over the set it inherited. Built on first use and cached, so a parent
    // with a hundred tokens builds the set once rather than per child; a parent
    // with no custom properties of its own passes its inherited pointer through.
    std::shared_ptr<const StyleMap> varsForChildren() const {
        if (childVarsBuilt_) return childVars_;
        childVarsBuilt_ = true;
        bool own = false;
        for (auto& kv : *this) if (handsDown(kv.first)) { own = true; break; }
        if (!own) { childVars_ = inheritedVars; return childVars_; }
        auto m = std::make_shared<StyleMap>();
        if (inheritedVars) *m = *inheritedVars;
        for (auto& kv : *this) if (handsDown(kv.first)) (*m)[kv.first] = kv.second;
        childVars_ = m;
        return childVars_;
    }

    // Keep the children's pointer stable across a re-resolve: if the set this
    // style would hand down equals the one `previous` (the style it replaces)
    // handed down, adopt that pointer, so descendants comparing pointers see
    // no change when nothing changed.
    void stableChildVarsFrom(const ComputedStyle& previous) {
        if (!previous.childVarsBuilt_) return;
        auto mine = varsForChildren();
        auto theirs = previous.childVars_;
        if (mine == theirs) return;
        if (mine && theirs && *mine == *theirs) childVars_ = theirs;
    }

private:
    bool handsDown(const std::string& name) const {
        return isCustom(name) && !(registered && registered->ownOnly.count(name));
    }

    mutable std::shared_ptr<const StyleMap> childVars_;
    mutable bool childVarsBuilt_ = false;
};

}  // namespace htmlayout::css
