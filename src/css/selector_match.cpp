#include "css/at_rules.h"
#include "css/selector.h"
#include <algorithm>
#include <cctype>
#include <iterator>

namespace htmlayout::css {

namespace {

std::string toLowerMatch(std::string_view s) {
    std::string r(s);
    for (auto& c : r) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return r;
}

// Scans the class attribute in place. This runs for every class simple of
// every candidate rule, for every ancestor a descendant combinator walks —
// splitting the attribute into a vector of strings per call was most of the
// cost of matching.
bool hasClass(const ElementRef& elem, const std::string& cls) {
    if (cls.empty()) return false;
    std::string_view classes = elem.className();
    size_t pos = 0;
    while (pos < classes.size()) {
        size_t start = classes.find_first_not_of(" \t\n\r\f", pos);
        if (start == std::string_view::npos) return false;
        size_t end = classes.find_first_of(" \t\n\r\f", start);
        if (end == std::string_view::npos) end = classes.size();
        if (end - start == cls.size() &&
            classes.compare(start, cls.size(), cls) == 0)
            return true;
        pos = end;
    }
    return false;
}

// ASCII case-insensitive equality against an already-lowercase name, without
// building a lowercased copy of the tag per comparison.
bool equalsLowered(std::string_view tag, const std::string& lowered) {
    if (tag.size() != lowered.size()) return false;
    for (size_t i = 0; i < tag.size(); i++) {
        if (static_cast<char>(std::tolower(static_cast<unsigned char>(tag[i]))) != lowered[i])
            return false;
    }
    return true;
}

// The `lang` nearest the element, in lower case.
std::string languageOf(const ElementRef& elem) {
    for (const ElementRef* e = &elem; e; e = e->parent()) {
        for (const char* attr : {"lang", "xml:lang"})
            if (e->hasAttribute(attr)) return toLowerMatch(e->getAttribute(attr));
    }
    return {};
}

// RFC 4647 §3.3.2 extended filtering, both in lower case: the first subtags
// agree, and each later one of the range is found further along the tag.
bool isInLanguageRange(const std::string& tag, const std::string& range) {
    if (range.empty() || tag.empty()) return range.empty() && tag.empty();
    const auto subtags = [](const std::string& s) {
        std::vector<std::string_view> out;
        for (size_t at = 0;;) {
            const size_t end = std::min(s.find('-', at), s.size());
            out.push_back(std::string_view(s).substr(at, end - at));
            if (end == s.size()) return out;
            at = end + 1;
        }
    };
    const auto have = subtags(tag), want = subtags(range);
    // (One longer than eight letters makes it no language tag.)
    for (const std::string_view s : have)
        if (s.size() > 8) return false;
    if (want[0] != "*" && want[0] != have[0]) return false;
    size_t h = 1;
    for (size_t w = 1; w < want.size(); ++w) {
        if (want[w] == "*") continue;
        while (h < have.size() && have[h] != want[w]) {
            if (have[h].size() == 1) return false;  // what follows is an extension's
            ++h;
        }
        if (h++ >= have.size()) return false;
    }
    return true;
}

bool matchNth(int a, int b, int index) {
    if (a == 0) return index == b;
    const int64_t n = static_cast<int64_t>(index) - static_cast<int64_t>(b);
    const int64_t step = static_cast<int64_t>(a);
    if (step < 0) return n <= 0 && (n % step == 0);
    return n >= 0 && (n % step == 0);
}

thread_local const void* t_shadowScope = nullptr;

// Whether it is the host of the shadow tree matching is of (ShadowScopeGuard).
bool isFeaturelessHost(const ElementRef& e) { return t_shadowScope && e.shadowRoot() == t_shadowScope; }

// Its parent, for a combinator: none above such a host.
const ElementRef* parentInScope(const ElementRef& e) { return isFeaturelessHost(e) ? nullptr : e.parent(); }

enum class HostMatch { No, Yes, Never };

bool matchHas(const SimpleSelector& ss, const ElementRef& scope);
HostMatch matchFeatureless(const CompoundSelector& compound, const ElementRef& host);

// The host against one simple selector. What asks for a feature of it can
// `Never` match, and neither can its negation.
HostMatch matchFeatureless(const SimpleSelector& s, const ElementRef& host) {
    if (s.type != SimpleSelectorType::PseudoClass) return HostMatch::Never;
    if (s.value == "host" || s.value == "host-context" || s.value == "scope") return matchSimple(s, host) ? HostMatch::Yes : HostMatch::No;
    if (s.value == "has") return matchHas(s, host) ? HostMatch::Yes : HostMatch::No;
    if (s.value != "is" && s.value != "where" && s.value != "not") return HostMatch::Never;
    bool yes = false, no = false, never = !s.chainListArg.empty();
    for (const CompoundSelector& c : s.selectorListArg) {
        const HostMatch m = matchFeatureless(c, host);
        yes = yes || m == HostMatch::Yes;
        no = no || m == HostMatch::No;
        never = never || m == HostMatch::Never;
    }
    if (s.value == "not") return never ? HostMatch::Never : yes ? HostMatch::No : HostMatch::Yes;
    return yes ? HostMatch::Yes : no ? HostMatch::No : HostMatch::Never;
}

HostMatch matchFeatureless(const CompoundSelector& compound, const ElementRef& host) {
    HostMatch result = HostMatch::Yes;
    bool onlyHas = true;
    for (const SimpleSelector& s : compound.simples) {
        const HostMatch m = matchFeatureless(s, host);
        if (m == HostMatch::Never) return m;
        if (m == HostMatch::No) result = m;
        onlyHas = onlyHas && s.value == "has";
    }
    return onlyHas ? HostMatch::Never : result;  // (:has() counts only beside :host)
}

bool isDescendantOf(const ElementRef* e, const ElementRef* scope) {
    for (ElementRef* p = e->parent(); p; p = p->parent())
        if (p == scope) return true;
    return false;
}

template <typename F>
bool anyDescendant(const ElementRef& root, F&& f) {
    std::vector<const ElementRef*> stack;
    for (ElementRef* c : isFeaturelessHost(root) ? root.shadowChildren() : root.children()) {
        if (c) stack.push_back(c);
    }
    while (!stack.empty()) {
        const ElementRef* cur = stack.back();
        stack.pop_back();
        if (f(*cur)) return true;
        for (ElementRef* c : cur->children()) {
            if (c) stack.push_back(c);
        }
    }
    return false;
}

bool matchChainTop(const SelectorChain& chain, const ElementRef& elem,
                   const ElementRef** topOut) {
    if (chain.entries.empty()) return false;

    // entries[0] is the subject
    if (!matchCompound(chain.entries[0].compound, elem)) return false;

    // Now match the rest (entries[1..n]) walking the tree, right to left.
    // Descendant (' ') and GeneralSibling ('~') try each earlier ancestor or
    // sibling when the rest of the chain fails there (`.a > .b .c` on
    // `.a > .x > .b > .b > .c` needs the outer .b). Plain backtracking is
    // exponential (`.none div div ... div` against deep nesting), so a failure
    // says how far back the retry has to go, the way browsers bound it
    // (Servo's SelectorMatchingResult): a chain that ran out of ancestors fails
    // everywhere; one that failed below a `>` or `+` retries at the nearest
    // ' ' or '~' only. Each (entry, element) pair is then tried at most a
    // bounded number of times.
    enum class Result { Matched, RestartFromClosestLaterSibling, RestartFromClosestDescendant, NotMatchedGlobally };
    auto matchFrom = [&](auto&& self, size_t i, const ElementRef* current) -> Result {
        if (i >= chain.entries.size()) {
            if (topOut) *topOut = current;
            return Result::Matched;
        }
        const auto& entry = chain.entries[i];
        const bool siblingCombinator =
            entry.combinator == Combinator::AdjacentSibling || entry.combinator == Combinator::GeneralSibling;
        const Result notFound = siblingCombinator ? Result::RestartFromClosestDescendant : Result::NotMatchedGlobally;

        // One candidate: the compound must match it, then the rest of the chain.
        // Answers whether the caller should stop and with what.
        auto tryCandidate = [&](const ElementRef* cand, Result& out) -> bool {
            const Result r = matchCompound(entry.compound, *cand) ? self(self, i + 1, cand)
                                                                    : Result::RestartFromClosestLaterSibling;
            if (r == Result::Matched || r == Result::NotMatchedGlobally ||
                entry.combinator == Combinator::AdjacentSibling) {
                out = r;
                return true;
            }
            if (entry.combinator == Combinator::Child) {
                out = Result::RestartFromClosestDescendant;
                return true;
            }
            if (r == Result::RestartFromClosestDescendant && entry.combinator == Combinator::GeneralSibling) {
                out = r;
                return true;
            }
            return false;  // Descendant, or '~' asked to retry at a sibling: next candidate
        };

        Result out = notFound;
        switch (entry.combinator) {
            case Combinator::Child: {
                if (const ElementRef* p = parentInScope(*current)) tryCandidate(p, out);
                return out;
            }
            case Combinator::Descendant: {
                for (const ElementRef* p = parentInScope(*current); p; p = parentInScope(*p)) {
                    if (tryCandidate(p, out)) return out;
                }
                return notFound;
            }
            case Combinator::AdjacentSibling: {
                if (isFeaturelessHost(*current)) return notFound;
                const int idx = current->childIndex();
                auto siblings = current->siblings();
                if (idx <= 0 || idx >= static_cast<int>(siblings.size()) || !siblings[idx - 1]) return notFound;
                tryCandidate(siblings[idx - 1], out);
                return out;
            }
            case Combinator::GeneralSibling: {
                if (isFeaturelessHost(*current)) return notFound;
                const int idx = current->childIndex();
                auto siblings = current->siblings();
                const int start = std::min(idx - 1, static_cast<int>(siblings.size()) - 1);
                for (int j = start; j >= 0; j--) {
                    if (siblings[j] && tryCandidate(siblings[j], out)) return out;
                }
                return notFound;
            }
            default:
                return Result::NotMatchedGlobally;
        }
    };
    return matchFrom(matchFrom, 1, &elem) == Result::Matched;
}

// :has(rel) — does any element match the relative selector with the :has()
// element as scope? The chain matches bottom-up from a candidate subject; the
// topmost matched element must then relate to the scope by the lead combinator.
bool matchHas(const SimpleSelector& ss, const ElementRef& scope) {
    for (const auto& rel : ss.relativeArgs) {
        auto tryMatch = [&](const ElementRef& cand) -> bool {
            const ElementRef* top = nullptr;
            if (!matchChainTop(rel.chain, cand, &top)) return false;
            switch (rel.lead) {
                case Combinator::Child:
                    return top->parent() == &scope;
                case Combinator::None:
                case Combinator::Descendant:
                    return isDescendantOf(top, &scope);
                case Combinator::AdjacentSibling:
                    return top->parent() == scope.parent() && scope.parent() &&
                           top->childIndex() == scope.childIndex() + 1;
                case Combinator::GeneralSibling:
                    return top->parent() == scope.parent() && scope.parent() &&
                           top->childIndex() > scope.childIndex();
            }
            return false;
        };

        bool matched = false;
        if (rel.lead == Combinator::AdjacentSibling ||
            rel.lead == Combinator::GeneralSibling) {
            if (!isFeaturelessHost(scope)) {
                auto sibs = scope.siblings();
                for (int j = scope.childIndex() + 1;
                     j < static_cast<int>(sibs.size()) && !matched; j++) {
                    if (tryMatch(*sibs[j]) || anyDescendant(*sibs[j], tryMatch))
                        matched = true;
                }
            }
        } else {
            matched = anyDescendant(scope, tryMatch);
        }
        if (matched) return true;
    }
    return false;
}

constexpr std::string_view kHtmlNamespace = "http://www.w3.org/1999/xhtml";

// The attributes HTML says are compared without regard to letter case (HTML
// §15.4.1 "case-sensitivity of selectors").
bool isLooselyComparedAttribute(std::string_view name) {
    static constexpr std::string_view kNames[] = {
        "accept", "accept-charset", "align", "alink", "axis", "bgcolor", "charset", "checked", "clear", "codetype",
        "color", "compact", "declare", "defer", "dir", "direction", "disabled", "enctype", "face", "frame",
        "hreflang", "http-equiv", "lang", "language", "link", "media", "method", "multiple", "nohref", "noresize",
        "noshade", "nowrap", "readonly", "rel", "rev", "rules", "scope", "scrolling", "selected", "shape", "target",
        "text", "type", "valign", "valuetype", "vlink"};
    return std::binary_search(std::begin(kNames), std::end(kNames), name);
}

bool attributeValueMatches(AttrMatchOp op, std::string_view val, std::string_view want) {
    switch (op) {
        case AttrMatchOp::Exists: return true;
        case AttrMatchOp::Equals: return val == want;
        case AttrMatchOp::Includes: {
            if (want.empty()) return false;
            constexpr std::string_view kSpaces = " \t\n\r\f";
            for (size_t at = val.find_first_not_of(kSpaces); at != std::string_view::npos;) {
                const size_t end = std::min(val.find_first_of(kSpaces, at), val.size());
                if (val.substr(at, end - at) == want) return true;
                at = val.find_first_not_of(kSpaces, end);
            }
            return false;
        }
        case AttrMatchOp::DashMatch:
            return val.starts_with(want) && (val.size() == want.size() || val[want.size()] == '-');
        case AttrMatchOp::Prefix: return !want.empty() && val.starts_with(want);
        case AttrMatchOp::Suffix: return !want.empty() && val.ends_with(want);
        case AttrMatchOp::Substring: return !want.empty() && val.find(want) != std::string_view::npos;
    }
    return false;
}

bool attributeMatches(const SimpleSelector& ss, const ElementRef& elem) {
    const auto matches = [&](std::string_view name, std::string_view value) {
        if (attributeValueMatches(ss.attrOp, value, ss.attrValue)) return true;
        if (ss.attrCaseSensitive) return false;
        if (!ss.attrCaseInsensitive && !(isLooselyComparedAttribute(name) && elem.inNamespace(kHtmlNamespace))) return false;
        return attributeValueMatches(ss.attrOp, toLowerMatch(value), toLowerMatch(ss.attrValue));
    };
    if (ss.nsTest == NamespaceTest::Uri && !ss.nsUri.empty()) {
        std::string value;
        return elem.attributeInNamespace(ss.nsUri, ss.attrName, value) && matches(ss.attrName, value);
    }
    if (elem.hasAttribute(ss.attrName)) return matches(ss.attrName, elem.getAttribute(ss.attrName));
    // An HTML element's are named in lower case, however the selector is.
    if (const std::string lower = toLowerMatch(ss.attrName);
        lower != ss.attrName && elem.inNamespace(kHtmlNamespace) && elem.hasAttribute(lower))
        return matches(lower, elem.getAttribute(lower));
    if (ss.nsTest != NamespaceTest::Any) return false;
    // `*|name`: one with a prefix will do.
    struct Search {
        const std::string& name;
        std::string_view value{};
        bool found = false;
    } search{ss.attrName};
    elem.forEachAttribute(
        [](void* ctx, std::string_view name, std::string_view value) {
            auto* s = static_cast<Search*>(ctx);
            const size_t colon = name.find(':');
            if (s->found || colon == std::string_view::npos || name.substr(colon + 1) != s->name) return;
            s->found = true;
            s->value = value;
        },
        &search);
    return search.found && matches(ss.attrName, search.value);
}

// Whether it is of the namespace the type selector asks for.
bool inTestedNamespace(const SimpleSelector& ss, const ElementRef& elem) {
    if (ss.nsTest == NamespaceTest::Any) return true;
    return elem.inNamespace(ss.nsTest == NamespaceTest::Uri ? std::string_view(ss.nsUri) : std::string_view{});
}

bool matchesAnyArgument(const SimpleSelector& ss, const ElementRef& elem) {
    for (const auto& compound : ss.selectorListArg)
        if (matchCompound(compound, elem)) return true;
    for (const auto& chain : ss.chainListArg)
        if (matchChain(chain, elem)) return true;
    return false;
}

// :nth-child(An+B of S) and :nth-last-child(): its place among the siblings
// that S matches.
bool matchNthOf(const SimpleSelector& ss, const ElementRef& elem, bool fromEnd) {
    if (!matchesAnyArgument(ss, elem)) return false;
    const auto siblings = elem.siblings();
    const std::vector<ElementRef*> all(siblings.begin(), siblings.end());  // (matching may ask for them again)
    const int at = elem.childIndex();
    int place = 1;
    for (int i = fromEnd ? at + 1 : 0; i < (fromEnd ? static_cast<int>(all.size()) : at); ++i)
        if (i < static_cast<int>(all.size()) && all[static_cast<size_t>(i)] &&
            matchesAnyArgument(ss, *all[static_cast<size_t>(i)]))
            ++place;
    return matchNth(ss.nthA, ss.nthB, place);
}

// The level of a heading (HTML §4.3.11): h1 to h6 and the headingoffset of
// what it is in, 9 at most; 0 for what is none.
int headingLevel(const ElementRef& elem) {
    const std::string_view tag = elem.tagName();
    if (tag.size() != 2 || (tag[0] != 'h' && tag[0] != 'H') || tag[1] < '1' || tag[1] > '6') return 0;
    int level = tag[1] - '0';
    for (const ElementRef* e = &elem; e; e = e->parent()) {
        const std::string_view offset = e->getAttribute("headingoffset");
        if (!offset.empty() && offset[0] >= '0' && offset[0] <= '9') level += std::min(offset[0] - '0', 8);
        if (e->hasAttribute("headingreset")) break;
    }
    return std::min(level, 9);
}

} // namespace

ShadowScopeGuard::ShadowScopeGuard(const void* scope) : before_(t_shadowScope) { t_shadowScope = scope; }
ShadowScopeGuard::~ShadowScopeGuard() { t_shadowScope = before_; }

bool matchSimple(const SimpleSelector& ss, const ElementRef& elem) {
    switch (ss.type) {
        case SimpleSelectorType::Universal:
            return inTestedNamespace(ss, elem);
        case SimpleSelectorType::Tag:
            return equalsLowered(elem.tagName(), ss.value) && inTestedNamespace(ss, elem);
        case SimpleSelectorType::Class:
            return hasClass(elem, ss.value);
        case SimpleSelectorType::Id:
            return elem.id() == ss.value;
        case SimpleSelectorType::Attribute:
            return attributeMatches(ss, elem);
        case SimpleSelectorType::PseudoClass: {
            const std::string& name = ss.value;
            if (name == "first-child") return elem.childIndex() == 0;
            if (name == "last-child") return elem.childIndex() == elem.siblingCount() - 1;
            if (name == "only-child") return elem.siblingCount() == 1;
            if (name == "first-of-type") return elem.childIndexOfType() == 0;
            if (name == "last-of-type") return elem.childIndexOfType() == elem.siblingCountOfType() - 1;
            if (name == "only-of-type") return elem.siblingCountOfType() == 1;
            if (name == "hover") return elem.isHovered();
            if (name == "focus") return elem.isFocused();
            if (name == "active") return elem.isActive();
            if (name == "root") return elem.parent() == nullptr;
            // The scoping root: the one the @scope rule being matched has, the
            // root element in a stylesheet outside any, the context element
            // when a consumer answers querySelector() and friends (ElementRef).
            if (name == "scope") {
                if (const ElementRef* root = matchingScopeRoot()) return &elem == root;
                return elem.isScopingRoot();
            }
            if (name == "empty")
                return elem.children().empty() && !elem.hasTextChildren();
            if (name == "host" || name == "host-context") {
                if (!elem.shadowRoot() || (t_shadowScope && !isFeaturelessHost(elem))) return false;
            }
            if (name == "host") {
                const ShadowScopeGuard outside(nullptr);  // the argument sees all of it
                if (!ss.hostArg.empty()) {
                    for (auto& inner : ss.hostArg) {
                        if (!matchSimple(inner, elem)) return false;
                    }
                }
                return true;
            }
            if (name == "host-context") {
                const ShadowScopeGuard outside(nullptr);
                if (!ss.hostArg.empty()) {
                    bool hostMatches = true;
                    for (auto& inner : ss.hostArg) {
                        if (!matchSimple(inner, elem)) { hostMatches = false; break; }
                    }
                    if (hostMatches) return true;
                    ElementRef* ancestor = elem.parent();
                    while (ancestor) {
                        bool ancestorMatches = true;
                        for (auto& inner : ss.hostArg) {
                            if (!matchSimple(inner, *ancestor)) { ancestorMatches = false; break; }
                        }
                        if (ancestorMatches) return true;
                        ancestor = ancestor->parent();
                    }
                }
                return false;
            }
            if (name == "defined") return elem.isDefined();
            if (name == "any-link" || name == "link") return elem.isLink();
            if (name == "visited") return elem.isVisited();
            if (name == "focus-within") return elem.isFocusWithin();
            if (name == "focus-visible") return elem.isFocusVisible();
            if (name == "checked") return elem.isChecked();
            if (name == "disabled") return elem.isDisabled();
            if (name == "enabled") return elem.isEnabled();
            if (name == "required") return elem.isRequired();
            if (name == "valid") return elem.validity() == 1;
            if (name == "invalid") return elem.validity() == 2;
            if (name == "user-valid") return elem.userTouched() && elem.validity() == 1;
            if (name == "user-invalid") return elem.userTouched() && elem.validity() == 2;
            if (name == "state") return ss.identArgs.size() == 1 && elem.hasCustomState(ss.identArgs[0]);
            if (name == "in-range") return elem.range() == 1;
            if (name == "out-of-range") return elem.range() == 2;
            if (name == "optional") return elem.isOptional();
            if (name == "read-only") return elem.isReadOnly();
            if (name == "read-write") return elem.isReadWrite();
            if (name == "placeholder-shown") return elem.isPlaceholderShown();
            if (name == "indeterminate") return elem.isIndeterminate();
            if (name == "target") return elem.isTarget();
            if (name == "modal") return elem.isModal();
            if (name == "fullscreen") return elem.isFullscreen();
            if (name == "popover-open") return elem.isPopoverOpen();
            if (name == "active-view-transition") return elem.inActiveViewTransition();
            if (name == "active-view-transition-type")
                return std::any_of(ss.identArgs.begin(), ss.identArgs.end(),
                                   [&](const std::string& type) { return elem.hasViewTransitionType(type); });
            if (name == "open") {
                const std::string_view tag = elem.tagName();
                return ((equalsLowered(tag, "details") || equalsLowered(tag, "dialog")) && elem.hasAttribute("open")) ||
                       elem.isPickerOpen();
            }
            if (name == "default") return elem.isDefault();
            if (name == "autofill" || name == "-webkit-autofill") return elem.isAutofilled();
            if (name == "has-slotted") return elem.hasSlotted();
            if (name == "dir")
                return ss.identArgs.size() == 1 && (ss.identArgs[0] == "rtl" || ss.identArgs[0] == "ltr") &&
                       elem.isRightToLeft() == (ss.identArgs[0] == "rtl");
            if (name == "lang") {
                const std::string language = languageOf(elem);
                return std::any_of(ss.identArgs.begin(), ss.identArgs.end(),
                                   [&](const std::string& range) { return isInLanguageRange(language, range); });
            }
            if (name == "not") return !matchesAnyArgument(ss, elem);
            if (name == "is" || name == "where") return matchesAnyArgument(ss, elem);
            if (name == "has") return matchHas(ss, elem);
            if (name == "heading") {
                const int level = headingLevel(elem);
                return level > 0 && (ss.identArgs.empty() || std::find(ss.identArgs.begin(), ss.identArgs.end(),
                                                                       std::to_string(level)) != ss.identArgs.end());
            }
            if ((name == "nth-child" || name == "nth-last-child") && !(ss.selectorListArg.empty() && ss.chainListArg.empty()))
                return matchNthOf(ss, elem, name == "nth-last-child");
            if (name == "nth-child") return matchNth(ss.nthA, ss.nthB, elem.childIndex() + 1);
            if (name == "nth-last-child")
                return matchNth(ss.nthA, ss.nthB, elem.siblingCount() - elem.childIndex());
            if (name == "nth-of-type")
                return matchNth(ss.nthA, ss.nthB, elem.childIndexOfType() + 1);
            if (name == "nth-last-of-type")
                return matchNth(ss.nthA, ss.nthB, elem.siblingCountOfType() - elem.childIndexOfType());
            return elem.isInState(name);
        }
        case SimpleSelectorType::PseudoElement:
            return false;
        default:
            return false;
    }
}

bool matchCompound(const CompoundSelector& compound, const ElementRef& elem) {
    // An empty compound never matches by vacuous truth.
    if (compound.simples.empty()) return false;
    if (isFeaturelessHost(elem)) return matchFeatureless(compound, elem) == HostMatch::Yes;
    for (auto& s : compound.simples) {
        if (!matchSimple(s, elem)) return false;
    }
    return true;
}

bool matchChain(const SelectorChain& chain, const ElementRef& elem) {
    return matchChainTop(chain, elem, nullptr);
}

bool Selector::matches(const ElementRef& elem) const {
    return matchChain(chain, elem);
}

} // namespace htmlayout::css
