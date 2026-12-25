#pragma once
// The @property and @function rules of a cascade, and which of an element's
// own facts (attributes, place among its siblings) the values in its sheets
// read. Cascade derives from it: addStylesheet() fills it, clear() empties it.
#include "css/at_rules.h"
#include "css/computed_style.h"
#include "css/parser.h"
#include "css/position_try.h"

#include <memory>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace htmlayout::css {

class CustomRules : public PositionTryRules {
public:
    // The function `name` (with its dashes), the last added winning. Null when
    // no sheet has one. Valid until the next addStylesheet() or clear().
    const FunctionRule* customFunction(std::string_view name) const;

    // CSS.registerProperty(). It outlives clear() and beats an @property of the
    // same name. False when the name is registered already or the initial value
    // is not of the syntax.
    bool registerProperty(const PropertyRule& rule);
    bool isRegisteredByScript(std::string_view name) const {
        for (const PropertyRule& r : scripted_) if (r.name == name) return true;
        return false;
    }

    // The @font-palette-values and @font-feature-values rules, in order.
    const std::vector<FontPaletteRule>& fontPalettes() const { return fontPalettes_; }
    const std::vector<FontFeatureValuesRule>& fontFeatureValues() const { return fontFeatureValues_; }

    // Null when nothing is registered.
    const std::shared_ptr<const RegisteredVars>& registeredVars() const { return registered_; }

    // The media the sheets were last added for, for `if(media(...))`; null
    // when they were added for none.
    const MediaContext* mediaContext() const { return hasMedia_ ? &media_ : nullptr; }

protected:
    void addCustomRules(const Stylesheet& sheet, const MediaContext* media);
    void clearCustomRules();
    // Take note of what a declared value reads of the element it is for.
    void noteValue(std::string_view value);
    // Those facts of `elem`, appended as `name=value\0`; `inlineStyle`'s too.
    void appendReadFacts(const ElementRef& elem, std::string_view inlineStyle, std::string& out) const;
    bool readsFacts() const { return !attributes_.empty() || siblings_ || random_; }

private:
    void rebuild();

    std::vector<FunctionRule> functions_;
    std::vector<FontPaletteRule> fontPalettes_;
    std::vector<FontFeatureValuesRule> fontFeatureValues_;
    std::vector<PropertyRule> declared_, scripted_;
    std::shared_ptr<const RegisteredVars> registered_;
    MediaContext media_;
    bool hasMedia_ = false;
    std::vector<std::string> attributes_;  // named by attr(), each once
    bool siblings_ = false;                // sibling-index() or sibling-count()
    bool random_ = false;
};

// Whether `value` is of the syntax ("<length> | auto", "<color>+", "*"), as
// @property and attr(x type(...)) write it. var() must be substituted already.
bool matchesSyntax(std::string_view value, std::string_view syntax);
// Whether it is a syntax at all.
bool isSyntax(std::string_view syntax);

}  // namespace htmlayout::css
