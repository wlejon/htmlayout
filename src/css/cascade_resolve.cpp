#include "css/cascade.h"
#include "css/cascade_internal.h"
#include "css/check.h"
#include "css/custom_values.h"
#include "css/logical.h"
#include "css/math_functions.h"
#include "css/mathml.h"
#include "css/properties.h"
#include "css/text_values.h"
#include "css/value_functions.h"
#include "css/zoom.h"
#include <algorithm>
#include <cctype>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <unordered_set>

namespace htmlayout::css {

void collectPresentationAttrs(const ElementRef& elem,
                              std::vector<std::pair<std::string_view, std::string_view>>& out);

namespace {

// Check if a property name is a CSS custom property (starts with --)
bool isCustomProperty(const std::string& name) {
    return name.size() >= 2 && name[0] == '-' && name[1] == '-';
}

// The value a property takes when its declaration is `unset`: the parent's
// value for an inherited property, the initial value otherwise.
std::string unsetValue(const std::string& prop, const ComputedStyle* parentStyle) {
    if (isInherited(prop) && parentStyle) {
        if (isCustomProperty(prop)) {
            if (const std::string* cp = parentStyle->customProperty(prop)) return *cp;
        } else {
            auto it = parentStyle->find(prop);
            if (it != parentStyle->end()) return it->second;
        }
    }
    return initialValue(prop);
}

// A pseudo-element's declared value, with the CSS-wide keywords taken against
// the style it inherits from.
std::string pseudoValue(const std::string& prop, const std::string& value, const ComputedStyle& from) {
    if (value == "inherit") {
        const auto it = from.find(prop);
        return it != from.end() ? it->second : initialValue(prop);
    }
    if (value == "initial") return initialValue(prop);
    if (value == "unset" || value == "revert" || value == "revert-layer" || value == "revert-rule") return unsetValue(prop, &from);
    return value;
}

// What a page calls one ::view-transition-group() or a part of it.
struct TransitionPart {
    std::string_view name;
    std::vector<std::string_view> classes;
    std::string_view pseudo;
    bool onlyChild = false;
    bool followed = false;  // the first of two or more
};

// "view-transition-old(name class class):only-child", its '(' at `open`; or
// ":first-child", of an image pair with a ::view-transition-group-children()
// after it.
TransitionPart transitionPart(std::string_view text, size_t open) {
    TransitionPart part;
    part.pseudo = text.substr(0, open);
    const size_t close = text.rfind(')');
    part.onlyChild = close != std::string_view::npos && text.substr(close + 1) == ":only-child";
    part.followed = close != std::string_view::npos && text.substr(close + 1) == ":first-child";
    std::string_view args = text.substr(open + 1, (close == std::string_view::npos ? text.size() : close) - open - 1);
    for (bool first = true; !args.empty(); first = false) {
        const size_t space = std::min(args.find(' '), args.size());
        if (first) part.name = args.substr(0, space);
        else if (space > 0) part.classes.push_back(args.substr(0, space));
        args.remove_prefix(std::min(space + 1, args.size()));
    }
    return part;
}

// Whether a ::view-transition selector (`it` on, to the end of its compound)
// names `part`: its name, all of its classes, and the pseudo-classes after it.
bool selectsPart(std::vector<SimpleSelector>::const_iterator it, std::vector<SimpleSelector>::const_iterator end,
                 const TransitionPart& part) {
    if (!it->identArgs.empty()) {
        if (it->identArgs[0] != "*" && it->identArgs[0] != part.name) return false;
        for (size_t i = 1; i < it->identArgs.size(); ++i)
            if (std::find(part.classes.begin(), part.classes.end(), it->identArgs[i]) == part.classes.end()) return false;
    }
    for (++it; it != end; ++it) {
        if (it->type != SimpleSelectorType::PseudoClass) return false;
        // An image pair holds the old picture first and the new one after it.
        const bool only = part.onlyChild || (part.pseudo == "view-transition-image-pair" && !part.followed);
        const bool last = part.pseudo == "view-transition-new" || part.pseudo == "view-transition-group-children";
        if (it->value == "only-child") { if (!only) return false; }
        else if (it->value == "first-child") { if (!only && !part.followed && part.pseudo != "view-transition-old") return false; }
        else if (it->value == "last-child") { if (!only && !last) return false; }
        else return false;
    }
    return true;
}

// Whether a ::scroll-button()'s argument names the button on `side`, one of
// the four flow-relative ones, of a scroller styled `from`.
bool namesScrollSide(std::string_view arg, std::string_view side, const ComputedStyle& from) {
    if (arg == "*" || arg == side) return true;
    if (arg == "prev") return side == "block-start";
    if (arg == "next") return side == "block-end";
    const auto value = [&](const char* prop) {
        const auto it = from.find(prop);
        return it == from.end() ? std::string_view{} : std::string_view(it->second);
    };
    const std::string_view mode = value("writing-mode");
    const bool vertical = mode.starts_with("vertical") || mode.starts_with("sideways");
    const bool rtl = value("direction") == "rtl";
    const bool blockLeft = mode == "vertical-rl" || mode == "sideways-rl";   // lines go on to the left
    const bool end = side.ends_with("end");
    std::string_view physical;
    if (side.starts_with("block") != vertical) {   // up and down
        const bool flip = vertical && (rtl != (mode == "sideways-lr"));
        physical = end != flip ? "down" : "up";
    } else {
        const bool flip = vertical ? blockLeft : rtl;
        physical = end != flip ? "right" : "left";
    }
    return arg == physical;
}

// Whether the ::scroll-marker, ::scroll-marker-group or ::scroll-button() at
// `it` of a subject names the box `pseudo` (on `side`) that `box` stands for,
// with what follows it. One of a ::column is no element's.
bool selectsScrollPart(const std::vector<SimpleSelector>& simples, std::vector<SimpleSelector>::const_iterator it,
                       std::string_view pseudo, std::string_view side, const ComputedStyle& from, const ElementRef* box) {
    if (it->value != pseudo) return false;
    for (auto before = simples.begin(); before != it; ++before)
        if (before->type == SimpleSelectorType::PseudoElement) return false;
    if (!it->identArgs.empty() && !namesScrollSide(it->identArgs[0], side, from)) return false;
    for (++it; it != simples.end(); ++it)
        if (it->type == SimpleSelectorType::PseudoElement || !box || !matchSimple(*it, *box)) return false;
    return true;
}

// A checkbox or radio drawn as one (appearance: auto) is a mark of its own
// size: a page's `input { padding; border; background }` is for its text
// fields, and does not reach it.
void keepNativeMark(ComputedStyle& style, const ElementRef& elem) {
    const auto look = style.find("appearance");
    if (look == style.end() || look->second != "auto") return;
    const std::string_view type = elem.getAttribute("type");
    if (type != "checkbox" && type != "radio") return;
    for (const char* side : {"top", "right", "bottom", "left"}) {
        style.erase(std::string("padding-") + side);
        style.erase(std::string("border-") + side + "-style");
        style.erase(std::string("border-") + side + "-width");
    }
    style.erase("background-color");
    style.erase("background-image");
    style.erase("box-shadow");
    for (const char* side : {"width", "height"})
        if (auto it = style.find(side); it == style.end() || it->second == "auto") style[side] = "13px";
}

// Blockification (CSS Display §2.7): an inline-level display computes to its
// block-level equivalent when the box must be block-level: a flex or grid
// item (parentStyle displays flex/grid), an absolutely positioned box, or a
// float. Shared by elements and ::before/::after, whose parent is their
// originating element. Absent keys are initial values.
void blockify(ComputedStyle& style, const ComputedStyle* parentStyle) {
    auto own = [&](const char* k, const char* dflt) -> std::string {
        auto it = style.find(k);
        return (it != style.end()) ? it->second : std::string(dflt);
    };

    bool must = false;

    if (parentStyle) {
        auto pd = parentStyle->find("display");
        if (pd != parentStyle->end() &&
            (pd->second == "flex" || pd->second == "inline-flex" ||
             pd->second == "grid" || pd->second == "inline-grid"))
            must = true;  // (a)
    }
    if (!must) {
        const std::string pos = own("position", "static");
        if (pos == "absolute" || pos == "fixed") must = true;  // (b)
    }
    if (!must) {
        const std::string fl = own("float", "none");
        if (fl == "left" || fl == "right" || fl == "inline-start" ||
            fl == "inline-end") must = true;  // (c)
    }
    if (must) {
        const std::string d = own("display", "inline");
        if (d == "inline" || d == "inline-block" || d == "ruby" || d == "ruby-text") style["display"] = "block";
        else if (d == "inline-table") style["display"] = "table";
        else if (d == "inline-flex") style["display"] = "flex";
        else if (d == "inline-grid") style["display"] = "grid";
        else if (d == "-webkit-inline-box") style["display"] = "-webkit-box";
        else if (d == "math" || d == "inline math") style["display"] = "block math";
        // An out-of-flow box's static position is where its own display would
        // have put it: in the line, for an inline-level one.
        if (d.starts_with("inline"))
            if (const std::string pos = own("position", "static"); pos == "absolute" || pos == "fixed")
                style["-hl-was-inline"] = "1";
    }
}

// What `writing-mode` or `direction` comes to by the matched declarations, the
// last of which wins, before any is applied: the flow-relative ones are put on
// the sides these say. `substitute` gives a value with its functions replaced,
// "unset" when it is invalid.
template <typename M, typename Substitute>
std::string flowValue(const std::vector<M>& matched, std::string_view property, const ComputedStyle* parentStyle,
                      const Substitute& substitute) {
    bool reverted = false;   // `revert` goes back to what no page said
    for (auto m = matched.rbegin(); m != matched.rend(); ++m) {
        const bool says = *m->property == property || (*m->property == "all" && property != "direction");
        if (!says || (reverted && m->origin == Origin::Author)) continue;
        std::string value = hasValueFunctions(*m->value) ? substitute(*m->property, *m->value) : *m->value;
        if (value == "revert" && !reverted) { reverted = true; continue; }
        if (value == "initial") return initialValue(property);
        if (value == "inherit" || value == "unset" || value.starts_with("revert")) break;
        return value;
    }
    return unsetValue(std::string(property), parentStyle);
}

template <typename M, typename Substitute>
FlowSides matchedFlow(const std::vector<M>& matched, const ComputedStyle* parentStyle, const Substitute& substitute) {
    return flowSides(flowValue(matched, "writing-mode", parentStyle, substitute),
                     flowValue(matched, "direction", parentStyle, substitute));
}

// What the text properties compute to that need the rest of the style or the
// parent's: `white-space` of its two longhands, match-parent's side, and the
// writing mode of an inter-character annotation.
void computeText(ComputedStyle& style, const ComputedStyle* parentStyle) {
    const auto collapse = style.find("white-space-collapse"), wrap = style.find("text-wrap-mode");
    if (collapse != style.end() || wrap != style.end()) {
        const std::string_view word = layoutWhiteSpace(collapse != style.end() ? std::string_view(collapse->second) : "collapse",
                                                       wrap != style.end() ? std::string_view(wrap->second) : "wrap");
        style["white-space"] = word;
    }
    for (const char* name : {"text-align", "text-align-last"}) {
        const auto it = style.find(name);
        if (it == style.end() || !it->second.ends_with("match-parent")) continue;
        std::string side = initialValue(name);
        if (parentStyle) {
            if (const auto above = parentStyle->find(name); above != parentStyle->end()) side = above->second;
            if (side == "start" || side == "end") {
                const auto direction = parentStyle->find("direction");
                const bool rtl = direction != parentStyle->end() && direction->second == "rtl";
                side = rtl == (side == "start") ? "right" : "left";
            }
        }
        style[name] = std::move(side);
    }
    // An annotation between the characters of horizontal text is set downwards.
    const auto is = [&](const char* name, std::string_view value) {
        const auto it = style.find(name);
        return it != style.end() && it->second == value;
    };
    if (is("ruby-position", "inter-character") && is("display", "ruby-text")) {
        const auto mode = style.find("writing-mode");
        if (mode == style.end() || mode->second == "horizontal-tb") style["writing-mode"] = "vertical-rl";
    }
}

} // anonymous namespace

std::string substituteVars(const std::string& value, const ComputedStyle& style, const ComputedStyle* parentStyle) {
    bool invalid = false;
    const std::string out = resolveValueFunctions(value, {style, parentStyle, nullptr, nullptr, {}}, invalid);
    return invalid ? "unset" : out;
}

ComputedStyle Cascade::resolveMatched(const ElementRef& elem, const std::vector<uint32_t>& rules,
                                      const std::string& inlineStyle,
                                      const ComputedStyle* parentStyle) const {
    // 1. The matched declarations, by pointer: nothing is copied from the rules.
    struct MatchedDecl {
        const std::string* property;
        const std::string* value;
        bool important;
        uint32_t specificity;
        size_t order;
        bool isInline;  // inline style has highest author specificity
        int layerOrder;  // -1 = unlayered, >=0 = layer index
        Origin origin;
    };
    std::vector<MatchedDecl> matched;
    {
        size_t n = 0;
        for (uint32_t ruleIdx : rules) n += rules_[ruleIdx].declarations.size();
        matched.reserve(n + 8);
    }

    // 0. SVG presentation attributes (fill="red", stroke-width="2", ...) are the
    //    lowest-priority style source: they beat inheritance (they enter the
    //    cascade as a real declaration) but lose to any author rule or inline
    //    style. Seed them at specificity 0 and push them FIRST so stable_sort
    //    keeps them earliest among equal-specificity declarations (a universal
    //    author rule still wins). Attribute names match their CSS property names
    //    1:1. presDecls must outlive the apply pass — MatchedDecl holds pointers.
    std::vector<Declaration> presDecls;
    {
        std::vector<std::pair<std::string_view, std::string_view>> attrs;
        collectPresentationAttrs(elem, attrs);
        presDecls.reserve(attrs.size());
        for (auto& [name, v] : attrs) {
            std::string value(v);
            // SVG lengths are unitless user units (= px). font-size is resolved
            // as a CSS <length>, where a bare number is invalid-at-computed-
            // value-time and would reset to `medium`; append px so e.g.
            // font-size="34" computes to 34px like Chromium.
            if (name == "font-size") {
                const char* b = value.c_str();
                char* e = nullptr;
                std::strtod(b, &e);
                if (e != b && *e == '\0') value += "px";
            }
            presDecls.push_back({std::string(name), std::move(value), false});
        }
        for (auto& decl : presDecls) {
            matched.push_back({
                &decl.property, &decl.value, /*important=*/false,
                /*specificity=*/0, /*order=*/0, /*isInline=*/false,
                /*layerOrder=*/-1, Origin::Author
            });
        }
    }

    // 1a. The matched rules' declarations, in the order matchRules() gave,
    //     which is the last thing they are told apart by.
    size_t position = 0;
    for (uint32_t ruleIdx : rules) {
        const auto& rule = rules_[ruleIdx];
        ++position;
        for (auto& decl : rule.declarations) {
            if (decl.problem == DeclarationProblem::BadValue) continue;
            matched.push_back({
                &decl.property, &decl.value, decl.important,
                rule.selector.specificity, position, false,
                rule.layerOrder < 0 ? -1 : layerRanks_[static_cast<size_t>(rule.layerOrder)],
                rule.origin
            });
        }
    }

    // 2. Parse and add inline style declarations (highest author specificity)
    //    Keep inlineDecls alive since MatchedDecl holds pointers into it.
    std::vector<Declaration> inlineDecls;
    if (!inlineStyle.empty()) {
        inlineDecls = parseInlineStyle(inlineStyle);
        for (auto& decl : inlineDecls) {
            if (decl.problem == DeclarationProblem::BadValue) continue;
            matched.push_back({
                &decl.property, &decl.value, decl.important,
                0xFFFFFFFF, // inline style beats all selector specificities
                SIZE_MAX,   // and all source orders
                true,
                -1,         // inline styles are unlayered
                Origin::Author
            });
        }
    }

    // 3. Sort by cascade precedence:
    //    - !important declarations beat normal declarations
    //    - Layer ordering (between importance and specificity):
    //      Normal:    unlayered(-1) wins over layered; among layered, later layers win
    //      Important: layered wins over unlayered; among layered, earlier layers win (reversed)
    //    - Among same importance+layer: inline > higher specificity > later source order
    std::stable_sort(matched.begin(), matched.end(),
        [](const MatchedDecl& a, const MatchedDecl& b) { return cascadesBefore(a, b); });

    // 4. Apply declarations in sorted order (last wins per property)
    //    Expand shorthands into longhands before applying.
    ComputedStyle style;
    // The custom properties this element inherits are the set its parent hands
    // down, by pointer (see ComputedStyle). Wired before any declaration is
    // applied because shorthand substitution in 4b already resolves var().
    if (parentStyle) style.inheritedVars = parentStyle->varsForChildren();
    style.registered = registeredVars();
    // 4a. Custom properties first — they never expand, and shorthand
    //     substitution in 4b needs their final values.
    std::vector<CustomDeclaration> customs;
    for (auto& m : matched)
        if (isCustomProperty(*m.property))
            customs.push_back({m.property, m.value, m.origin == Origin::Author, m.layerOrder, m.isInline, m.order});
    computeCustomProperties(style, customs, parentStyle, &elem, this);
    // 4b. Normal declarations. A var() inside a shorthand must be substituted
    //     BEFORE expansion (CSS Variables: the declaration holds a pending-
    //     substitution value; the shorthand splits into longhands only after
    //     substitution) — expanding "border: var(--bw, 6px) solid" raw would
    //     mis-tokenize and drop the width.
    //     What each property was given in turn is kept only for `revert` and its
    //     kin, so only when some matched value says so; a longhand is written
    //     straight from the declaration rather than round-tripped through the
    //     expander's vector.
    //     substitutedProps holds views of the map's own keys — node-stable in an
    //     unordered_map — so noting a substitution allocates nothing.
    const bool anyRevert = std::any_of(matched.begin(), matched.end(),
                                       [](const MatchedDecl& m) { return m.value->find("revert") != std::string::npos; });
    struct Given { std::string value; bool substituted; const MatchedDecl* by; };
    std::unordered_map<std::string, std::vector<Given>> given;
    // The last value given to `prop` that `kind` rolls back to, or null.
    auto rolledBack = [&](const std::string& prop, const std::string& kind, const MatchedDecl& m) -> const Given* {
        const auto it = given.find(prop);
        if (it == given.end()) return nullptr;
        for (auto g = it->second.rbegin(); g != it->second.rend(); ++g) {
            const MatchedDecl& by = *g->by;
            const bool otherRule = by.order != m.order || by.isInline != m.isInline;
            const bool past = kind == "revert"         ? m.origin == Origin::Author && by.origin != Origin::Author
                              : kind == "revert-layer" ? by.origin != m.origin || by.layerOrder != m.layerOrder || by.isInline != m.isInline
                                                       : otherRule;
            if (past) return &*g;
        }
        return nullptr;
    };
    std::vector<std::string_view> substitutedProps;
    auto noteSubstituted = [&](const std::string& key, bool was) {
        auto it = std::find(substitutedProps.begin(), substitutedProps.end(),
                            std::string_view(key));
        if (was) { if (it == substitutedProps.end()) substitutedProps.push_back(key); }
        else if (it != substitutedProps.end()) substitutedProps.erase(it);
    };
    auto put = [&](const std::string& prop, const std::string& declared, bool was,
                   const MatchedDecl& m) {
        std::string value = declared;
        if (anyRevert) {
            if (value == "revert" || value == "revert-layer" || value == "revert-rule") {
                const Given* back = rolledBack(prop, value, m);
                was = back && back->substituted;
                value = back ? back->value : "unset";
            }
            given[prop].push_back({value, was, &m});
        }
        const auto it = style.insert_or_assign(prop, std::move(value)).first;
        noteSubstituted(it->first, was);
    };
    std::optional<FlowSides> flow;
    for (auto& m : matched) {
        if (isCustomProperty(*m.property)) continue;
        const std::string* valPtr = m.value;
        std::string substituted;
        bool wasSubstituted = false;
        if (hasValueFunctions(*valPtr)) {
            bool invalid = false;
            substituted = resolveValueFunctions(*valPtr, {style, parentStyle, &elem, this, *m.property}, invalid);
            // Invalid at computed-value time: the declaration acts as `unset`
            // (step 5 resolves it), not as the empty string it substituted to.
            if (!invalid && isTextProperty(*m.property)) {
                if (auto canonical = textValue(*m.property, substituted)) substituted = std::move(*canonical);
                else invalid = true;
            } else if (!invalid) {
                invalid = checkDeclaration(*m.property, substituted) == DeclarationProblem::BadValue;
            }
            if (invalid) substituted = "unset";
            valPtr = &substituted;
            wasSubstituted = !invalid;
        }
        if (!isShorthandProperty(*m.property)) {
            put(*m.property, *valPtr, wasSubstituted, m);
            continue;
        }
        // What `all` takes back is as if never declared, and is not kept: what
        // reads a style takes a property that is not there for its initial value.
        if (*m.property == "all") {
            for (auto& e : expandShorthand(*m.property, *valPtr)) {
                put(e.property, e.value, false, m);
                const auto it = style.find(e.property);
                if (it->second != "unset" && (it->second != "initial" || isInherited(e.property))) continue;
                noteSubstituted(it->first, false);
                style.erase(it);
            }
            continue;
        }
        // A flow-relative one lands on its side of the page here, so that it and
        // the physical one win by their order.
        if (!flow) flow = matchedFlow(matched, parentStyle, [&](const std::string& prop, const std::string& value) {
            bool invalid = false;
            std::string out = resolveValueFunctions(value, {style, parentStyle, &elem, this, prop}, invalid);
            return invalid ? std::string("unset") : out;
        });
        for (auto& e : expandDeclaration(*m.property, *valPtr, *flow))
            put(e.property, e.value, wasSubstituted, m);
    }

    // 5. Resolve inherit/initial/unset keywords
    auto parentValueOf = [&](const std::string& prop, std::string& outVal) -> bool {
        if (!parentStyle) return false;
        auto it = parentStyle->find(prop);
        if (it != parentStyle->end()) {
            outVal = it->second;
            return true;
        }
        return false;
    };
    std::vector<std::string_view> fromParent;  // zoomed as the parent is (css/zoom.h)
    for (auto& [prop, val] : style) {
        if (isCustomProperty(prop)) continue;
        if (val == "inherit") {
            // Force inheritance regardless of whether property normally inherits
            if (!parentValueOf(prop, val)) val = initialValue(prop);
            else fromParent.push_back(prop);
        } else if (val == "initial") {
            val = initialValue(prop);
        } else if (val == "unset") {
            // unset: if inherited property -> inherit, else -> initial
            if (isInherited(prop) && parentValueOf(prop, val)) {
                fromParent.push_back(prop);
            } else {
                val = initialValue(prop);
            }
        }
    }

    // 6. Custom properties (--*) are NOT copied down from the parent. The
    //    element sees them through `inheritedVars`, wired above; only its own
    //    declarations live in the map.

    // 7. Resolve var() references in all property values. A value substituted
    //    from a custom property that is invalid for its property is
    //    "invalid at computed-value time" (IACVT, CSS Variables §3.2): the
    //    property computes to its inherited value (if inherited) or initial
    //    value (otherwise). The common trigger is a length property receiving
    //    a unitless non-zero number (e.g. --x:20 → width:var(--x)); "20" is not
    //    a valid <length>, so width falls back to its initial value (auto).
    for (auto& [prop, val] : style) {
        if (isCustomProperty(prop)) continue;
        if (hasValueFunctions(val)) {
            bool invalid = false;
            std::string out = resolveValueFunctions(val, {style, parentStyle, &elem, this, prop}, invalid);
            val = std::move(out);
            if (invalid) { val = unsetValue(prop, parentStyle); continue; }
        }
        // Values substituted during shorthand application (4b) already lost
        // their var() marker but still need IACVT validation below.
        else if (std::find(substitutedProps.begin(), substitutedProps.end(),
                           std::string_view(prop)) == substitutedProps.end()) continue;

        // Is the substituted value a bare non-zero number (no unit / percent)?
        // Only length-valued properties treat that as invalid — properties that
        // legitimately take unitless numbers (line-height, z-index, opacity,
        // flex-grow, order, …) must be left alone.
        static const std::unordered_set<std::string> kLengthProps = {
            "width", "height", "min-width", "min-height", "max-width", "max-height",
            "top", "right", "bottom", "left",
            "margin-top", "margin-right", "margin-bottom", "margin-left",
            "padding-top", "padding-right", "padding-bottom", "padding-left",
            "border-top-width", "border-right-width", "border-bottom-width",
            "border-left-width", "font-size", "text-indent",
            "letter-spacing", "word-spacing", "flex-basis",
            "column-width", "column-gap", "row-gap", "gap",
        };
        if (kLengthProps.count(prop) == 0) continue;
        const char* b = val.c_str();
        char* e = nullptr;
        double n = std::strtod(b, &e);
        // Fully consumed (no trailing unit) and non-zero → invalid <length>.
        if (e != b && *e == '\0' && n != 0.0) {
            val = initialValue(prop); // IACVT → initial (width/height → auto, etc.)
        }
    }

    // 7b. `zoom` scales the element's own lengths, and below what it inherits.
    const double zoom = zoomDeclared(style, parentStyle, fromParent);

    // Whether this element itself carries a font-size declaration (as opposed
    // to inheriting one in step 8) — the monospace default-size quirk below
    // needs the distinction.
    const bool fontSizeSpecifiedHere = style.find("font-size") != style.end();

    // 8. Inherit inherited properties from parent.
    //    Only iterate the small set of inherited property names (~25) rather
    //    than all ~317 known properties.  Look each one up in the parent and,
    //    if present and not already set on this element, copy it over.
    static const auto& inheritedProps = [] {
        static std::vector<std::string> names;
        for (auto& p : knownProperties()) {
            if (p.inherited) names.push_back(p.name);
        }
        return names;
    }();

    if (parentStyle) {
        for (auto& name : inheritedProps) {
            if (style.find(name) == style.end()) {
                auto it = parentStyle->find(name);
                if (it != parentStyle->end()) {
                    style[name] = zoom == 1 ? it->second : scaleLengths(it->second, zoom);
                }
            }
        }
    }

    computeText(style, parentStyle);

    // 8b. Monospace default-size quirk (Blink behavior): the font-size
    //     keyword `medium` — also font-size's initial value — resolves
    //     against the font family's default size: 16px normally, 13px when
    //     the computed family's FIRST entry is the generic `monospace`.
    //     The KEYWORD inherits, not the px value (in Chromium a sans-serif
    //     child of a <pre> is back at 16px), so the active keyword is
    //     tracked in an internal, manually-inherited key and materialized
    //     as a px font-size per element.
    bool fontSizeFresh = fontSizeSpecifiedHere;   // set here, not inherited (user_style.h)
    {
        static constexpr const char* kFsKeyword = "-hl-font-size-keyword";
        std::string keyword;
        if (fontSizeSpecifiedHere) {
            auto it = style.find("font-size");
            if (it != style.end() && it->second == "medium")
                keyword = it->second;
        } else if (parentStyle) {
            auto pk = parentStyle->find(kFsKeyword);
            if (pk != parentStyle->end())
                keyword = pk->second;
        } else {
            keyword = "medium"; // initial value of font-size
        }
        if (!keyword.empty()) {
            style[kFsKeyword] = keyword;
            // First family of the computed list, trimmed of space/quotes,
            // lowercased. The quirk keys off the generic keyword alone:
            // `Menlo, monospace` does NOT trigger it (matches Blink).
            std::string fam;
            auto ff = style.find("font-family");
            if (ff != style.end()) {
                fam = ff->second.substr(0, ff->second.find(','));
                size_t b = fam.find_first_not_of(" \t\"'");
                size_t e = fam.find_last_not_of(" \t\"'");
                fam = (b == std::string::npos) ? std::string()
                                               : fam.substr(b, e - b + 1);
                for (char& c : fam)
                    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            }
            style["font-size"] = cssNumber((fam == "monospace" ? 13 : 16) * totalZoom(&style)) + "px";
            fontSizeFresh = true;
        }
    }

    // 8c. Percentage line-height computes to an absolute length at
    //     computed-value time (CSS2 §10.8.1): the percentage resolves against
    //     the element's own font-size and the RESOLVED value inherits (a
    //     child with a different font-size keeps the parent's px, unlike a
    //     unitless number). Only convertible when the computed font-size is
    //     already in px — otherwise layout's resolver handles it.
    {
        auto lh = style.find("line-height");
        if (lh != style.end() && !lh->second.empty() &&
            lh->second.back() == '%') {
            auto fs = style.find("font-size");
            if (fs != style.end() && fs->second.size() > 2 &&
                fs->second.compare(fs->second.size() - 2, 2, "px") == 0) {
                char* endp = nullptr;
                double pct = std::strtod(lh->second.c_str(), &endp);
                if (endp && *endp == '%') {
                    double fpx = std::strtod(fs->second.c_str(), nullptr);
                    double px = pct / 100.0 * fpx;
                    char buf[32];
                    std::snprintf(buf, sizeof(buf), "%g", px);
                    lh->second = std::string(buf) + "px";
                }
            }
        }
    }

    // 8d. A percentage opacity computes to the number (CSS Color 4 §3.3).
    if (const auto op = style.find("opacity"); op != style.end() && op->second.ends_with('%')) {
        char* endp = nullptr;
        const double pct = std::strtod(op->second.c_str(), &endp);
        if (endp && *endp == '%') op->second = cssNumber(pct / 100.0);
    }

    // 9. Blockification (CSS Display §2.7). Inline-level display values compute
    //    to their block-level equivalents (inline → block, inline-flex → flex,
    //    ...) whenever the box is required to be block-level. display:none and
    //    display:contents are never transformed. This happens at computed-value
    //    time, so getComputedStyle reports the blockified value (matches
    //    Chromium), and layout routes the box through block/flex/grid/table
    //    layout — which is what lets e.g. a percentage height on a <span> flex
    //    item resolve instead of being ignored by inline layout.
    //
    //    Four triggers, per spec:
    //      a. flex / grid items,
    //      b. absolutely positioned boxes (position: absolute | fixed),
    //      c. floats (float: left | right | inline-start | inline-end).
    //    The root element is the fourth trigger in the spec; it is left to the
    //    UA stylesheet (`html { display: block }`) because this function cannot
    //    identify the root - a null parentStyle also means "resolve this
    //    element standalone", which is how callers style detached subtrees.
    //    (b) and (c) matter as much as (a): an out-of-flow <span> that stays
    //    `display: inline` gets laid out by the inline path, where width/height
    //    do not apply — it collapses to a zero-size box instead of honouring
    //    its inset/size properties.
    blockify(style, parentStyle);
    // An element of MathML has no contents to stand for it (MathML Core §4.1).
    if (auto d = style.find("display"); d != style.end() && d->second == "contents" && isMathElement(elem.tagName()))
        d->second = "none";
    if (elem.tagName() == "input" || elem.tagName() == "INPUT") keepNativeMark(style, elem);

    // 9c. The viewer's adjustments over the page's style (user_style.h):
    //     text size and spacing, their font, forced colours.
    if (userStyle_.active()) applyUserStyle(style, parentStyle, fontSizeFresh, elem.tagName(), userStyle_);

    // 10. Non-inherited defaults are NOT stored in the map.  Layout's styleVal()
    //    falls back to initialValueRef() for missing keys, so the map only
    //    contains properties that were explicitly set or inherited — typically
    //    ~10-30 entries instead of ~317.

    // 11. HTML table structure attributes: colspan/rowspan on cells and span
    //     on <col>/<colgroup> are structural inputs to table layout rather
    //     than CSS properties. Surface them as computed-style keys so table
    //     layout still sees spans when the consumer's LayoutNode doesn't
    //     bridge HTML attributes (layout prefers LayoutNode::attribute() and
    //     falls back to these keys). Values are normalized positive integers;
    //     they are non-inherited by construction (only set from the element's
    //     own attributes).
    {
        auto tagIs = [&](std::string_view want) {
            std::string_view tag = elem.tagName();
            if (tag.size() != want.size()) return false;
            for (size_t i = 0; i < tag.size(); i++) {
                if (std::tolower(static_cast<unsigned char>(tag[i])) != want[i])
                    return false;
            }
            return true;
        };
        auto surfaceSpan = [&](const char* attr) {
            if (style.find(attr) != style.end()) return;
            std::string_view v = elem.getAttribute(attr);
            if (v.empty()) return;
            int n = std::atoi(std::string(v).c_str());
            if (n >= 1) style[attr] = std::to_string(n);
        };
        if (tagIs("td") || tagIs("th")) {
            surfaceSpan("colspan");
            surfaceSpan("rowspan");
        } else if (tagIs("col") || tagIs("colgroup")) {
            surfaceSpan("span");
        }
    }

    return style;
}

ComputedStyle Cascade::resolvePseudo(const ElementRef& elem,
                                      const std::string& pseudoName,
                                      const ComputedStyle& elemStyle,
                                      const PseudoBox* box) const {
    // Collect rules whose selector targets ::pseudoName on this element.
    // Pointers into the rules: nothing here is copied per element.
    struct MatchedDecl {
        const std::string* property;
        const std::string* value;
        bool important;
        uint32_t specificity;
        size_t order;
        int layerOrder;  // layer rank, -1 = unlayered
        Origin origin;
    };

    // Only rules whose subject targets ::pseudoName can contribute. They were
    // bucketed at insertion time, so a page with no ::before rule pays nothing
    // here — the alternative, rescanning every rule in the sheet for every
    // element on every restyle, is what made a hover over a long list crawl.
    //
    // ::view-transition-group() and its kin come with what the page calls
    // them: "view-transition-old(name class class)", ":only-child" after it
    // when it stands alone in its image pair.
    const size_t named = pseudoName.find('(');
    auto bucket = pseudoRules_.find(named == std::string::npos ? pseudoName : pseudoName.substr(0, named));
    const bool boxed = box && !box->defaults.empty();
    if (bucket == pseudoRules_.end() && !boxed) return {};
    static const std::vector<size_t> kNoRules;
    const std::vector<size_t>& candidates = bucket == pseudoRules_.end() ? kNoRules : bucket->second;
    const TransitionPart part = named == std::string::npos ? TransitionPart{} : transitionPart(pseudoName, named);

    int distance = INT_MAX;  // to the scoping root of the rule last asked about
    auto applies = [&](const ScopedRule& rule) {
        if (rule.startingStyle && !(box && box->startingStyle)) return false;
        const auto& simples = rule.selector.chain.entries[0].compound.simples;
        const auto pseudo = std::find_if(simples.begin(), simples.end(), isViewTransitionPart);
        if (pseudo != simples.end() && !selectsPart(pseudo, simples.end(), part)) return false;
        const auto scroll = std::find_if(simples.begin(), simples.end(), isScrollPart);
        if (scroll != simples.end() &&
            !selectsScrollPart(simples, scroll, std::string_view(pseudoName).substr(0, named), part.name, elemStyle,
                               box ? box->element : nullptr))
            return false;
        distance = INT_MAX;
        if (rule.isPartSelector || rule.isSlottedSelector) {
            if (!(rule.isPartSelector ? matchesPart(rule, elem, true) : matchesSlotted(rule, elem, true))) return false;
        } else {
            if (!appliesInTree(rule, elem) || (rule.isHostSelector && !rule.scope)) return false;
            const ShadowScopeGuard guard(rule.scope);
            // The selector with the pseudo-element already stripped from its
            // subject (classifyLastRule); an empty subject matches everything.
            if (rule.limits ? !matchesInScope(*rule.limits, rule.pseudoSelector, elem, distance)
                            : !rule.pseudoSelector.matches(elem)) return false;
        }
        // A pseudo-element's query container is the nearest container among
        // its originating element and that element's ancestors.
        return containerQueriesHold(elem, rule.containerQueries, /*fromSelf=*/true, &elemStyle);
    };

    // ::before and ::after generate a box only if some rule gives them
    // `content`. Ask that first, of the few rules that set it: a reset sheet's
    // `*, *::before, *::after { box-sizing: border-box }` matches every element
    // in the document twice, and without this gate every one of them computed
    // a full pseudo style — several hundred properties — for a box that does
    // not exist. This is where half of a large document's restyle went. The
    // other pseudo-elements (::placeholder, ::selection, ::marker, …) style a
    // box that exists regardless, so they are not gated.
    if (pseudoName == "before" || pseudoName == "after") {
        bool generatesBox = false;
        for (size_t ruleIdx : candidates) {
            const auto& rule = rules_[ruleIdx];
            if (!rule.declaresContent) continue;
            if (applies(rule)) { generatesBox = true; break; }
        }
        if (!generatesBox) return {};
    }

    std::vector<uint32_t> applying;
    std::vector<int> distances;
    for (size_t ruleIdx : candidates) {
        if (!applies(rules_[ruleIdx])) continue;
        applying.push_back(static_cast<uint32_t>(ruleIdx));
        distances.push_back(distance);
    }
    if (usesScopes_) orderByScope(applying, distances);
    std::vector<MatchedDecl> matched;
    size_t position = 0;
    for (uint32_t ruleIdx : applying) {
        const auto& rule = rules_[ruleIdx];
        ++position;
        for (auto& decl : rule.declarations) {
            if (decl.problem == DeclarationProblem::BadValue) continue;
            matched.push_back({
                &decl.property, &decl.value, decl.important,
                rule.selector.specificity, position,
                rule.layerOrder < 0 ? -1 : layerRanks_[static_cast<size_t>(rule.layerOrder)],
                rule.origin
            });
        }
    }

    if (matched.empty() && !boxed) return {};

    // Sort by cascade precedence: the same origin / layer / specificity /
    // order rules as an element's own declarations.
    std::stable_sort(matched.begin(), matched.end(),
        [](const MatchedDecl& a, const MatchedDecl& b) { return cascadesBefore(a, b); });

    // Apply declarations. The pseudo inherits the originating element's custom
    // properties the way a child would: by sharing its set.
    // Custom properties first, then the rest with var() substituted before a
    // shorthand expands, as for an element (resolve() steps 4a/4b): a
    // `background: var(--rim)` on a ::after otherwise reached paint unparsed.
    ComputedStyle style;
    style.inheritedVars = elemStyle.varsForChildren();
    style.registered = registeredVars();
    std::vector<CustomDeclaration> customs;
    for (auto& m : matched)
        if (isCustomProperty(*m.property))
            customs.push_back({m.property, m.value, m.origin == Origin::Author, m.layerOrder, false, m.order});
    computeCustomProperties(style, customs, &elemStyle, &elem, this);
    std::vector<std::string_view> fromElement;  // zoomed as the element is
    const FlowSides flow = matchedFlow(matched, &elemStyle, [&](const std::string& prop, const std::string& value) {
        bool invalid = false;
        std::string out = resolveValueFunctions(value, {style, &elemStyle, &elem, this, prop}, invalid);
        return invalid ? std::string("unset") : out;
    });
    for (auto& m : matched) {
        if (isCustomProperty(*m.property)) continue;
        if (!hasValueFunctions(*m.value)) {
            for (auto& e : expandDeclaration(*m.property, *m.value, flow)) {
                const bool taken = e.value == "inherit" || (e.value == "unset" && isInherited(e.property));
                const auto at = style.insert_or_assign(e.property, pseudoValue(e.property, e.value, elemStyle)).first;
                std::erase(fromElement, std::string_view(at->first));
                if (taken) fromElement.push_back(at->first);
            }
            continue;
        }
        bool invalid = false;
        std::string substituted = resolveValueFunctions(*m.value, {style, &elemStyle, &elem, this, *m.property}, invalid);
        if (!invalid && isTextProperty(*m.property)) {
            if (auto canonical = textValue(*m.property, substituted)) substituted = std::move(*canonical);
            else invalid = true;
        }
        if (invalid) {
            // Invalid at computed-value time: `unset`, against the originating element.
            for (auto& e : expandDeclaration(*m.property, "unset", flow))
                style[e.property] = unsetValue(e.property, &elemStyle);
            continue;
        }
        for (auto& e : expandDeclaration(*m.property, substituted, flow)) style[e.property] = e.value;
    }
    if (boxed)
        for (const auto& [prop, value] : box->defaults) style.try_emplace(prop, value);

    const double zoom = zoomDeclared(style, &elemStyle, fromElement);

    // Inherit from the originating element's style for inherited properties
    for (auto& prop : knownProperties()) {
        if (style.find(prop.name) == style.end()) {
            if (prop.inherited) {
                auto it = elemStyle.find(prop.name);
                if (it != elemStyle.end()) {
                    style[prop.name] = zoom == 1 ? it->second : scaleLengths(it->second, zoom);
                } else {
                    style[prop.name] = prop.initialValue;
                }
            } else {
                style[prop.name] = prop.initialValue;
            }
        }
    }

    computeText(style, &elemStyle);

    // The viewer's adjustments (user_style.h), as for an element.
    if (userStyle_.active()) {
        const bool sized = std::any_of(matched.begin(), matched.end(),
                                       [](const MatchedDecl& m) { return *m.property == "font-size" || *m.property == "font"; });
        applyUserStyle(style, &elemStyle, sized, elem.tagName(), userStyle_);
    }

    // A positioned ::after (a divider rule, a badge dot) or one inside a flex
    // or grid element is block-level, so its width and height apply.
    blockify(style, &elemStyle);

    return style;
}

} // namespace htmlayout::css
