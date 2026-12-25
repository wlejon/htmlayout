#include "css/custom_rules.h"
#include "css/color.h"
#include "css/math_functions.h"
#include "css/value_functions.h"
#include "from_chars_compat.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <initializer_list>

namespace htmlayout::css {

namespace {

std::string lowered(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

constexpr std::string_view kTypes[] = {
    "length", "number", "percentage", "length-percentage", "color", "image", "url", "integer", "angle", "time",
    "resolution", "transform-function", "transform-list", "custom-ident", "string"};

bool oneOf(std::string_view s, std::initializer_list<std::string_view> list) {
    return std::find(list.begin(), list.end(), s) != list.end();
}

bool isLengthUnit(std::string_view u) {
    if (u.size() >= 3 && (u[0] == 's' || u[0] == 'l' || u[0] == 'd') && u[1] == 'v') u.remove_prefix(1);
    return oneOf(u, {"px", "em", "rem", "ex", "ch", "vw", "vh", "vi", "vb", "vmin", "vmax", "cm", "mm", "q", "in", "pc", "pt"});
}

bool isName(std::string_view s) {
    if (s.empty() || std::isdigit(static_cast<unsigned char>(s[0]))) return false;
    return std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isalnum(c) || c == '-' || c == '_' || c >= 0x80; });
}

// The name of the function `v` is one call of, or "".
std::string callName(std::string_view v) {
    const size_t open = v.find('(');
    if (open == std::string_view::npos || open == 0 || v.back() != ')' || !isName(v.substr(0, open))) return {};
    int depth = 0;
    for (size_t i = open; i < v.size(); ++i) {
        if (v[i] == '(') ++depth;
        else if (v[i] == ')' && --depth == 0 && i + 1 != v.size()) return {};
    }
    return lowered(v.substr(0, open));
}

// A number with a unit, or a math function that may come to one.
bool isNumeric(std::string_view v, std::string_view type) {
    std::string folded(v);
    if (isMathFunctionName(callName(v))) {
        foldMath(folded);
        // What is left has units only the element's font or box can tell.
        if (isMathFunctionName(callName(folded))) return oneOf(type, {"length", "length-percentage", "percentage"});
    }
    std::string_view s = folded;
    if (!s.empty() && s[0] == '+') s.remove_prefix(1);
    double n = 0;
    const auto [end, ec] = htmlayout::from_chars_fp(s.data(), s.data() + s.size(), n);
    if (ec != std::errc() || !std::isfinite(n)) return false;
    const std::string unit = lowered(std::string_view(end, static_cast<size_t>(s.data() + s.size() - end)));
    if (type == "number") return unit.empty();
    if (type == "integer") return unit.empty() && n == std::floor(n);
    if (type == "percentage") return unit == "%";
    if (type == "length") return unit.empty() ? n == 0 : isLengthUnit(unit);
    if (type == "length-percentage") return unit.empty() ? n == 0 : unit == "%" || isLengthUnit(unit);
    if (type == "angle") return oneOf(unit, {"deg", "rad", "grad", "turn"});
    if (type == "time") return oneOf(unit, {"s", "ms"});
    return type == "resolution" && oneOf(unit, {"dppx", "dpi", "dpcm", "x"});
}

bool isOfType(std::string_view v, std::string_view type) {
    if (v.empty()) return false;
    if (type == "color") {
        const std::string l = lowered(v);
        Color c;
        return l == "currentcolor" || l.starts_with("light-dark(") || tryParseColor(std::string(v), c);
    }
    if (type == "custom-ident")
        return isName(v) && !oneOf(lowered(v), {"inherit", "initial", "unset", "revert", "revert-layer", "default"});
    if (type == "string") return v.size() > 1 && (v[0] == '"' || v[0] == '\'') && v.back() == v[0];
    if (type == "url") return callName(v) == "url";
    if (type == "image") {
        const std::string name = callName(v);
        return name == "url" || name.ends_with("gradient") || name == "image-set" || name == "cross-fade";
    }
    if (type == "transform-function")
        return oneOf(callName(v), {"matrix", "matrix3d", "translate", "translatex", "translatey", "translatez", "translate3d",
                                   "scale", "scalex", "scaley", "scalez", "scale3d", "rotate", "rotatex", "rotatey", "rotatez",
                                   "rotate3d", "skew", "skewx", "skewy", "perspective"});
    return isNumeric(v, type);
}

std::vector<std::string_view> words(std::string_view s) {
    std::vector<std::string_view> out;
    for (std::string_view w : topLevelParts(s, ' '))
        if (!w.empty()) out.push_back(w);
    return out;
}

// One alternative of a syntax: what it names, and whether it is a list.
struct Component {
    std::string_view name;
    bool type = false;
    char list = 0;  // '+' separated by spaces, '#' by commas
};

bool componentOf(std::string_view s, Component& out) {
    out = {};
    if (!s.empty() && (s.back() == '+' || s.back() == '#')) { out.list = s.back(); s.remove_suffix(1); }
    if (s.size() > 2 && s.front() == '<' && s.back() == '>') {
        out.name = s.substr(1, s.size() - 2);
        out.type = true;
        if (out.name == "transform-list") return out.list == 0;
        return std::find(std::begin(kTypes), std::end(kTypes), out.name) != std::end(kTypes);
    }
    out.name = s;
    return isName(s);
}

bool matchesComponent(std::string_view v, Component c) {
    if (c.name == "transform-list" && c.type) c = {"transform-function", true, '+'};
    const auto one = [&](std::string_view item) { return c.type ? isOfType(item, c.name) : item == c.name; };
    if (!c.list) return one(v);
    const auto items = c.list == '+' ? words(v) : topLevelParts(v, ',');
    return !items.empty() && std::all_of(items.begin(), items.end(), one);
}

bool mediaHolds(const std::vector<std::string>& conditions, const MediaContext* media) {
    if (!media) return true;
    return std::all_of(conditions.begin(), conditions.end(),
                       [&](const std::string& c) { return evaluateMediaQuery(c, *media); });
}

}  // namespace

bool isSyntax(std::string_view syntax) {
    syntax = trimmed(syntax);
    if (syntax == "*") return true;
    Component c;
    for (const std::string_view part : topLevelParts(syntax, '|'))
        if (!componentOf(part, c)) return false;
    return true;
}

bool matchesSyntax(std::string_view value, std::string_view syntax) {
    syntax = trimmed(syntax);
    value = trimmed(value);
    if (syntax == "*") return true;
    Component c;
    for (const std::string_view part : topLevelParts(syntax, '|'))
        if (componentOf(part, c) && matchesComponent(value, c)) return true;
    return false;
}

const FunctionRule* CustomRules::customFunction(std::string_view name) const {
    for (auto it = functions_.rbegin(); it != functions_.rend(); ++it)
        if (it->name == name) return &*it;
    return nullptr;
}

bool CustomRules::registerProperty(const PropertyRule& rule) {
    if (!ComputedStyle::isCustom(rule.name) || !isSyntax(rule.syntax)) return false;
    if (rule.syntax != "*" && !(rule.hasInitialValue && matchesSyntax(rule.initialValue, rule.syntax))) return false;
    for (const PropertyRule& r : scripted_)
        if (r.name == rule.name) return false;
    scripted_.push_back(rule);
    rebuild();
    return true;
}

void CustomRules::addCustomRules(const Stylesheet& sheet, const MediaContext* media) {
    hasMedia_ = media != nullptr;
    if (media) media_ = *media;
    for (const FunctionRule& f : sheet.functions) {
        if (!mediaHolds(f.mediaConditions, media)) continue;
        noteValue(f.result);
        for (const auto& local : f.locals) noteValue(local.second);
        for (const auto& p : f.parameters) noteValue(p.defaultValue);
        functions_.push_back(f);
    }
    for (const FontPaletteRule& p : sheet.fontPalettes)
        if (mediaHolds(p.mediaConditions, media)) fontPalettes_.push_back(p);
    for (const FontFeatureValuesRule& v : sheet.fontFeatureValues)
        if (mediaHolds(v.mediaConditions, media)) fontFeatureValues_.push_back(v);
    bool added = false;
    for (const PropertyRule& p : sheet.properties) {
        if (!mediaHolds(p.mediaConditions, media)) continue;
        declared_.push_back(p);
        added = true;
    }
    if (added) rebuild();
}

void CustomRules::clearCustomRules() {
    functions_.clear();
    fontPalettes_.clear();
    fontFeatureValues_.clear();
    declared_.clear();
    attributes_.clear();
    siblings_ = random_ = false;
    rebuild();
}

void CustomRules::rebuild() {
    if (declared_.empty() && scripted_.empty()) { registered_ = nullptr; return; }
    auto out = std::make_shared<RegisteredVars>();
    const auto add = [&](const PropertyRule& p) {
        out->syntax[p.name] = p.syntax;
        if (p.hasInitialValue) out->initials[p.name] = p.initialValue;
        else out->initials.erase(p.name);
        if (p.inherits) out->ownOnly.erase(p.name);
        else out->ownOnly.insert(p.name);
    };
    for (const PropertyRule& p : declared_) add(p);
    for (const PropertyRule& p : scripted_) add(p);
    registered_ = std::move(out);
}

void CustomRules::noteValue(std::string_view value) {
    if (value.find('(') == std::string_view::npos) return;
    if (value.find("sibling-") != std::string_view::npos) siblings_ = true;
    if (value.find("random(") != std::string_view::npos) random_ = true;
    for (size_t at = value.find("attr("); at != std::string_view::npos; at = value.find("attr(", at + 5)) {
        const std::string_view rest = trimmed(value.substr(at + 5));
        std::string name(rest.substr(0, std::min(rest.find_first_of(" ,)\t\n"), rest.size())));
        if (!name.empty() && std::find(attributes_.begin(), attributes_.end(), name) == attributes_.end())
            attributes_.push_back(std::move(name));
    }
}

void CustomRules::appendReadFacts(const ElementRef& elem, std::string_view inlineStyle, std::string& out) const {
    const auto add = [&](std::string_view name, std::string_view value) {
        out += name;
        out += '=';
        out += value;
        out += '\0';
    };
    for (const std::string& name : attributes_)
        if (elem.hasAttribute(name)) add(name, elem.getAttribute(name));
    const auto inlineReads = [&](std::string_view what) { return inlineStyle.find(what) != std::string_view::npos; };
    if (siblings_ || inlineReads("sibling-")) {
        add(":index", std::to_string(elem.childIndex()));
        add(":count", std::to_string(elem.siblingCount()));
    }
    // (An attribute the inline style names is not known here: the element
    // shares its style with none.)
    if (random_ || inlineReads("random(") || inlineReads("attr(")) add(":element", std::to_string(elem.identity()));
}

}  // namespace htmlayout::css
