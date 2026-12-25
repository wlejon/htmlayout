#pragma once
#include "css/computed_style.h"
#include "css/custom_rules.h"
#include "css/selector.h"
#include "css/properties.h"
#include "css/user_style.h"
#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace htmlayout::css {

// Stylesheet origin for the cascade (CSS Cascade 5 §6.2). The user origin is
// the viewer's own sheet: it applies in every tree like the UA's, a page's
// normal declarations beat its normal ones, and its !important ones beat the
// page's !important ones.
enum class Origin { UserAgent, User, Author };

// A declaration that bears on one property of an element (Cascade::explain).
struct ExplainedDeclaration {
    std::string property, value;  // as it was written
    std::string gives;            // what it says of the property asked of (a shorthand's part)
    enum class From : uint8_t { Rule, Inline, Attribute } from = From::Rule;  // Attribute: SVG's fill="red"
    std::string selector;         // a rule's
    std::string file;             // its sheet's (Stylesheet::file), and the line there; 0: none
    uint32_t line = 0;
    uint32_t specificity = 0;     // ids << 16 | classes << 8 | types
    std::string layer;            // the cascade layer's name
    bool important = false;
    Origin origin = Origin::Author;
    // By what it lost to the first: "importance", "origin", "layer", "inline"
    // (to the style attribute), "specificity", "order", or "invalid", its value
    // being none the property takes. "" is the winner.
    std::string lost;
};

// Callback to resolve @import URLs. Returns the CSS text for the given URL.
// The consumer is responsible for file I/O, URL resolution, etc.
using ImportResolver = std::function<std::string(const std::string& url)>;

// Base-aware @import resolver: `baseUrl` is the importing sheet's
// Stylesheet::baseUrl (empty for a sheet the consumer gave no base). Returns
// the CSS text and sets `importedBaseUrl` to the base the imported sheet's
// own relative URLs resolve against (its nested @imports, its @font-face
// srcs).
using BasedImportResolver = std::function<std::string(
    const std::string& url, const std::string& baseUrl, std::string& importedBaseUrl)>;

// A cascade context resolves which CSS rules apply to which elements.
// It supports scoping for shadow DOM: rules in a shadow scope only match
// elements in that same scope.
class Cascade : public CustomRules {
    // Rule indices, keyed by something an element must have to match them.
    // Heterogeneous (SvHash/SvEq): an element's classes and tag name are
    // string_views into the DOM, and a bucket probe must not allocate a
    // std::string per class per element to ask.
    using RuleBuckets =
        std::unordered_map<std::string, std::vector<size_t>, SvHash, SvEq>;
    using KeySet = std::unordered_set<std::string, SvHash, SvEq>;

public:
    // Set a callback to resolve @import URLs into CSS text.
    // When set, addStylesheet() will automatically resolve and inline imports.
    // Each URL is resolved at most once (cached by URL string).
    void setImportResolver(ImportResolver resolver);
    // Same, resolving each @import against the importing sheet's base (so
    // `@import "b.css"` inside /ui/css/a.css loads /ui/css/b.css). Replaces
    // any resolver set before.
    void setImportResolver(BasedImportResolver resolver);
    // The text it gives for one @import; "" without a resolver.
    std::string readImport(const std::string& url, const std::string& baseUrl, std::string& importedBaseUrl) const {
        return importResolver_ ? importResolver_(url, baseUrl, importedBaseUrl) : std::string();
    }

    // Set a callback that resolves a relative url() of a sheet that has a
    // base (Stylesheet::baseUrl) against it: `url` as written, `baseUrl` the
    // sheet's. addStylesheet() rewrites such url()s in every declaration to
    // the answer, quoted, so a value read later (painting, getComputedStyle)
    // names the file the sheet meant, not one next to the document (CSS
    // Values 4 §4.5.1). Without it, or for a sheet with no base, url()s stay
    // as written.
    using UrlRebaser = std::function<std::string(const std::string& url, const std::string& baseUrl)>;
    void setUrlRebaser(UrlRebaser rebaser) { urlRebaser_ = std::move(rebaser); }

    // The viewer's adjustments over every computed style (user_style.h).
    // Styles resolved before a change keep the old ones: the consumer
    // restyles (and drops any style it cached) when it changes them.
    void setUserStyle(const UserStyle& u) {
        if (u == userStyle_) return;
        userStyle_ = u;
        ++generation_;
    }
    const UserStyle& userStyle() const { return userStyle_; }

    // Add a stylesheet to a given scope.
    // scope = nullptr means document-level (global).
    // scope = shadow_root_ptr means shadow-scoped styles.
    // If a MediaContext is provided, @media blocks are conditionally included.
    // origin distinguishes UA from author styles (used by the `revert` keyword).
    void addStylesheet(const Stylesheet& sheet, void* scope = nullptr,
                       const MediaContext* media = nullptr,
                       Origin origin = Origin::Author);

    // Resolve computed style for an element.
    // Considers: author styles, inline styles, inheritance, initial values.
    // Only matches rules whose scope matches the element's scope.
    // parentStyle: the computed style of the parent element (for inheritance).
    //   Pass nullptr for root elements.
    // startingStyle: resolve the element's starting style (CSS Transitions 2
    // §3.1) — the rules inside @starting-style blocks match too, in their
    // ordinary cascade position. Otherwise those rules never match.
    ComputedStyle resolve(const ElementRef& elem,
                          const std::string& inlineStyle = {},
                          const ComputedStyle* parentStyle = nullptr,
                          bool startingStyle = false) const;

    // resolve() in its two halves, for a consumer that caches styles.
    //
    // matchRules() is the selector half: the rules `elem` matches, as indices
    // in source order (the same order resolve() applies them in; @scope's
    // after the others, the nearest scoping root last), container
    // queries and scope included. Everything a selector can observe (the
    // element's tag, id, classes, attributes, state, position, ancestors,
    // siblings) is decided here, so its output is the whole of what the
    // stylesheet says about the element.
    //
    // resolveMatched() is the value half: the computed style those rules give
    // with this inline style under this parent. Its result depends on nothing
    // else about the element EXCEPT what the cascade reads of it as style
    // input (SVG presentation attributes, table span attributes, the ones
    // attr() names, its place for sibling-index(), itself for random()), which
    // readsElementAttributes() reports. So two elements with equal rule lists,
    // equal inline style, parents whose inherited values are equal, and no
    // such attributes get equal computed styles: that is the contract a style
    // sharing cache keys on. The indices stay valid until the next
    // addStylesheet() or clear().
    void matchRules(const ElementRef& elem, const ComputedStyle* parentStyle,
                    bool startingStyle, std::vector<uint32_t>& out) const;
    ComputedStyle resolveMatched(const ElementRef& elem, const std::vector<uint32_t>& rules,
                                 const std::string& inlineStyle,
                                 const ComputedStyle* parentStyle) const;
    // Does resolveMatched() read any of this element's attributes (it carries
    // an SVG presentation attribute, or is a table cell/column, whose span
    // attributes surface as style)?
    bool readsElementAttributes(const ElementRef& elem) const;
    // Those attributes, names and values, serialized into `out` in a fixed
    // order (empty when there are none): the rest of resolveMatched()'s input,
    // so a sharing cache can key on them instead of leaving such elements out.
    // Two elements with equal outputs here (and equal everything else above)
    // get equal computed styles.
    void styleAttributes(const ElementRef& elem, std::string& out, std::string_view inlineStyle = {}) const;

    // What resolveMatched() reads of the PARENT style: the properties this
    // names (the inherited ones, the internal font-size keyword, `display` for
    // blockification) and the custom properties the parent hands down
    // (varsForChildren()) — but only while the sheet forces no `inherit` onto
    // a non-inherited property (usesForcedInherit()); then any parent property
    // may be read.
    static bool parentPropertyIsRead(std::string_view name);

    // Every declaration that bears on a longhand property of `elem`, the winner
    // first and then those it beat, the strongest first. `computed` is the
    // element's own computed style. Empty when nothing names the property: it is
    // inherited, or initial. For a tool: it matches the element anew.
    std::vector<ExplainedDeclaration> explain(const ElementRef& elem, const std::string& property,
                                              const std::string& inlineStyle, const ComputedStyle& computed,
                                              const ComputedStyle* parentStyle) const;

    // Told of each declaration with a problem (check.h) in a sheet being added,
    // its @imports' too, whether or not its @media applies. One that a good
    // declaration of the same property stands beside, in the same rule, is
    // there as a fallback and not told of.
    using ProblemSink = std::function<void(const Stylesheet&, const std::string& selector, const Declaration&)>;
    void setProblemSink(ProblemSink sink) { problemSink_ = std::move(sink); }

    // Bumped by every addStylesheet() and clear(): a style cached under one
    // generation (or a rule list from matchRules()) is stale under another.
    uint64_t generation() const { return generation_; }

    // True if any added rule came from an @starting-style block, so a
    // consumer can skip the starting-style resolve on pages with none.
    bool usesStartingStyle() const { return usesStartingStyle_; }

    // A pseudo-element the consumer has a box of its own for: `element` stands
    // for it (what follows ::scroll-marker or ::scroll-button() is asked of
    // it), and `defaults` lie below every rule. With any, the style is never empty.
    struct PseudoBox {
        const ElementRef* element = nullptr;
        std::vector<std::pair<std::string, std::string>> defaults;
        bool startingStyle = false;   // its starting style: the rules in @starting-style match too
    };
    // Resolve computed style for a pseudo-element (::before or ::after).
    // Returns an empty style if no rules target this pseudo-element.
    // The "content" property determines what text to generate.
    // elemStyle is the computed style of the originating element (for inheritance).
    ComputedStyle resolvePseudo(const ElementRef& elem,
                                const std::string& pseudoName,
                                const ComputedStyle& elemStyle,
                                const PseudoBox* box = nullptr) const;
    // Any rule uses :target-current or one of its kin.
    bool usesScrollTargets() const { return usesScrollTargets_; }

    // Access stored @keyframes rules (populated by addStylesheet)
    const std::vector<KeyframeBlock>& keyframes() const { return keyframes_; }

    // Access stored @font-face rules (populated by addStylesheet)
    const std::vector<FontFaceRule>& fontFaces() const { return fontFaces_; }

    // True if any added rule uses the :hover pseudo-class anywhere in its
    // selector (including nested inside :not()/:is()/:where()/:has()).
    // Lets the consumer skip all hover-driven restyle work — a hover-target
    // change cannot alter computed style on a page with no :hover rules.
    bool usesHoverPseudo() const { return usesHover_; }
    // Any rule uses :invalid or one of its kin.
    bool usesValidity() const { return usesValidity_; }

    // When the pointer moves, :hover flips on one chain of elements and the
    // consumer re-resolves them. Which OTHER elements around them can now match
    // different rules? Only those named as the subject of a rule that mentions
    // :hover in a non-subject compound (`.row:hover .label`, `.tab:hover + .x`)
    // — for every other element in the neighbourhood the rule set is exactly
    // what it was, so its computed style cannot have changed and it does not
    // have to re-resolve. Ask this per element instead of re-resolving the
    // whole subtree under the hovered element, which on a big app is thousands
    // of selector matches per mouse move.
    //
    // `classList` is the raw class attribute (space-separated). Returns true
    // conservatively when a hover-descendant rule's subject names nothing this
    // can key on (`.row:hover > *`, `.row:hover [data-x]`). A :hover read
    // through :has() runs the other way, upward: hasReach().
    // Can a :hover flip re-match an element OUTSIDE the hovered element's own
    // subtree? Only through a sibling combinator hanging directly off the
    // :hover compound (`.tab:hover + .panel`, `.tab:hover ~ .panel p`) — with a
    // descendant or child combinator there (`.row:hover .label`) every element
    // the rule can reach is under the hovered element. Lets the consumer scope
    // the hover re-match to the flipped elements' subtrees, instead of having to
    // include their siblings' subtrees too.
    // (A :hover read through :has() reaches upward instead: hasReach.)
    bool hoverAffectsSiblings() const { return hoverSiblings_; }

    // The other half of the question: is THIS element one that a hover-descendant
    // rule names on the :hover side (`.row:hover .label` → the `.row`)? A flip on
    // anything else — the container the pointer crossed on its way, the gap
    // between two rows — re-matches nothing below it, so it opens no scope at
    // all. Without this the mere act of hovering a big container would re-resolve
    // every element under it that any hover rule anywhere names.
    bool hoverInvalidatesDescendants(std::string_view tag, std::string_view id,
                                     std::string_view classList) const {
        if (!usesHover_) return false;
        if (hoverSrcUniversal_) return true;
        return keysHit(hoverSrcIds_, hoverSrcClasses_, hoverSrcTags_,
                       tag, id, classList);
    }

    bool hoverCanAffect(std::string_view tag, std::string_view id,
                        std::string_view classList) const {
        if (!usesHover_) return false;
        if (hoverDescUniversal_) return true;
        return keysHit(hoverDescIds_, hoverDescClasses_, hoverDescTags_,
                       tag, id, classList);
    }

    // True if any @container rule was added. Container queries read the
    // container's laid-out size, which trails style resolution by one layout
    // pass — consumers should re-resolve styles once after layout when this
    // is set.
    bool usesContainerQueries() const { return usesContainers_; }
    // The consumer computed a cqw or its like, which needs that size too.
    void noteContainerUnits() { usesContainers_ = true; }
    // True if one of them asks scroll-state(): a scroll can change what matches.
    bool usesScrollState() const { return usesScrollState_; }

    // True if any rule forces `inherit` on a property that does not normally
    // inherit. Such a declaration ties a child's computed value to a parent
    // property that is not part of the inherited set, so a consumer scoping its
    // restyle by an inherited-value diff must re-resolve the whole subtree
    // instead. See classifyLastRule().
    bool usesForcedInherit() const { return usesForcedInherit_; }

    // Can an element's place among its siblings change which rules match its
    // DESCENDANTS? Only if some selector reads a place among siblings in a
    // qualifier (`li:first-child .x`) or relates two qualifiers as siblings
    // (`.a + .b .c`). Otherwise a child list changing re-matches the children,
    // and a child put back where it was keeps its subtree's matches.
    bool positionReachesDescendants() const { return usesStructuralQualifiers_; }

    // :has() reads below (or beside) its element, so a change there — a child
    // added or removed, a class or attribute, focus or hover — can change what
    // matches an ANCESTOR (or an earlier sibling) of the change. For such an
    // element: can it be a compound holding a :has() (self: it re-matches),
    // one in a qualifier (subtree: what is below it re-matches), or one a
    // sibling combinator leads from (siblings: its parent's subtree does)?
    struct HasReach {
        bool self = false;
        bool subtree = false;
        bool siblings = false;
    };
    HasReach hasReach(std::string_view tag, std::string_view id, std::string_view classList) const {
        HasReach r;
        for (const HasSubject& h : hasSubjects_) {
            if (!namesHit(h.names, tag, id, classList)) continue;
            r.self = true;
            r.subtree |= h.subtree;
            r.siblings |= h.siblings;
        }
        return r;
    }
    // Does some :has() argument step to a sibling? Then the change's earlier
    // siblings (and each ancestor's) can be :has() elements too.
    bool hasArgsReachSiblings() const { return hasArgSiblings_; }
    // Does any rule use :has()?
    bool usesHas() const { return !hasSubjects_.empty(); }

    // Can focus moving onto or off this element (or into or out of it, for
    // :focus-within) change which rules match its DESCENDANTS? Only if a
    // selector names :focus, :focus-visible or :focus-within in a qualifier
    // that can name this element (`.checkbox:focus-visible .box` and a
    // .checkbox). Otherwise it re-matches the element alone. (A :has(:focus)
    // reads focus from above: the element's ancestors, never its descendants.)
    bool focusInvalidatesDescendants(std::string_view tag, std::string_view id,
                                     std::string_view classList) const {
        if (focusSrcUniversal_) return true;
        return keysHit(focusSrcIds_, focusSrcClasses_, focusSrcTags_, tag, id, classList);
    }
    // Inside such an element's subtree, can this element be the subject of
    // one of those rules (it carries every id, tag and class the subject
    // names)? Only those re-match.
    bool focusCanAffect(std::string_view tag, std::string_view id, std::string_view classList) const {
        for (const SubjectNames& r : focusSubjects_) {
            if (!r.id.empty() && r.id != id) continue;
            if (!r.tag.empty() && r.tag != toLowerKey(tag)) continue;
            bool all = true;
            for (const std::string& c : r.classes)
                if (!hasClassToken(classList, c)) { all = false; break; }
            if (all) return true;
        }
        return false;
    }
    // Can a focus flip reach a sibling via + or ~ (e.g. `.btn:focus + .sib`)?
    bool focusAffectsSiblings() const { return focusSiblings_; }
    // Does any rule use :focus-within? Then focus moving re-matches the
    // ancestors of the elements it left and reached.
    bool usesFocusWithin() const { return usesFocusWithin_; }

    // Can adding or removing this class from an element change which rules match
    // that element's DESCENDANTS? Only if the class appears in a non-subject
    // compound of some selector (`.dark .btn`, `.open > li`) — a class that is
    // only ever a subject qualifier (`.btn.active`) restyles just the element it
    // is on. Lets a consumer keep `panel.classList.toggle('on')` off the whole
    // subtree's restyle bill, which is what makes it affordable per frame.
    //
    // A class read through :has() (a class on a descendant deciding an
    // ancestor's match) reaches upward instead, which hasReach() answers.
    bool classAffectsDescendants(const std::string& cls) const {
        return ancestorClasses_.count(cls) > 0;
    }

    // The sideways half: is the class named in a compound a sibling
    // combinator leads from (`.a.on + .b`, `.a.on ~ .b .c`)? Then toggling it
    // can change what matches the element's later siblings and what is below
    // them, none of which is below the element: the consumer re-matches those
    // too. usesSiblingQualifiers(): any rule has such a compound, so an id or
    // attribute change (which carries no class to key on) reaches them as well.
    bool classAffectsSiblings(const std::string& cls) const {
        return siblingClasses_.count(cls) > 0;
    }
    bool usesSiblingQualifiers() const { return usesSiblingQualifiers_; }

    // True if any rule targets ::<name> (e.g. "before", "after"). A document
    // with no such rule can generate no content, so the consumer can skip the
    // whole generated-content pass instead of asking every element.
    bool hasPseudoElementRules(const std::string& name) const {
        auto it = pseudoRules_.find(name);
        return it != pseudoRules_.end() && !it->second.empty();
    }

    // Does a `content` value depend on state that accumulates across the whole
    // document — a counter scope, or the quote-nesting depth — rather than only
    // on its originating element? These are the only generated-content features
    // that force a document-order pass over every element; anything else (a
    // literal, attr(), a url()) a consumer can resolve for one element alone.
    //
    // Test the value a pseudo-element actually RESOLVED, not the stylesheet: a
    // UA sheet carries `q::before { content: open-quote }`, so "does any rule
    // use quotes" is true for every document ever and gates nothing.
    static bool contentIsStateful(const std::string& v) {
        return v.find("counter(") != std::string::npos ||
               v.find("counters(") != std::string::npos ||
               v.find("open-quote") != std::string::npos ||   // also no-open-quote
               v.find("close-quote") != std::string::npos;    // also no-close-quote
    }

    // Clear all stylesheets
    void clear();

private:
    struct ScopedRule {
        Selector selector;
        std::vector<Declaration> declarations;
        void* scope = nullptr;  // which shadow root, or nullptr for global
        size_t order = 0;       // insertion order for stable sort
        uint32_t sheet = 0;     // where it came from, in sheets_
        int layerOrder = -1;    // -1 = unlayered (highest priority), >=0 = layer index
        Origin origin = Origin::Author;
        // Container queries: the rule applies only while every one holds,
        // each against its own query container (nested @container rules).
        std::vector<ContainerQuery> containerQueries;
        // From an @starting-style block: matches only in a starting-style
        // resolve (Rule::startingStyle).
        bool startingStyle = false;
        std::shared_ptr<const ScopeLimits> limits;  // Rule::limits
        // Pre-classified selector type (avoids scanning simples per-element)
        bool isHostSelector = false;
        bool isSlottedSelector = false;
        bool isPartSelector = false;
        // For a rule targeting ::before/::after: the selector with the
        // pseudo-element stripped from its subject, built once here so that
        // resolvePseudo() matches it directly instead of rebuilding it per
        // element, and whether the rule sets `content` — the one property that
        // decides if the pseudo generates a box at all.
        Selector pseudoSelector;
        bool declaresContent = false;
    };
    // Does `rule` (its scope, and its selector) match `elem`? Starting-style
    // and container-query gates are the caller's. `distance`: how far up its
    // scoping root is, for a rule in an @scope.
    bool ruleMatchesElement(const ScopedRule& rule, const ElementRef& elem, int& distance) const;
    static bool appliesInTree(const ScopedRule& rule, const ElementRef& elem);
    static bool matchesPart(const ScopedRule& rule, const ElementRef& elem, bool pseudoElement);
    static bool matchesSlotted(const ScopedRule& rule, const ElementRef& elem, bool pseudoElement);
    static bool isSlotted(const SimpleSelector& s) { return s.type == SimpleSelectorType::PseudoElement && s.value == "slotted"; }
    static bool isPart(const SimpleSelector& s) { return s.type == SimpleSelectorType::PseudoElement && s.value == "part"; }
    // Put rule indices matched in source order into the order they apply in.
    static void orderByScope(std::vector<uint32_t>& rules, const std::vector<int>& distances);

    // Does this simple selector (or anything nested in its :not()/:is()/
    // :where()/:has()/:host() args) use the :hover pseudo-class?
    // :focus, :focus-visible or :focus-within (`within` only: just the last),
    // directly or nested.
    static bool simpleMentionsFocus(const SimpleSelector& s, bool withinOnly) {
        if (s.type == SimpleSelectorType::PseudoClass &&
            (s.value == "focus-within" || (!withinOnly && (s.value == "focus" || s.value == "focus-visible"))))
            return true;
        for (auto& n : s.notArg)     if (simpleMentionsFocus(n, withinOnly)) return true;
        for (auto& n : s.hostArg)    if (simpleMentionsFocus(n, withinOnly)) return true;
        for (auto& c : s.selectorListArg)
            for (auto& sub : c.simples) if (simpleMentionsFocus(sub, withinOnly)) return true;
        for (auto& ch : s.chainListArg)
            for (auto& entry : ch.entries)
                for (auto& sub : entry.compound.simples)
                    if (simpleMentionsFocus(sub, withinOnly)) return true;
        for (auto& rel : s.relativeArgs)
            for (auto& entry : rel.chain.entries)
                for (auto& sub : entry.compound.simples)
                    if (simpleMentionsFocus(sub, withinOnly)) return true;
        return false;
    }

    // Whether it names a pseudo-class `named` is true of, anywhere inside it.
    template <class F>
    static bool mentionsPseudo(const SimpleSelector& s, const F& named) {
        if (s.type == SimpleSelectorType::PseudoClass && named(s.value)) return true;
        auto any = [&](const auto& simples) {
            for (auto& n : simples) if (mentionsPseudo(n, named)) return true;
            return false;
        };
        auto anyChain = [&](const auto& chain) {
            for (auto& entry : chain.entries) if (any(entry.compound.simples)) return true;
            return false;
        };
        if (any(s.notArg) || any(s.hostArg) || any(s.slottedArg)) return true;
        for (auto& c : s.selectorListArg) if (any(c.simples)) return true;
        for (auto& ch : s.chainListArg) if (anyChain(ch)) return true;
        for (auto& rel : s.relativeArgs) if (anyChain(rel.chain)) return true;
        return false;
    }

    // Collect every class name mentioned by this simple selector, including the
    // ones nested inside :not()/:is()/:where()/:has()/:host()/::slotted() args.
    static void collectClasses(const SimpleSelector& s,
                               std::unordered_set<std::string>& out) {
        if (s.type == SimpleSelectorType::Class) out.insert(s.value);
        for (auto& n : s.notArg)     collectClasses(n, out);
        for (auto& n : s.hostArg)    collectClasses(n, out);
        for (auto& n : s.slottedArg) collectClasses(n, out);
        for (auto& c : s.selectorListArg)
            for (auto& sub : c.simples) collectClasses(sub, out);
        for (auto& ch : s.chainListArg)
            for (auto& entry : ch.entries)
                for (auto& sub : entry.compound.simples) collectClasses(sub, out);
        for (auto& rel : s.relativeArgs)
            for (auto& entry : rel.chain.entries)
                for (auto& sub : entry.compound.simples) collectClasses(sub, out);
    }

    // Does this simple selector depend on the element's place among its
    // siblings (:first-child, :nth-of-type(), :empty...), directly or inside
    // :not()/:is()/:where()?
    static bool simpleIsStructural(const SimpleSelector& s) {
        if (s.type == SimpleSelectorType::PseudoClass) {
            static constexpr std::string_view kStructural[] = {
                "first-child", "last-child", "only-child", "nth-child", "nth-last-child",
                "first-of-type", "last-of-type", "only-of-type", "nth-of-type", "nth-last-of-type", "empty",
                "has-slotted"};
            for (std::string_view n : kStructural)
                if (s.value == n) return true;
        }
        for (auto& n : s.notArg) if (simpleIsStructural(n)) return true;
        for (auto& c : s.selectorListArg)
            for (auto& sub : c.simples) if (simpleIsStructural(sub)) return true;
        for (auto& ch : s.chainListArg)
            for (auto& entry : ch.entries)
                for (auto& sub : entry.compound.simples) if (simpleIsStructural(sub)) return true;
        return false;
    }

    // A :has() argument that steps to a sibling (`:has(+ .x)`, `:has(.a ~ .b)`):
    // then a change at an element can change the :has() of its earlier
    // siblings, and theirs up the chain, not only of its ancestors.
    static bool simpleHasSiblingArg(const SimpleSelector& s) {
        for (auto& rel : s.relativeArgs) {
            if (rel.lead == Combinator::AdjacentSibling || rel.lead == Combinator::GeneralSibling) return true;
            for (auto& e : rel.chain.entries)
                if (e.combinator == Combinator::AdjacentSibling || e.combinator == Combinator::GeneralSibling)
                    return true;
        }
        for (auto& n : s.notArg) if (simpleHasSiblingArg(n)) return true;
        for (auto& c : s.selectorListArg)
            for (auto& sub : c.simples) if (simpleHasSiblingArg(sub)) return true;
        for (auto& ch : s.chainListArg)
            for (auto& entry : ch.entries)
                for (auto& sub : entry.compound.simples) if (simpleHasSiblingArg(sub)) return true;
        return false;
    }

    static bool simpleUsesHas(const SimpleSelector& s) {
        if (!s.relativeArgs.empty()) return true;
        for (auto& n : s.notArg)     if (simpleUsesHas(n)) return true;
        for (auto& n : s.hostArg)    if (simpleUsesHas(n)) return true;
        for (auto& n : s.slottedArg) if (simpleUsesHas(n)) return true;
        for (auto& c : s.selectorListArg)
            for (auto& sub : c.simples) if (simpleUsesHas(sub)) return true;
        for (auto& ch : s.chainListArg)
            for (auto& entry : ch.entries)
                for (auto& sub : entry.compound.simples) if (simpleUsesHas(sub)) return true;
        return false;
    }

    // Classify :host/:slotted/::part flags after inserting a rule
    void classifyLastRule() {
        auto& rule = rules_.back();

        // entries[0] is the subject; entries[1..] are the ancestor and sibling
        // qualifiers. A class named there is one whose presence on some OTHER
        // element decides this rule's match, so changing it has to re-match the
        // subtree below. A class named only in entries[0] does not.
        // One a sibling combinator leads from (`.a + .b`, `.a ~ .b .c`) decides
        // the match of the element's LATER siblings (and what is below them),
        // which are not below it: siblingClasses_ too.
        // Walk top-level qualifiers (entries[1..]) AND any nested complex
        // chains inside :is() / :where() / :not() so invalidation indices
        // never miss selectors like `:is(.dark .btn)` or `:not(.row:hover .x)`.
        auto classifyChainQualifiers = [&](auto&& self, const SelectorChain& ch, const CompoundSelector& subj) -> void {
            const auto& es = ch.entries;
            for (size_t i = 0; i < es.size(); i++) {
                bool focusHere = false;
                for (auto& s : es[i].compound.simples) {
                    if (simpleMentionsFocus(s, false)) focusHere = true;
                    if (!usesFocusWithin_ && simpleMentionsFocus(s, true)) usesFocusWithin_ = true;
                    // `:nth-child(2 of .x)`: a class of a sibling's decides it.
                    if (s.value.starts_with("nth-") && !(s.selectorListArg.empty() && s.chainListArg.empty())) {
                        collectClasses(s, ancestorClasses_);
                        collectClasses(s, siblingClasses_);
                        usesSiblingQualifiers_ = usesStructuralQualifiers_ = true;
                    }
                    if (!s.chainListArg.empty()) {
                        for (const auto& inner : s.chainListArg) self(self, inner, subj);
                    }
                }
                if (i == 0) continue;
                const auto& entry = es[i];
                const bool sibling = entry.combinator == Combinator::AdjacentSibling ||
                                     entry.combinator == Combinator::GeneralSibling;
                if (sibling) usesSiblingQualifiers_ = true;
                bool mentionsHover = false;
                for (auto& s : entry.compound.simples) {
                    collectClasses(s, ancestorClasses_);
                    if (sibling) collectClasses(s, siblingClasses_);
                    if (mentionsPseudo(s, [](const std::string& n) { return n == "hover"; })) mentionsHover = true;
                    if (!usesStructuralQualifiers_ && simpleIsStructural(s)) usesStructuralQualifiers_ = true;
                }
                if (!usesStructuralQualifiers_ && i >= 2 && sibling) usesStructuralQualifiers_ = true;
                if (focusHere) {
                    addKey(entry.compound, focusSrcIds_, focusSrcClasses_, focusSrcTags_, focusSrcUniversal_);
                    if (sibling) focusSiblings_ = true;
                    SubjectNames req;
                    for (auto& s : subj.simples) {
                        if (s.type == SimpleSelectorType::Id) req.id = s.value;
                        else if (s.type == SimpleSelectorType::Tag) req.tag = toLowerKey(s.value);
                        else if (s.type == SimpleSelectorType::Class) req.classes.push_back(s.value);
                    }
                    focusSubjects_.push_back(std::move(req));
                }
                if (mentionsHover) {
                    addKey(entry.compound, hoverSrcIds_, hoverSrcClasses_, hoverSrcTags_, hoverSrcUniversal_);
                    addKey(subj, hoverDescIds_, hoverDescClasses_, hoverDescTags_, hoverDescUniversal_);
                    if (sibling) hoverSiblings_ = true;
                }
            }
        };
        if (rule.selector.chain.entries.empty()) return;
        classifyChainQualifiers(classifyChainQualifiers, rule.selector.chain, rule.selector.chain.entries[0].compound);
        // What an @scope's own selectors name decides matches below it too.
        for (const ScopeLimits* l = rule.limits.get(); l; l = l->outer.get()) {
            usesScopes_ = true;
            for (const auto* list : {&l->start, &l->end})
                for (const Selector& sel : *list)
                    for (auto& entry : sel.chain.entries)
                        for (auto& s : entry.compound.simples) collectClasses(s, ancestorClasses_);
        }
        for (auto& d : rule.declarations) noteValue(d.value);
        // :has(): a change below an element (a child added or removed, a
        // class, an attribute, focus or hover on a descendant) can change
        // what matches it. Record each compound that holds one: what it
        // requires by name, whether it is a qualifier (then its subtree
        // re-matches too) and whether a sibling combinator lies between it and
        // the subject (then its siblings' subtrees do). See hasReach().
        {
            const auto& es = rule.selector.chain.entries;
            bool siblingSoFar = false;
            for (size_t i = 0; i < es.size(); i++) {
                if (i >= 1 && (es[i].combinator == Combinator::AdjacentSibling ||
                               es[i].combinator == Combinator::GeneralSibling))
                    siblingSoFar = true;
                bool hasHere = false;
                for (auto& s : es[i].compound.simples) {
                    if (!simpleUsesHas(s)) continue;
                    hasHere = true;
                    if (simpleHasSiblingArg(s)) hasArgSiblings_ = true;
                }
                if (!hasHere) continue;
                HasSubject h;
                for (auto& s : es[i].compound.simples) {
                    if (s.type == SimpleSelectorType::Id) h.names.id = s.value;
                    else if (s.type == SimpleSelectorType::Tag) h.names.tag = toLowerKey(s.value);
                    else if (s.type == SimpleSelectorType::Class) h.names.classes.push_back(s.value);
                }
                h.subtree = i >= 1;
                h.siblings = siblingSoFar;
                hasSubjects_.push_back(std::move(h));
            }
        }
        if (!usesHas_) {
            for (auto& entry : rule.selector.chain.entries) {
                for (auto& s : entry.compound.simples) {
                    if (simpleUsesHas(s)) { usesHas_ = true; break; }
                }
                if (usesHas_) break;
            }
        }
        // `inherit` on a property that does NOT normally inherit (border,
        // background, width…) makes that child's computed value depend on its
        // parent's value for a property the parent never passes down. A consumer
        // that decides whether to re-resolve a subtree by diffing the parent's
        // *inherited* values would miss it, so flag the sheet and let them fall
        // back. `color: inherit` and friends need no flag — the inherited diff
        // already sees those.
        // Expand first: `font: inherit` is five longhands that all inherit
        // anyway, and the shorthand name itself is not in the property table.
        if (!usesForcedInherit_) {
            for (auto& d : rule.declarations) {
                if (d.value != "inherit") continue;
                for (auto& e : expandShorthand(d.property, d.value)) {
                    if (!isInherited(e.property)) { usesForcedInherit_ = true; break; }
                }
                if (usesForcedInherit_) break;
            }
        }
        // Track whether any rule anywhere uses :hover (across every compound in
        // the chain, not just the subject) so the consumer can skip hover
        // restyle work on pages with no :hover rules.
        for (auto& entry : rule.selector.chain.entries) {
            for (auto& s : entry.compound.simples) {
                usesHover_ = usesHover_ || mentionsPseudo(s, [](const std::string& n) { return n == "hover"; });
                usesScrollTargets_ = usesScrollTargets_ || mentionsPseudo(s, [](const std::string& n) { return n.starts_with("target-"); });
                usesValidity_ = usesValidity_ || mentionsPseudo(s, [](const std::string& n) {
                    return n == "valid" || n == "invalid" || n == "user-valid" || n == "user-invalid" || n == "in-range" || n == "out-of-range";
                });
            }
        }
        if (rule.selector.chain.entries.empty()) return;
        size_t idx = rules_.size() - 1;
        const auto& subject = rule.selector.chain.entries[0].compound;
        bool isPseudoElementRule = false, inPicker = false;
        for (auto& s : subject.simples) {
            if (s.type == SimpleSelectorType::PseudoClass &&
                (s.value == "host" || s.value == "host-context")) {
                rule.isHostSelector = true;
            } else if (s.type == SimpleSelectorType::PseudoElement && s.value == "slotted") {
                rule.isSlottedSelector = true;
            } else if (s.type == SimpleSelectorType::PseudoElement && s.value == "part") {
                rule.isPartSelector = true;
            } else if (s.type == SimpleSelectorType::PseudoElement) {
                // Bucket by pseudo-element name so resolvePseudo() considers only
                // the handful of rules that could target it, rather than rescanning
                // every rule in the sheet (UA sheet included) once per element.
                // (`::picker(select)::before` is "picker:select::before", and
                // about neither of the two.)
                if (inPicker) {
                    std::erase(pseudoRules_["picker:select"], idx);
                    pseudoRules_["picker:select::" + s.value].push_back(idx);
                } else {
                    pseudoRules_[s.value].push_back(idx);
                }
                inPicker = s.value == "picker:select";
                isPseudoElementRule = true;
            }
        }
        if (isPseudoElementRule || rule.isPartSelector || rule.isSlottedSelector) {
            // The originating element is what the rest of the selector describes:
            // `.brackets::before` is `.brackets`, `*::after` is `*`. Strip the
            // pseudo-element from the subject once; an empty subject compound
            // matches everything, which is what `::before` alone means. Of a
            // ::part() or ::slotted() rule what comes before is kept: it is of
            // the host, or the slot.
            rule.pseudoSelector = rule.selector;
            auto& simples = rule.pseudoSelector.chain.entries[0].compound.simples;
            // (What follows a ::view-transition or ::scroll- one is about it: resolvePseudo.)
            simples.erase(std::find_if(simples.begin(), simples.end(), isViewTransitionPart), simples.end());
            simples.erase(std::find_if(simples.begin(), simples.end(), isScrollPart), simples.end());
            simples.erase(std::find_if(simples.begin(), simples.end(), isPart), simples.end());
            std::erase_if(simples, [](const SimpleSelector& s) { return s.type == SimpleSelectorType::PseudoElement; });
            if (simples.empty()) {
                SimpleSelector univ;
                univ.type = SimpleSelectorType::Universal;
                univ.value = "*";
                simples.push_back(std::move(univ));
            }
            for (auto& d : rule.declarations)
                if (d.property == "content") { rule.declaresContent = true; break; }
        }
        const SimpleSelector *idSimple, *classSimple, *tagSimple;
        compoundKey(subject, idSimple, classSimple, tagSimple);

        // A :hover in a non-subject compound (`.row:hover .label`) makes this
        // rule's subject re-match when the hover of the element that compound
        // names flips. Record BOTH sides: what the hovered element must be
        // (hoverSrc*, so a flip on anything else opens no scope) and what the
        // subject must be (hoverDesc*, so only elements that can be it re-resolve
        // inside that scope).
        for (size_t i = 1; i < rule.selector.chain.entries.size(); i++) {
            auto& entry = rule.selector.chain.entries[i];
            bool mentions = false;
            for (auto& s : entry.compound.simples)
                if (mentionsPseudo(s, [](const std::string& n) { return n == "hover"; })) { mentions = true; break; }
            if (!mentions) continue;
            addKey(entry.compound, hoverSrcIds_, hoverSrcClasses_, hoverSrcTags_,
                   hoverSrcUniversal_);
            addKey(subject, hoverDescIds_, hoverDescClasses_, hoverDescTags_,
                   hoverDescUniversal_);
            // entry.combinator is what connects this compound toward the
            // subject. A sibling one steps out of the hovered element's subtree;
            // a descendant or child one cannot (a sibling of a descendant is
            // still a descendant), and neither can anything further right.
            if (entry.combinator == Combinator::AdjacentSibling ||
                entry.combinator == Combinator::GeneralSibling)
                hoverSiblings_ = true;
        }

        // Index the rule by one simple selector its subject compound REQUIRES —
        // an id, else a class, else a tag name. An element that lacks that id /
        // class / tag cannot match the rule, so resolve() only has to consider
        // the buckets its own name and attributes reach, plus the rules that
        // require nothing (`*`, `[attr]`, `:hover` alone). Without this every
        // element matched against every rule in the sheet: with a 300-rule app
        // sheet that is ~300 selector matches (each lowercasing the tag name,
        // each re-splitting the class list) per element per restyle, and a
        // hover that re-resolves a subtree pays it for the whole subtree.
        //
        // Only positive top-level simples index: a class named inside :not() or
        // :is() is not required, and host/slotted/part rules match on channels
        // (shadow scope, part name) that have nothing to do with the subject's
        // tag, so they all stay in the always-considered bucket.
        if (rule.isHostSelector || rule.isSlottedSelector || rule.isPartSelector)
            universalRules_.push_back(idx);
        else if (idSimple)    idRules_[idSimple->value].push_back(idx);
        else if (classSimple) classRules_[classSimple->value].push_back(idx);
        else if (tagSimple)   tagRules_[toLowerKey(tagSimple->value)].push_back(idx);
        else                  universalRules_.push_back(idx);
    }

    // Does the element's id / tag / class list hit any of these key sets?
    bool keysHit(const KeySet& ids, const KeySet& classes, const KeySet& tags,
                 std::string_view tag, std::string_view id,
                 std::string_view classList) const {
        if (!id.empty() && !ids.empty() && ids.count(id)) return true;
        if (!tags.empty() && tags.count(toLowerKey(tag))) return true;
        if (classes.empty()) return false;
        size_t pos = 0;
        while (pos < classList.size()) {
            size_t start = classList.find_first_not_of(" \t\n\r\f", pos);
            if (start == std::string_view::npos) break;
            size_t end = classList.find_first_of(" \t\n\r\f", start);
            if (end == std::string_view::npos) end = classList.size();
            if (classes.count(classList.substr(start, end - start))) return true;
            pos = end;
        }
        return false;
    }

    // The one simple selector a compound REQUIRES of an element, most selective
    // first: an id, else a class, else a tag. Only positive top-level simples —
    // a name inside :not() / :is() is not required.
    static void compoundKey(const CompoundSelector& c,
                            const SimpleSelector*& idS,
                            const SimpleSelector*& classS,
                            const SimpleSelector*& tagS) {
        idS = classS = tagS = nullptr;
        for (auto& s : c.simples) {
            if (s.type == SimpleSelectorType::Id && !idS) idS = &s;
            else if (s.type == SimpleSelectorType::Class && !classS) classS = &s;
            else if (s.type == SimpleSelectorType::Tag && !tagS) tagS = &s;
        }
    }

    // Record what a compound requires into one of the key sets, or flag the set
    // as unkeyed when it requires nothing (`:hover .label`, `.row:hover > *`).
    void addKey(const CompoundSelector& c, KeySet& ids, KeySet& classes,
                KeySet& tags, bool& universal) {
        const SimpleSelector *idS, *classS, *tagS;
        compoundKey(c, idS, classS, tagS);
        if (idS)         ids.insert(idS->value);
        else if (classS) classes.insert(classS->value);
        else if (tagS)   tags.insert(toLowerKey(tagS->value));
        else             universal = true;
    }

    static bool isViewTransitionPart(const SimpleSelector& s) { return s.type == SimpleSelectorType::PseudoElement && s.value.starts_with("view-transition"); }

    static bool isScrollPart(const SimpleSelector& s) { return s.type == SimpleSelectorType::PseudoElement && s.value.starts_with("scroll-"); }

    static std::string toLowerKey(std::string_view s) {
        std::string out(s);
        for (auto& c : out)
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        return out;
    }

    std::vector<ScopedRule> rules_;
    std::vector<KeyframeBlock> keyframes_;
    std::vector<FontFaceRule> fontFaces_;
    // Pseudo-element name -> indices into rules_ whose subject targets it.
    // Indices stay valid: rules_ is only appended to, and clear() drops both.
    std::unordered_map<std::string, std::vector<size_t>> pseudoRules_;
    // Subject-key rule index (see classifyLastRule). Same index validity.
    RuleBuckets idRules_;
    RuleBuckets classRules_;
    RuleBuckets tagRules_;            // keys lowercased
    std::vector<size_t> universalRules_;   // rules whose subject requires no name
    // The two sides of a hover-descendant rule (`.row:hover .label`): what the
    // hovered element must be (Src, the `.row`) and what its subject must be
    // (Desc, the `.label`). See hoverInvalidatesDescendants / hoverCanAffect.
    KeySet hoverSrcIds_,  hoverSrcClasses_,  hoverSrcTags_;
    KeySet hoverDescIds_, hoverDescClasses_, hoverDescTags_;   // tags lowercased
    bool hoverSrcUniversal_ = false;       // a `:hover` with no name of its own
    bool hoverDescUniversal_ = false;      // a hover-descendant subject requires no name
    bool hoverSiblings_ = false;           // a :hover reaches its subject through + or ~
    size_t nextOrder_ = 0;
    uint64_t generation_ = 0;
    bool usesValidity_ = false;  // see usesValidity()
    bool usesScrollTargets_ = false;
    bool usesHover_ = false;  // any rule uses :hover (set in classifyLastRule)
    bool usesContainers_ = false; // any @container rule added
    bool usesScrollState_ = false;
    bool usesStartingStyle_ = false; // any @starting-style rule added
    bool usesForcedInherit_ = false; // any `inherit` on a non-inherited property
    bool usesScopes_ = false;        // any @scope rule added
    bool usesHas_ = false;           // any rule uses :has()
    bool usesStructuralQualifiers_ = false;  // see classifyLastRule
    bool usesFocusWithin_ = false;           // :focus-within anywhere
    // The keys of the qualifier compounds naming a focus pseudo-class.
    KeySet focusSrcIds_, focusSrcClasses_, focusSrcTags_;  // tags lowercased
    bool focusSrcUniversal_ = false;         // such a compound requires no name
    bool focusSiblings_ = false;             // a :focus reaches its subject through + or ~
    // What each such rule's subject requires by name (focusCanAffect).
    struct SubjectNames {
        std::string id, tag;                 // tag lowercased; empty: any
        std::vector<std::string> classes;
    };
    std::vector<SubjectNames> focusSubjects_;
    // The compounds holding a :has() (hasReach).
    struct HasSubject {
        SubjectNames names;
        bool subtree = false;
        bool siblings = false;
    };
    std::vector<HasSubject> hasSubjects_;
    bool hasArgSiblings_ = false;
    bool namesHit(const SubjectNames& r, std::string_view tag, std::string_view id,
                  std::string_view classList) const {
        if (!r.id.empty() && r.id != id) return false;
        if (!r.tag.empty() && r.tag != toLowerKey(tag)) return false;
        for (const std::string& c : r.classes)
            if (!hasClassToken(classList, c)) return false;
        return true;
    }
    static bool hasClassToken(std::string_view classList, std::string_view want) {
        size_t pos = 0;
        while (pos < classList.size()) {
            size_t start = classList.find_first_not_of(" \t\n\r\f", pos);
            if (start == std::string_view::npos) break;
            size_t end = classList.find_first_of(" \t\n\r\f", start);
            if (end == std::string_view::npos) end = classList.size();
            if (classList.substr(start, end - start) == want) return true;
            pos = end;
        }
        return false;
    }
    // Class names appearing in a non-subject compound of some selector — the
    // only classes whose presence on an element decides a DESCENDANT's match.
    std::unordered_set<std::string> ancestorClasses_;
    // Those of them in a compound a sibling combinator leads from — the
    // classes whose presence on an element decides a LATER SIBLING's match.
    std::unordered_set<std::string> siblingClasses_;
    bool usesSiblingQualifiers_ = false;  // any compound a sibling combinator leads from

    // @import resolution
    BasedImportResolver importResolver_;
    UserStyle userStyle_;
    UrlRebaser urlRebaser_;
    void tellProblems(const Stylesheet& sheet) const;
    struct SheetSource {
        std::string file;
        uint32_t firstLine;
    };
    std::vector<SheetSource> sheets_;
    ProblemSink problemSink_;
    void addRebasedStylesheet(const Stylesheet& sheet, void* scope, const MediaContext* media, Origin origin);
    std::unordered_set<std::string> loadedImports_;

    // Layer ordering: layerNames_ maps a layer's index (declaration order,
    // parents before their sublayers) to its full dotted name; layerRanks_
    // maps the index to its cascade priority, lower = lower priority. The
    // rank is the post-order position in the layer tree: a layer's
    // sublayers, in declaration order, rank below its own rules, and all of
    // them sit where the parent sits among its siblings.
    std::vector<std::string> layerNames_;
    std::vector<int> layerRanks_;
    int getOrCreateLayerIndex(const std::string& name);
    void rankLayers();

    // Evaluate a container query condition against an element's container ancestors
    // `fromSelf`: the search starts at `elem` itself — a pseudo-element's
    // query container may be its originating element.
    // `firstStyle`: the computed style of the first candidate container (the
    // parent, or `elem` itself when `fromSelf`), answering style() queries
    // against it without the ElementRef::computedStyleValue hook.
    bool evaluateContainerQuery(const ElementRef& elem, const ContainerQuery& query,
                                bool fromSelf, const ComputedStyle* firstStyle) const;
    // Every query of a rule holds (true for a rule with none).
    bool containerQueriesHold(const ElementRef& elem,
                              const std::vector<ContainerQuery>& queries,
                              bool fromSelf = false,
                              const ComputedStyle* firstStyle = nullptr) const {
        for (const auto& q : queries)
            if (!evaluateContainerQuery(elem, q, fromSelf, firstStyle)) return false;
        return true;
    }
};

} // namespace htmlayout::css
