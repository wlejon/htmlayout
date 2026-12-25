#pragma once
// What the parser makes of @scope, @property and @function.
#include "css/selector.h"

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace htmlayout::css {

// @property --name { syntax: "<length>"; inherits: false; initial-value: 0px }
struct PropertyRule {
    std::string name;  // with its dashes
    std::string syntax;
    bool inherits = false;
    std::string initialValue;
    bool hasInitialValue = false;
    std::vector<std::string> mediaConditions;  // the enclosing @media, all of which must match
};

// @function --name(--a <length>: 1px, --b) returns <length> { --local: ...; result: ... }
struct FunctionRule {
    struct Parameter {
        std::string name;
        std::string syntax = "*";
        std::string defaultValue;
        bool hasDefault = false;
    };
    std::string name;  // with its dashes
    std::vector<Parameter> parameters;
    std::string returns = "*";
    std::vector<std::pair<std::string, std::string>> locals;
    std::string result;
    std::vector<std::string> mediaConditions;
};

// The prelude of an @scope (CSS Cascade 6 §3): its rules match only what is
// inside an element `start` matches and not inside one `end` matches.
struct ScopeLimits {
    std::vector<Selector> start;  // empty: the root element, or the root of `outer`
    std::vector<Selector> end;
    std::shared_ptr<const ScopeLimits> outer;  // the @scope this one is in
};

// The limits a prelude gives, "(.card) to (.content, > img)". `parents` are the
// selectors of the style rule it is nested in, which `&` stands for, or null.
// Null for a prelude that is not one.
std::shared_ptr<const ScopeLimits> parseScopeLimits(const std::string& prelude, const std::vector<std::string>* parents,
                                                    std::shared_ptr<const ScopeLimits> outer);

// Whether `selector` matches `elem` within `limits`, and how many steps up the
// nearest scoping root it does so for is.
bool matchesInScope(const ScopeLimits& limits, const Selector& selector, const ElementRef& elem, int& distance);

// The element `:scope` is while a scoped rule is being matched; null otherwise.
const ElementRef* matchingScopeRoot();

// The rule a prelude and the descriptors of its block give, or false.
using Descriptors = std::vector<std::pair<std::string, std::string>>;
bool parsePropertyRule(const std::string& prelude, const Descriptors& descriptors, PropertyRule& out);
bool parseFunctionRule(const std::string& prelude, const Descriptors& descriptors, FunctionRule& out);

// The url()s of a @font-face `src` list a font loader can use, in order:
// each comma-separated entry's url, skipping local(), an entry whose format()
// is not TrueType, OpenType, a collection, WOFF or WOFF2, one whose tech()
// names something a loader has no reader for (color-svg, features-graphite,
// incremental ones) and, with no format(), a file that is .eot/.svg.
std::vector<std::string> fontFaceSources(const std::string& value);

}  // namespace htmlayout::css
