#pragma once
#include <string>
#include <string_view>
#include <vector>
#include <span>
#include <functional>
#include <cstdint>
#include <memory>
#include <utility>

namespace htmlayout::css {

// Abstract interface for an element that selectors can match against.
// Consumers (like bro) implement this to bridge their DOM.
struct ElementRef {
    virtual ~ElementRef() = default;
    virtual std::string_view tagName() const = 0;
    // Whether the element is of the MathML namespace, whatever its name.
    virtual bool isMathML() const { return false; }
    // Whether it is of the namespace `uri` (@namespace, `svg|a`).
    virtual bool inNamespace(std::string_view uri) const {
        return uri == (isMathML() ? "http://www.w3.org/1998/Math/MathML" : "http://www.w3.org/1999/xhtml");
    }
    // The value of its attribute `name` of the namespace `uri`, or false.
    virtual bool attributeInNamespace(std::string_view /*uri*/, std::string_view /*name*/, std::string& /*value*/) const {
        return false;
    }
    virtual std::string_view id() const = 0;
    virtual std::string_view className() const = 0;
    virtual std::string_view getAttribute(std::string_view name) const = 0;
    virtual bool hasAttribute(std::string_view name) const = 0;
    virtual ElementRef* parent() const = 0;
    virtual std::span<ElementRef* const> children() const = 0;
    // Its parent's children, it among them at childIndex(). A consumer whose
    // parent() leaves a tree (a shadow root's child has the host) overrides it.
    virtual std::span<ElementRef* const> siblings() const {
        const ElementRef* p = parent();
        return p ? p->children() : std::span<ElementRef* const>{};
    }
    // The elements at the top of its shadow tree, what `:host:has()` looks in.
    virtual std::span<ElementRef* const> shadowChildren() const { return {}; }
    // :empty — true if the element has any text node child (even whitespace-only,
    // matching browser behavior). Elements are reported via children().
    virtual bool hasTextChildren() const { return false; }
    virtual int childIndex() const = 0;          // 0-based index among siblings
    virtual int childIndexOfType() const = 0;    // 0-based index among same-tag siblings
    virtual int siblingCount() const = 0;         // total sibling count
    virtual int siblingCountOfType() const = 0;   // same-tag sibling count

    // Dynamic pseudo-class state
    virtual bool isHovered() const { return false; }
    virtual bool isFocused() const { return false; }
    virtual bool isActive() const { return false; }

    // Selectors L4: additional interactive/form state
    virtual bool isLink() const { return false; }      // :link (unvisited hyperlink)
    virtual bool isVisited() const { return false; }    // :visited
    virtual bool isFocusWithin() const { return false; } // :focus-within (self or descendant focused)
    virtual bool isFocusVisible() const { return false; } // :focus-visible (visible focus indicator)
    virtual bool isChecked() const { return false; }    // :checked (checkbox/radio/option)
    virtual bool isDisabled() const { return false; }   // :disabled
    virtual bool isEnabled() const { return true; }     // :enabled
    virtual bool isRequired() const { return false; }   // :required
    // Constraint validation: 0 for what takes none, 1 valid, 2 invalid.
    virtual int validity() const { return 0; }
    virtual bool userTouched() const { return false; }  // :user-valid, :user-invalid apply
    // :state(name) — a custom element's own state (ElementInternals.states).
    virtual bool hasCustomState(std::string_view /*name*/) const { return false; }
    virtual int range() const { return 0; }             // 1 :in-range, 2 :out-of-range
    virtual bool isOptional() const { return true; }    // :optional
    virtual bool isReadOnly() const { return false; }   // :read-only
    virtual bool isReadWrite() const { return true; }   // :read-write
    virtual bool isPlaceholderShown() const { return false; } // :placeholder-shown
    virtual bool isIndeterminate() const { return false; } // :indeterminate
    virtual bool isTarget() const { return false; }     // :target (URL fragment match)
    // :modal — the element is in the top layer in a state that makes the rest
    // of the document inert (a dialog opened with showModal(), fullscreen).
    virtual bool isModal() const { return false; }
    // :fullscreen — its fullscreen flag is set.
    virtual bool isFullscreen() const { return false; }
    // :popover-open — a popover that is shown.
    virtual bool isPopoverOpen() const { return false; }
    // :active-view-transition and :active-view-transition-type() — the root
    // of a document with a view transition, and whether it is of a type.
    virtual bool inActiveViewTransition() const { return false; }
    virtual bool hasViewTransitionType(std::string_view /*type*/) const { return false; }

    // The other states a pseudo-class is named for: `paused`, `muted`,
    // `target-current`...
    virtual bool isInState(std::string_view /*name*/) const { return false; }

    virtual bool isDefault() const { return false; }    // :default
    virtual bool isAutofilled() const { return false; } // :autofill
    // :open, for what is open without an `open` attribute (a picker shown).
    virtual bool isPickerOpen() const { return false; }
    // :has-slotted — a <slot> that something is assigned to.
    virtual bool hasSlotted() const { return false; }
    // :dir() — whether its direction is right to left. By the `dir` attributes
    // from it up; `auto` is the consumer's to work out.
    virtual bool isRightToLeft() const {
        for (const ElementRef* e = this; e; e = e->parent()) {
            const std::string_view dir = e->getAttribute("dir");
            if (dir == "rtl" || dir == "ltr") return dir == "rtl";
        }
        return false;
    }

    // One number for as long as the element lives, no two alive having the
    // same: what random() tells elements apart by.
    virtual uint64_t identity() const { return static_cast<uint64_t>(reinterpret_cast<uintptr_t>(this)); }

    // :scope — is this element the scoping root? In a stylesheet, outside
    // @scope, that is the root element, so :scope matches like :root (inside
    // one the cascade knows the root: css/at_rules.h). A consumer answering querySelector()/matches()/closest()
    // on an element overrides this to name that element instead, as the
    // DOM specifies for those calls.
    virtual bool isScopingRoot() const { return parent() == nullptr; }

    // Shadow DOM: which scope does this element belong to?
    // nullptr = document scope. Non-null = shadow root scope.
    virtual void* scope() const { return nullptr; }

    // Shadow DOM: is this element a shadow host? (has an attached shadow root)
    // If so, returns a pointer to its shadow root (used as scope for inner elements).
    virtual void* shadowRoot() const { return nullptr; }

    // Slot distribution: which slot is this element assigned to?
    // Returns nullptr if not slotted.
    virtual ElementRef* assignedSlot() const { return nullptr; }

    // CSS Parts: the part name(s) exposed by this element (space-separated).
    virtual std::string_view partName() const { return ""; }

    // Custom elements: is this element defined (registered)?
    virtual bool isDefined() const { return true; }

    // Container queries: the container type of this element.
    // Valid values: "none", "inline-size", "size"
    virtual std::string_view containerType() const { return "none"; }

    // Container queries: the container name of this element (space-separated names).
    virtual std::string_view containerName() const { return ""; }

    // Container queries: the current inline size of this element's content box.
    virtual float containerInlineSize() const { return 0; }

    // Container queries: the current block size of this element's content box.
    virtual float containerBlockSize() const { return 0; }

    // Container style queries (`style(--x: 1)`): this element's computed
    // value of `property` into `out` (left empty when the property is unset),
    // returning true; false when the element cannot report computed values,
    // which makes a style query against it unknown. The cascade answers
    // queries against an element's parent (the usual unnamed style query)
    // from the parent style handed to resolve(), without this hook.
    virtual bool computedStyleValue(std::string_view /*property*/, std::string& /*out*/) const {
        return false;
    }

    // Every attribute the element carries, name and value (the `style`
    // attribute need not be included: the cascade takes inline style as its
    // own argument). The cascade reads a few attributes as style input (the
    // SVG presentation attributes, a table cell's colspan); enumerating the
    // two or three an element actually has is far cheaper than asking for
    // each of the thirty-odd names it would otherwise probe. Return false when
    // the consumer cannot enumerate, and the cascade asks per name instead.
    using AttributeVisitor = void (*)(void* ctx, std::string_view name, std::string_view value);
    virtual bool forEachAttribute(AttributeVisitor /*fn*/, void* /*ctx*/) const { return false; }
};

// ---- Internal selector representation ----

enum class SimpleSelectorType {
    Universal,      // *
    Tag,            // div, p, span
    Class,          // .classname
    Id,             // #id
    Attribute,      // [attr], [attr=val], etc.
    PseudoClass,    // :first-child, :hover, etc.
    PseudoElement,  // ::before, ::after
};

enum class AttrMatchOp {
    Exists,         // [attr]
    Equals,         // [attr=val]
    Includes,       // [attr~=val]  (whitespace-separated list contains)
    DashMatch,      // [attr|=val]  (equals or starts with val-)
    Prefix,         // [attr^=val]
    Suffix,         // [attr$=val]
    Substring,      // [attr*=val]
};

struct CompoundSelector; // forward declaration for selectorListArg
struct RelativeSelector; // forward declaration for :has() arguments
struct SelectorChain;    // forward declaration for chainListArg

// What a type or attribute selector asks of the namespace.
enum class NamespaceTest { Any, None, Uri };

// The @namespace rules of a sheet.
struct SelectorNamespaces {
    bool hasDefault = false;
    std::string defaultUri;
    std::vector<std::pair<std::string, std::string>> prefixes;  // prefix, uri; a later one replaces
};

struct SimpleSelector {
    SimpleSelectorType type = SimpleSelectorType::Universal;
    std::string value;          // tag name, class, id, pseudo name
    // Attribute selector fields
    std::string attrName;
    std::string attrValue;
    AttrMatchOp attrOp = AttrMatchOp::Exists;
    // :nth-child(an+b) coefficients
    int nthA = 0;
    int nthB = 0;
    // Attribute case-insensitive flag [attr=val i]
    bool attrCaseInsensitive = false;
    // :not() argument (parsed sub-selectors)
    std::vector<SimpleSelector> notArg;
    // :host() / :host-context() argument (parsed sub-selectors)
    std::vector<SimpleSelector> hostArg;
    // :is()/:where()/:not() and :nth-child(... of) compound arguments
    std::vector<CompoundSelector> selectorListArg;
    // the complex ones of those (combinator-containing) arguments
    std::vector<SelectorChain> chainListArg;
    // :has() arguments (relative selectors: lead combinator + complex selector)
    std::vector<RelativeSelector> relativeArgs;
    // ::slotted() argument (parsed compound selector)
    std::vector<SimpleSelector> slottedArg;
    // ::part() argument (part name)
    std::string partArg;
    // ::view-transition-group() and its kin: the name (`*` for any), then the
    // classes. :active-view-transition-type(): the types. :state(): its name.
    // :dir(): the direction. :lang(): the language ranges, in lower case.
    // ::scroll-button(): the side. :heading(): the levels.
    std::vector<std::string> identArgs;
    // [attr=val s]: letter case counts whatever the attribute.
    bool attrCaseSensitive = false;
    NamespaceTest nsTest = NamespaceTest::Any;
    std::string nsUri;
};

struct CompoundSelector {
    std::vector<SimpleSelector> simples;
};

enum class Combinator {
    None,               // start / rightmost compound
    Descendant,         // space
    Child,              // >
    AdjacentSibling,    // +
    GeneralSibling,     // ~
};

// A complete selector is a chain of compound selectors connected by combinators.
// Stored right-to-left: entries[0] is the subject (rightmost), entries[1..n]
// progress toward ancestors/siblings with their connecting combinator.
struct SelectorChain {
    struct Entry {
        CompoundSelector compound;
        Combinator combinator = Combinator::None;
    };
    std::vector<Entry> entries;
};

// A :has() argument: a relative selector. `lead` is the combinator anchoring
// the selector to the :has() scope element (descendant when none was written);
// `chain` is the complex selector, entries[0] being the subject.
struct RelativeSelector {
    Combinator lead = Combinator::Descendant;
    SelectorChain chain;
};

// Parsed selector (compiled for fast matching)
struct Selector {
    std::string raw;            // original text
    uint32_t specificity = 0;   // CSS specificity as single comparable value
    SelectorChain chain;        // compiled representation

    // Match this selector against an element
    bool matches(const ElementRef& elem) const;
};

// Parse a selector string into a Selector
Selector parseSelector(const std::string& text);

// Parse a comma-separated selector list, leaving out what is not a selector
// (the parser drops a rule whose own list holds one: nesting joins a rule's
// selectors with its parent's, and `.a::before .b` is only never matched).
std::vector<Selector> parseSelectorList(const std::string& text, const SelectorNamespaces* namespaces = nullptr);

// Parse a comma-separated selector list strictly for DOM APIs (querySelector,
// matches, closest). Returns false if the list or any entry is invalid CSS.
bool parseSelectorListChecked(const std::string& text, std::vector<Selector>& out,
                              const SelectorNamespaces* namespaces = nullptr);

// The list as the CSSOM writes it (CSSOM §5.2), or false when it is not one.
// `nested`: that of a rule inside another, where `&` and a leading combinator
// may stand; `relative`: one that has neither gets the `& ` it stands for.
bool canonicalSelectorList(const std::string& text, std::string& out, const SelectorNamespaces* namespaces = nullptr,
                           bool nested = false, bool relative = false);
bool isSelectorList(const std::string& text, const SelectorNamespaces* namespaces = nullptr, bool nested = false);

// @supports selector(text): one selector, every part of which is known.
bool supportsSelector(const std::string& text);

// Calculate specificity for a selector
uint32_t calculateSpecificity(const std::string& selector);

// While it lives, what is matched is of a sheet of the shadow tree `scope`
// (null: of no shadow tree): the tree ends at its host, which is featureless
// there, matched by :host and :host-context() alone (CSS Scoping 1 §3.2.1).
class ShadowScopeGuard {
public:
    explicit ShadowScopeGuard(const void* scope);
    ~ShadowScopeGuard();
    ShadowScopeGuard(const ShadowScopeGuard&) = delete;
    ShadowScopeGuard& operator=(const ShadowScopeGuard&) = delete;

private:
    const void* before_;
};

// Match a single simple selector, compound, or chain against an element
bool matchSimple(const SimpleSelector& ss, const ElementRef& elem);
bool matchCompound(const CompoundSelector& compound, const ElementRef& elem);
bool matchChain(const SelectorChain& chain, const ElementRef& elem);

} // namespace htmlayout::css
