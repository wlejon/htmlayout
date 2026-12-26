#include "css/properties.h"
#include "css/shorthand_internal.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <unordered_map>
#include <unordered_set>
#include <string_view>

namespace htmlayout::css {

const std::vector<PropertyDef>& knownProperties() {
    static const std::vector<PropertyDef> props = {
        // Box model
        {"display",           "inline", false},
        {"position",          "static", false},
        {"float",             "none",   false},
        {"clear",             "none",   false},
        {"width",             "auto",   false},
        {"height",            "auto",   false},
        {"min-width",         "auto",   false},
        {"min-height",        "auto",   false},
        {"max-width",         "none",   false},
        {"max-height",        "none",   false},
        {"margin-top",        "0",      false},
        {"margin-right",      "0",      false},
        {"margin-bottom",     "0",      false},
        {"margin-left",       "0",      false},
        {"padding-top",       "0",      false},
        {"padding-right",     "0",      false},
        {"padding-bottom",    "0",      false},
        {"padding-left",      "0",      false},
        {"border-top-width",  "medium", false},
        {"border-right-width","medium", false},
        {"border-bottom-width","medium",false},
        {"border-left-width", "medium", false},
        {"border-top-style",  "none",   false},
        {"border-right-style","none",   false},
        {"border-bottom-style","none",  false},
        {"border-left-style", "none",   false},
        {"border-top-color",  "currentcolor", false},
        {"border-right-color","currentcolor", false},
        {"border-bottom-color","currentcolor",false},
        {"border-left-color", "currentcolor", false},
        // CSS border-image (Backgrounds-3 §6, nine-slice). Not inherited;
        // initial values per spec. The `border-image` shorthand expands into
        // these; the renderer consumes them at paint time (slice clamping to
        // the image bounds is a use-time concern, not a parse-time one).
        {"border-image-source", "none",    false},
        {"border-image-slice",  "100%",    false},
        {"border-image-width",  "1",       false},
        {"border-image-outset", "0",       false},
        {"border-image-repeat", "stretch", false},
        {"overflow",          "visible",false},
        {"overflow-x",        "visible",false},
        {"overflow-y",        "visible",false},
        {"box-sizing",        "content-box", false},
        {"aspect-ratio",      "auto",   false},

        // Flexbox
        {"flex-direction",    "row",       false},
        {"flex-wrap",         "nowrap",    false},
        {"justify-content",   "normal",    false},
        {"align-items",       "normal",    false},
        {"align-content",     "normal",    false},
        {"align-self",        "auto",      false},
        {"flex-grow",         "0",         false},
        {"flex-shrink",       "1",         false},
        {"flex-basis",        "auto",      false},
        {"order",             "0",         false},
        {"gap",               "normal",    false},
        {"row-gap",           "normal",    false},
        {"column-gap",        "normal",    false},

        // Text & font (inherited)
        {"color",             "black",     true},
        {"font-family",       "sans-serif",true},
        {"font-size",         "16px",      true},
        {"font-weight",       "normal",    true},
        {"font-style",        "normal",    true},
        {"font-stretch",      "normal",    true},
        {"font-variant-caps", "normal",    true},
        // OpenType feature selection (css/font_features.h resolves them into
        // one feature list); measurement and paint shape with it.
        {"font-variant-numeric",  "normal", true},
        {"font-variant-ligatures",  "normal", true},
        {"font-variant-east-asian", "normal", true},
        {"font-variant-position",   "normal", true},
        {"font-variant-alternates", "normal", true},
        {"font-synthesis-weight",     "auto", true},
        {"font-synthesis-style",      "auto", true},
        {"font-synthesis-small-caps", "auto", true},
        {"font-feature-settings", "normal", true},
        {"font-variation-settings", "normal", true},
        {"font-optical-sizing",     "auto",   true},
        {"font-size-adjust",        "none",   true},
        {"font-palette",            "normal", true},
        // The width of a preserved tab: a number of spaces, or px.
        {"tab-size",              "8",      true},
        {"font-kerning",          "auto",   true},
        {"line-height",       "normal",    true},
        {"text-align",        "start",     true},
        {"text-indent",       "0",         true},
        {"text-decoration",           "none",         false},
        {"text-decoration-line",      "none",         false},
        {"text-decoration-style",     "solid",        false},
        {"text-decoration-color",     "currentcolor", false},
        {"text-decoration-thickness", "auto",         false},
        {"text-underline-offset",     "auto",         true},
        {"text-underline-position",   "auto",         true},
        {"text-decoration-skip-ink",  "auto",         true},
        {"text-emphasis-style",       "none",         true},
        {"text-emphasis-color",       "currentcolor", true},
        {"text-emphasis-position",    "over",         true},
        {"hanging-punctuation",       "none",         true},
        {"hyphens",                   "manual",       true},
        {"hyphenate-character",       "auto",         true},
        {"hyphenate-limit-chars",     "auto",         true},
        {"line-break",                "auto",         true},
        // The rest of CSS Text 4, Writing Modes, Inline and Ruby. The cascade
        // makes `white-space`, which layout reads, of white-space-collapse and
        // text-wrap-mode (css/text_values.h).
        {"text-align-last",           "auto",         true},
        {"text-justify",              "auto",         true},
        {"text-group-align",          "none",         false},
        {"white-space-collapse",      "collapse",     true},
        {"text-wrap-mode",            "wrap",         true},
        {"white-space-trim",          "none",         false},
        {"text-spacing-trim",         "normal",       true},
        {"text-autospace",            "normal",       true},
        {"text-autospace-size",       "0.125",        true},
        {"text-fit",                  "none",         true},
        {"wrap-inside",               "auto",         false},
        {"hyphenate-limit-lines",     "no-limit",     true},
        {"text-orientation",          "mixed",        true},
        {"text-combine-upright",      "none",         true},
        {"baseline-source",           "auto",         false},
        {"text-box-trim",             "none",         false},
        {"text-box-edge",             "auto",         true},
        {"line-fit-edge",             "leading",      true},
        {"ruby-position",             "alternate",    true},
        {"ruby-align",                "space-around", true},
        {"ruby-merge",                "separate",     true},
        {"ruby-overhang",             "auto",         true},
        {"math-style",                "normal",       true},   // MathML Core (css/mathml.h)
        {"math-shift",                "normal",       true},
        {"math-depth",                "0",            true},
        {"initial-letter",            "normal",       false},
        {"-webkit-text-fill-color",   "currentcolor", true},
        {"-webkit-text-stroke-width", "0",            true},
        {"-webkit-text-stroke-color", "currentcolor", true},
        {"text-transform",    "none",      true},
        {"white-space",       "normal",    true},
        // auto | balance | pretty | stable (text-wrap is its shorthand).
        {"text-wrap-style",   "auto",      true},
        {"word-spacing",      "normal",    true},
        {"letter-spacing",    "normal",    true},
        {"vertical-align",    "baseline",  false},
        {"visibility",        "visible",   true},
        {"cursor",            "auto",      true},
        // CSS Color Adjust 1: whether forced colours apply (user_style.h).
        {"forced-color-adjust", "auto",    true},

        // Form-control theming (inherited — declare once on body/root).
        // color-scheme: renderers draw dark UA control chrome (range track,
        // checkbox/radio boxes) when the computed value includes "dark".
        // accent-color: the accent parts of controls (checked fill, range
        // fill + thumb).
        {"color-scheme",      "normal",    true},
        {"accent-color",      "auto",      true},
        // Whether a control is drawn as one: `auto` in the UA sheet, for controls.
        {"appearance",        "none",      false},

        // Visual
        {"background-color",  "transparent", false},
        {"background-image",  "none",        false},
        {"opacity",           "1",           false},
        {"z-index",           "auto",        false},
        {"top",               "auto",        false},
        {"right",             "auto",        false},
        {"bottom",            "auto",        false},
        {"left",              "auto",        false},

        // List
        {"list-style-type",   "disc",   true},
        {"list-style-position","outside",true},
        {"list-style-image",  "none",   true},

        // Generated content
        {"content",           "normal",  false},
        {"counter-reset",     "none",    false},
        {"counter-increment", "none",    false},
        {"counter-set",       "none",    false},
        // `quotes` is inherited so <q> descendants pick up an ancestor's
        // custom quote pairs; `auto` resolves to the locale default downstream.
        {"quotes",            "auto",    true},

        // Pointer events (for hit testing)
        {"pointer-events",    "auto",    true},

        // Visual effects (not layout-affecting, but tracked for cascade)
        {"box-shadow",        "none",       false},
        // Inherited (CSS Text Decoration 3 §4): a glow set on a heading's
        // box reaches the text of the boxes inside it.
        {"text-shadow",       "none",       true},
        {"border-radius",     "0",          false},
        {"border-top-left-radius",     "0", false},
        {"border-top-right-radius",    "0", false},
        {"border-bottom-right-radius", "0", false},
        {"border-bottom-left-radius",  "0", false},
        {"outline",           "none",       false},
        {"outline-width",     "medium",     false},
        {"outline-style",     "none",       false},
        {"outline-color",     "currentcolor", false},
        {"outline-offset",    "0",          false},

        // Transforms
        {"transform",         "none",       false},
        {"translate",         "none",       false},
        {"rotate",            "none",       false},
        {"scale",             "none",       false},
        {"transform-origin",  "50% 50%",    false},
        {"transform-style",   "flat",       false},
        {"perspective",       "none",       false},
        {"perspective-origin","50% 50%",    false},
        {"backface-visibility","visible",   false},

        // Transitions & Animations (parsed but not executed)
        {"transition",            "none",   false},
        {"transition-property",   "all",    false},
        {"transition-duration",   "0s",     false},
        {"transition-timing-function", "ease", false},
        {"transition-delay",      "0s",     false},
        {"transition-behavior",   "normal", false},
        {"animation",             "none",   false},
        {"animation-name",        "none",   false},
        {"animation-duration",    "0s",     false},
        {"animation-timing-function", "ease", false},
        {"animation-delay",       "0s",     false},
        {"animation-iteration-count", "1",  false},
        {"animation-direction",   "normal", false},
        {"animation-fill-mode",   "none",   false},
        {"animation-play-state",  "running", false},
        {"animation-composition", "replace", false},
        // Scroll-driven Animations 1.
        {"animation-timeline",    "auto",   false},
        {"animation-range-start", "normal", false},
        {"animation-range-end",   "normal", false},
        {"scroll-timeline-name",  "none",   false},
        {"scroll-timeline-axis",  "block",  false},
        {"view-timeline-name",    "none",   false},
        {"view-timeline-axis",    "block",  false},
        {"view-timeline-inset",   "auto",   false},
        {"timeline-scope",        "none",   false},
        // Motion Path 1.
        {"offset-path",           "none",   false},
        {"offset-distance",       "0px",    false},
        {"offset-rotate",         "auto",   false},
        {"offset-anchor",         "auto",   false},
        {"offset-position",       "normal", false},

        // Text overflow & wrapping
        {"text-overflow",     "clip",       false},

        // Line clamping (CSS Overflow 4). The `line-clamp` shorthand expands
        // into these three longhands, which block layout reads; the legacy
        // `-webkit-line-clamp` is a property of its own that only applies on
        // a `display: -webkit-box; -webkit-box-orient: vertical` box.
        {"max-lines",         "none",       false},
        {"block-ellipsis",    "no-ellipsis", true},
        {"continue",          "auto",       false},
        {"-webkit-line-clamp","none",       false},
        {"-webkit-box-orient","horizontal", false},
        {"overflow-wrap",     "normal",     true},
        {"word-break",        "normal",     true},

        // Multi-column layout
        {"column-count",      "auto",       false},
        {"column-width",      "auto",       false},
        {"column-gap",        "normal",     false},
        {"column-rule-width", "medium",     false},
        {"column-rule-style", "none",       false},
        {"column-rule-color", "currentcolor", false},
        {"column-fill",       "balance",    false},
        {"column-span",       "none",       false},
        // CSS Fragmentation, which the columns are broken by.
        {"break-before",      "auto",       false},
        {"break-after",       "auto",       false},
        {"break-inside",      "auto",       false},
        {"orphans",           "2",          true},
        {"widows",            "2",          true},
        {"box-decoration-break", "slice",   false},
        // CSS Sizing 4 and Values 5: a control as large as what is in it, and
        // whether auto and the content keywords interpolate with lengths.
        {"field-sizing",      "fixed",      false},
        {"interpolate-size",  "numeric-only", true},
        // CSS UI 4: how long until an interest invoker's interest comes and goes.
        {"interest-delay-start", "normal",  true},
        {"interest-delay-end",   "normal",  true},
        // CSS Overflow 4 and 5.
        {"scrollbar-gutter",  "auto",       false},
        {"scroll-target-group", "none",     false},
        {"scroll-marker-group", "none",     false},
        // CSS Position 4: whether the element is kept in the top layer.
        {"overlay",           "none",       false},

        // CSS Shapes (float exclusion geometry)
        {"shape-outside",     "none",       false},

        // Color & background extras
        {"background-position", "0% 0%",    false},
        {"background-repeat",   "repeat",   false},
        {"background-size",     "auto",     false},
        {"background-clip",     "border-box", false},
        {"background-origin",   "padding-box", false},
        {"background-blend-mode", "normal",   false},

        // Direction and writing mode
        {"direction",         "ltr",        true},
        {"writing-mode",      "horizontal-tb", true},
        {"unicode-bidi",      "normal",     false},

        // Table layout
        {"table-layout",      "auto",       false},
        {"border-collapse",   "separate",   true},
        {"border-spacing",    "0",          true},
        {"caption-side",      "top",        true},
        {"empty-cells",       "show",       true},

        // Grid layout
        {"grid-template-columns", "none",   false},
        {"grid-template-rows",    "none",   false},
        {"grid-template-areas",   "none",   false},
        {"grid-auto-columns",     "auto",   false},
        {"grid-auto-rows",        "auto",   false},
        {"grid-auto-flow",        "row",    false},
        {"grid-row-start",        "auto",   false},
        {"grid-row-end",          "auto",   false},
        {"grid-column-start",     "auto",   false},
        {"grid-column-end",       "auto",   false},
        {"grid-row",              "auto",   false},
        {"grid-column",           "auto",   false},
        {"grid-area",             "auto",   false},
        {"justify-items",         "normal", false},
        {"justify-self",          "auto",   false},
        {"place-items",           "normal", false},
        {"place-content",         "normal", false},
        {"place-self",            "auto",   false},

        // position: sticky
        // (position is already in the registry; sticky is a valid value)

        // Misc
        {"clip-path",         "none",       false},
        {"filter",            "none",       false},
        // SVG masking: the <mask> an element is masked by, and a <mask>'s
        // own luminance / alpha mode.
        {"mask",              "none",       false},
        {"mask-type",         "luminance",  false},
        // CSS Masking: an image (a gradient) whose alpha is the element's
        // coverage, laid out over its border box as a background is.
        {"mask-image",        "none",       false},
        {"mask-size",         "auto",       false},
        {"mask-position",     "0% 0%",      false},
        {"mask-repeat",       "repeat",     false},
        {"mask-origin",       "border-box", false},
        {"mask-clip",         "border-box", false},
        {"mask-composite",    "add",        false},
        {"mask-mode",         "match-source", false},
        {"mask-border-source", "none",      false},
        {"mask-border-slice", "0",          false},
        {"mask-border-width", "auto",       false},
        {"mask-border-outset", "0",         false},
        {"mask-border-repeat", "stretch",   false},
        {"mask-border-mode",  "alpha",      false},
        // CSS Borders 4: what a rounded corner's curve is.
        {"corner-top-left-shape",     "round", false},
        {"corner-top-right-shape",    "round", false},
        {"corner-bottom-right-shape", "round", false},
        {"corner-bottom-left-shape",  "round", false},
        // Lengths come out of the cascade scaled by it (css/zoom.h).
        {"zoom",              "1",          false},
        {"overscroll-behavior-x", "auto",   false},
        {"overscroll-behavior-y", "auto",   false},
        {"mix-blend-mode",    "normal",     false},
        {"isolation",         "auto",       false},
        // CSS Scroll Snap 1's insets for scrolling a box into view: the
        // scroller's scroll-padding narrows the view it is shown in, the
        // target's scroll-margin widens what is shown. (The consumer's
        // scrollIntoView reads them.)
        {"scroll-behavior",       "auto",   false},
        {"scroll-snap-type",      "none",   false},
        {"scroll-snap-align",     "none",   false},
        {"scroll-snap-stop",      "normal", false},
        {"scroll-padding-top",    "auto",   false},
        {"scroll-padding-right",  "auto",   false},
        {"scroll-padding-bottom", "auto",   false},
        {"scroll-padding-left",   "auto",   false},
        {"scroll-margin-top",     "0",      false},
        {"scroll-margin-right",   "0",      false},
        {"scroll-margin-bottom",  "0",      false},
        {"scroll-margin-left",    "0",      false},
        {"object-fit",        "fill",       false},
        // CSS Images 3: how a scaled image is sampled, and whether a photo's
        // EXIF orientation turns it upright. Both inherit.
        {"image-rendering",   "auto",       true},
        {"image-orientation", "from-image", true},
        {"object-position",   "50% 50%",    false},
        {"resize",            "none",       false},
        {"user-select",       "auto",       false},
        {"will-change",       "auto",       false},
        // CSS View Transitions: the name an element takes part in one under,
        // the classes its ::view-transition pseudo-elements match, and which
        // group its own is in.
        {"view-transition-name",  "none",   false},
        {"view-transition-class", "none",   false},
        {"view-transition-group", "normal", false},
        {"contain",          "none",       false},
        {"content-visibility", "visible",   false},
        {"contain-intrinsic-width",  "none", false},
        {"contain-intrinsic-height", "none", false},

        // Container queries
        {"container-type",    "normal",     false},
        {"container-name",    "none",       false},

        // Anchor positioning (css/anchor.h, layout/anchor_place.cpp)
        {"anchor-name",       "none",       false},
        {"anchor-scope",      "none",       false},
        {"position-anchor",   "auto",       false},
        {"position-area",     "none",       false},
        {"position-try-fallbacks", "none",  false},
        {"position-try-order",     "normal", false},
        {"position-visibility",    "anchors-visible", false},

        // CSS Logical Properties L1 — these are resolved to physical properties
        // during shorthand expansion based on writing-mode/direction.
        // Registered here so they are recognized as valid properties.
        {"inline-size",       "auto",       false},
        {"block-size",        "auto",       false},
        {"min-inline-size",   "0",          false},
        {"min-block-size",    "0",          false},
        {"max-inline-size",   "none",       false},
        {"max-block-size",    "none",       false},
        {"contain-intrinsic-inline-size", "none", false},
        {"contain-intrinsic-block-size",  "none", false},
        {"margin-inline-start",  "0",       false},
        {"margin-inline-end",    "0",       false},
        {"margin-block-start",   "0",       false},
        {"margin-block-end",     "0",       false},
        {"padding-inline-start", "0",       false},
        {"padding-inline-end",   "0",       false},
        {"padding-block-start",  "0",       false},
        {"padding-block-end",    "0",       false},
        {"border-inline-start-width", "medium", false},
        {"border-inline-end-width",   "medium", false},
        {"border-block-start-width",  "medium", false},
        {"border-block-end-width",    "medium", false},
        {"border-inline-start-style", "none",   false},
        {"border-inline-end-style",   "none",   false},
        {"border-block-start-style",  "none",   false},
        {"border-block-end-style",    "none",   false},
        {"border-inline-start-color", "currentcolor", false},
        {"border-inline-end-color",   "currentcolor", false},
        {"border-block-start-color",  "currentcolor", false},
        {"border-block-end-color",    "currentcolor", false},
        {"inset-inline-start", "auto",      false},
        {"inset-inline-end",   "auto",      false},
        {"inset-block-start",  "auto",      false},
        {"inset-block-end",    "auto",      false},

        // SVG presentation properties. These are settable via CSS *and* as SVG
        // presentation attributes (fill="red"); the attribute is seeded as a
        // lowest-priority declaration in Cascade::resolve(). Most are inherited
        // in SVG so a `fill`/`stroke` on a <g> flows to its shape children.
        // `clip-path`, `opacity`, and `color` (drives currentColor) are already
        // registered above.
        {"fill",              "black",      true},
        {"fill-opacity",      "1",          true},
        {"fill-rule",         "nonzero",    true},
        {"stroke",            "none",       true},
        {"stroke-opacity",    "1",          true},
        {"stroke-width",      "1",          true},
        {"stroke-linecap",    "butt",       true},
        {"stroke-linejoin",   "miter",      true},
        {"stroke-miterlimit", "4",          true},
        {"stroke-dasharray",  "none",       true},
        {"stroke-dashoffset", "0",          true},
        {"clip-rule",         "nonzero",    true},
        {"paint-order",       "normal",     true},
        {"stop-color",        "black",      false},
        {"stop-opacity",      "1",          false},
        // SVG text: a text-anchor or dominant-baseline on <text> flows to its
        // <tspan>s; the other baseline properties are per-element.
        {"text-anchor",        "start",     true},
        {"dominant-baseline",  "auto",      true},
        {"alignment-baseline", "auto",      false},
        {"baseline-shift",     "baseline",  false},
        // SVG markers are inherited (a value on a <g> flows to descendant
        // shapes); each references a <marker> by url(#id) or is `none`.
        {"marker-start",       "none",      true},
        {"marker-mid",         "none",      true},
        {"marker-end",         "none",      true},
        // The rest a shape, a filter primitive or a drawing hint takes.
        {"vector-effect",      "none",      false},
        {"transform-box",      "view-box",  false},
        {"flood-color",        "black",     false},
        {"flood-opacity",      "1",         false},
        {"lighting-color",     "white",     false},
        {"color-interpolation", "srgb",     true},
        {"color-interpolation-filters", "linearrgb", true},
        {"shape-rendering",    "auto",      true},
        {"text-rendering",     "auto",      true},
        // SVG 2 geometry properties. A shape's attributes of these names are
        // not seeded (a path's `d` is long): who draws or reports the shape
        // reads the attribute where the style has none.
        {"cx",                 "0px",       false},
        {"cy",                 "0px",       false},
        {"r",                  "0px",       false},
        {"rx",                 "auto",      false},
        {"ry",                 "auto",      false},
        {"x",                  "0px",       false},
        {"y",                  "0px",       false},
        {"d",                  "none",      false},
    };
    return props;
}

namespace {

// Cached property lookup map, built once from knownProperties().
struct PropertyCache {
    std::unordered_map<std::string, const PropertyDef*, SvHash, SvEq> map;

    PropertyCache() {
        for (auto& p : knownProperties()) {
            map[p.name] = &p;
        }
    }

    const PropertyDef* find(std::string_view name) const {
        auto it = map.find(name);
        return it != map.end() ? it->second : nullptr;
    }
};

const PropertyCache& cache() {
    static const PropertyCache instance;
    return instance;
}

} // anonymous namespace

bool isInherited(std::string_view property) {
    auto* def = cache().find(property);
    return def ? def->inherited : false;
}

std::string initialValue(std::string_view property) {
    auto* def = cache().find(property);
    return def ? def->initialValue : std::string{};
}

const std::string& initialValueRef(std::string_view property) {
    static const std::string empty;
    auto* def = cache().find(property);
    return def ? def->initialValue : empty;
}

const std::unordered_set<std::string_view>& shorthandProperties() {
    // The overwhelming majority of declarations name a longhand that has no
    // branch in expandShorthand() and falls straight through to the identity
    // return — but only after splitValue() has tokenised the value and the
    // whole ladder of name comparisons has been walked and missed. This set
    // lets the expander (and the cascade, which then never calls it) skip all
    // of that. It is exactly the properties with a `property == "..."` branch
    // in expandShorthand(); keep the two in sync.
    static const std::unordered_set<std::string_view> kExpandable = {
        "all",
        "margin", "padding", "inset", "border-width", "border-style",
        "border-color", "border", "border-top", "border-right",
        "border-bottom", "border-left", "border-radius", "border-image",
        "flex", "flex-flow",
        "gap", "background", "font", "transition", "animation", "outline",
        "animation-range", "scroll-timeline", "view-timeline", "offset",
        "text-decoration",
        "list-style", "columns", "column-rule", "overflow", "container",
        "line-clamp", "marker",
        "grid", "grid-area", "grid-column", "grid-row", "grid-template",
        "place-content", "place-items", "place-self",
        // Logical properties (remapped to physical / logical longhands below).
        "block-size", "inline-size", "min-block-size", "min-inline-size",
        "max-block-size", "max-inline-size",
        "margin-block", "margin-block-start", "margin-block-end",
        "margin-inline", "margin-inline-start", "margin-inline-end",
        "padding-block", "padding-block-start", "padding-block-end",
        "padding-inline", "padding-inline-start", "padding-inline-end",
        "inset-block", "inset-block-start", "inset-block-end",
        "inset-inline", "inset-inline-start", "inset-inline-end",
        "border-block", "border-block-color", "border-block-style",
        "border-block-width", "border-block-start", "border-block-start-color",
        "border-block-start-style", "border-block-start-width",
        "border-block-end", "border-block-end-color", "border-block-end-style",
        "border-block-end-width",
        "border-inline", "border-inline-color", "border-inline-style",
        "border-inline-width", "border-inline-start",
        "border-inline-start-color", "border-inline-start-style",
        "border-inline-start-width", "border-inline-end",
        "border-inline-end-color", "border-inline-end-style",
        "border-inline-end-width",
        // The prefixed mask longhands, the names most pages still write.
        "-webkit-mask-image", "-webkit-mask-size", "-webkit-mask-position", "-webkit-mask-repeat",
        "-webkit-mask-origin", "-webkit-mask-clip", "-webkit-mask-composite",
        "corner-shape", "overscroll-behavior", "interest-delay", "mask-border",
        "contain-intrinsic-size", "contain-intrinsic-inline-size", "contain-intrinsic-block-size",
        "position-try",
        "mask", "-webkit-mask", "-webkit-text-stroke", "white-space", "text-wrap", "text-spacing",
        "text-box", "text-emphasis", "scroll-padding", "scroll-margin", "font-variant", "font-synthesis",
    };
    return kExpandable;
}

bool isShorthandProperty(std::string_view property) {
    return shorthandProperties().count(property) != 0 || !aliasedProperty(property).empty();
}

// `text-emphasis`: a style (none, words, or one quoted string) and a color,
// in either order. The words of the style are the ones it knows.
std::vector<ExpandedDecl> expandTextEmphasisShorthand(const std::string& value) {
    if (value == "inherit" || value == "initial" || value == "unset" || value == "revert" ||
        value == "revert-layer")
        return {{"text-emphasis-style", value}, {"text-emphasis-color", value}};
    std::string style, color;
    for (size_t i = 0; i < value.size();) {
        if (value[i] == ' ') { ++i; continue; }
        size_t e = i;
        int depth = 0;
        const char quote = value[i] == '"' || value[i] == '\'' ? value[i] : '\0';
        if (quote) {
            e = value.find(quote, i + 1);
            e = e == std::string::npos ? value.size() : e + 1;
        } else {
            for (; e < value.size() && (depth > 0 || value[e] != ' '); ++e) {
                if (value[e] == '(') ++depth;
                else if (value[e] == ')') --depth;
            }
        }
        const std::string tok = value.substr(i, e - i);
        i = e;
        const bool ofStyle = quote || tok == "none" || tok == "filled" || tok == "open" ||
                             tok == "dot" || tok == "circle" || tok == "double-circle" ||
                             tok == "triangle" || tok == "sesame";
        std::string& to = ofStyle ? style : color;
        if (!to.empty()) to += ' ';
        to += tok;
    }
    return {{"text-emphasis-style", style.empty() ? "none" : style},
            {"text-emphasis-color", color.empty() ? "currentcolor" : color}};
}

// `animation` (CSS Animations 1 §3.1): comma-separated layers, each
//   <time> || <easing-function> || <time> || <iteration-count> ||
//   <direction> || <fill-mode> || <play-state> || [ none | <keyframes-name> ]
// The first time is the duration, the second the delay; a keyword is taken
// by the first longhand it fits, so the name is whatever is left. Tokens are
// split at spaces and commas OUTSIDE parentheses, so cubic-bezier(0.4, 0,
// 0.2, 1) and steps(4, end) stay one easing token.
std::vector<ExpandedDecl> expandAnimationShorthand(const std::string& value) {
    static const char* kLonghands[] = {
        "animation-name", "animation-duration", "animation-timing-function",
        "animation-delay", "animation-iteration-count", "animation-direction",
        "animation-fill-mode", "animation-play-state",
    };
    // What the shorthand resets and cannot set (Scroll-driven Animations 1, CSS
    // Animations 2).
    static const char* kReset[] = {"animation-timeline", "animation-range-start", "animation-range-end",
                                   "animation-composition"};
    std::vector<ExpandedDecl> out;
    out.push_back({"animation", value});

    std::string v = value;
    while (!v.empty() && std::isspace(static_cast<unsigned char>(v.front()))) v.erase(v.begin());
    while (!v.empty() && std::isspace(static_cast<unsigned char>(v.back()))) v.pop_back();
    std::string lower = v;
    for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (lower == "inherit" || lower == "initial" || lower == "unset" || lower == "revert" ||
        lower == "revert-layer") {
        for (const char* p : kLonghands) out.push_back({p, lower});
        for (const char* p : kReset) out.push_back({p, lower});
        return out;
    }

    // Layers, each a list of tokens.
    std::vector<std::vector<std::string>> layers(1);
    std::string tok;
    int depth = 0;
    auto flush = [&] {
        if (!tok.empty()) layers.back().push_back(tok);
        tok.clear();
    };
    for (char c : v) {
        if (c == '(') ++depth;
        else if (c == ')') --depth;
        if (depth == 0 && c == ',') { flush(); layers.emplace_back(); continue; }
        if (depth == 0 && std::isspace(static_cast<unsigned char>(c))) { flush(); continue; }
        tok += c;
    }
    flush();

    auto isTime = [](const std::string& t) {
        if (t == "auto") return true;  // the length of the animation's timeline
        char* end = nullptr;
        std::strtod(t.c_str(), &end);
        if (end == t.c_str()) return false;
        std::string unit(end);
        for (char& c : unit) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return unit == "s" || unit == "ms";
    };
    auto isNumber = [](const std::string& t) {
        char* end = nullptr;
        std::strtod(t.c_str(), &end);
        return end != t.c_str() && *end == '\0';
    };
    auto isEasing = [](const std::string& l) {
        return l == "linear" || l == "ease" || l == "ease-in" || l == "ease-out" ||
               l == "ease-in-out" || l == "step-start" || l == "step-end" ||
               l.rfind("cubic-bezier(", 0) == 0 || l.rfind("steps(", 0) == 0 ||
               l.rfind("linear(", 0) == 0;
    };

    std::string lists[8];
    for (size_t li = 0; li < layers.size(); ++li) {
        std::string name = "none", duration = "0s", easing = "ease", delay = "0s",
                    iter = "1", direction = "normal", fill = "none", play = "running";
        bool haveDuration = false, haveDelay = false, haveEasing = false, haveIter = false,
             haveDirection = false, haveFill = false, havePlay = false, haveName = false;
        for (const std::string& t : layers[li]) {
            std::string l = t;
            for (char& c : l) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (isTime(t)) {
                if (!haveDuration) { duration = l; haveDuration = true; }
                else if (!haveDelay) { delay = l; haveDelay = true; }
            } else if (!haveEasing && isEasing(l)) {
                easing = l; haveEasing = true;
            } else if (!haveIter && (l == "infinite" || isNumber(t))) {
                iter = l; haveIter = true;
            } else if (!haveDirection && (l == "normal" || l == "reverse" || l == "alternate" ||
                                          l == "alternate-reverse")) {
                direction = l; haveDirection = true;
            } else if (!haveFill && (l == "none" || l == "forwards" || l == "backwards" ||
                                     l == "both")) {
                fill = l; haveFill = true;
            } else if (!havePlay && (l == "running" || l == "paused")) {
                play = l; havePlay = true;
            } else if (!haveName) {
                name = t; haveName = true;  // keyframes names keep their case
            }
        }
        const std::string vals[8] = {name, duration, easing, delay, iter, direction, fill, play};
        for (int k = 0; k < 8; ++k) {
            if (li) lists[k] += ", ";
            lists[k] += vals[k];
        }
    }
    for (int k = 0; k < 8; ++k) out.push_back({kLonghands[k], lists[k]});
    for (const char* p : kReset) out.push_back({p, initialValue(p)});
    return out;
}

// transition: the full value (for getComputedStyle().transition) plus the five
// longhands, each a comma list with one entry per transition. Expanding here is
// what lets a later longhand (transition-behavior: allow-discrete after a
// `transition`) override the shorthand's reset in cascade order.
std::vector<ExpandedDecl> expandTransitionShorthand(const std::string& value) {
    static const char* kLonghands[] = {
        "transition-property", "transition-duration", "transition-timing-function",
        "transition-delay", "transition-behavior",
    };
    std::vector<ExpandedDecl> out;
    out.push_back({"transition", value});

    std::string v = value;
    while (!v.empty() && std::isspace(static_cast<unsigned char>(v.front()))) v.erase(v.begin());
    while (!v.empty() && std::isspace(static_cast<unsigned char>(v.back()))) v.pop_back();
    std::string lower = v;
    for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (lower == "inherit" || lower == "initial" || lower == "unset" || lower == "revert" ||
        lower == "revert-layer") {
        for (const char* p : kLonghands) out.push_back({p, lower});
        return out;
    }

    std::vector<std::vector<std::string>> items(1);
    std::string tok;
    int depth = 0;
    auto flush = [&] {
        if (!tok.empty()) items.back().push_back(tok);
        tok.clear();
    };
    for (char c : v) {
        if (c == '(') ++depth;
        else if (c == ')') --depth;
        if (depth == 0 && c == ',') { flush(); items.emplace_back(); continue; }
        if (depth == 0 && std::isspace(static_cast<unsigned char>(c))) { flush(); continue; }
        tok += c;
    }
    flush();

    auto isTime = [](const std::string& t) {
        char* end = nullptr;
        std::strtod(t.c_str(), &end);
        if (end == t.c_str()) return false;
        std::string unit(end);
        for (char& c : unit) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return unit == "s" || unit == "ms";
    };
    auto isEasing = [](const std::string& l) {
        return l == "linear" || l == "ease" || l == "ease-in" || l == "ease-out" ||
               l == "ease-in-out" || l == "step-start" || l == "step-end" ||
               l.rfind("cubic-bezier(", 0) == 0 || l.rfind("steps(", 0) == 0 ||
               l.rfind("linear(", 0) == 0;
    };

    std::string lists[5];
    for (size_t i = 0; i < items.size(); ++i) {
        std::string prop = "all", duration = "0s", easing = "ease", delay = "0s",
                    behavior = "normal";
        bool haveDuration = false, haveDelay = false, haveEasing = false,
             haveProp = false, haveBehavior = false;
        for (const std::string& t : items[i]) {
            std::string l = t;
            for (char& c : l) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (isTime(t)) {
                if (!haveDuration) { duration = l; haveDuration = true; }
                else if (!haveDelay) { delay = l; haveDelay = true; }
            } else if (!haveEasing && isEasing(l)) {
                easing = l; haveEasing = true;
            } else if (!haveBehavior && (l == "normal" || l == "allow-discrete")) {
                behavior = l; haveBehavior = true;
            } else if (!haveProp) {
                prop = l; haveProp = true;
            }
        }
        const std::string vals[5] = {prop, duration, easing, delay, behavior};
        for (int k = 0; k < 5; ++k) {
            if (i) lists[k] += ", ";
            lists[k] += vals[k];
        }
    }
    for (int k = 0; k < 5; ++k) out.push_back({kLonghands[k], lists[k]});
    return out;
}

} // namespace htmlayout::css
