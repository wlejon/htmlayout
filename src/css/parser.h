#pragma once
#include "css/at_rules.h"
#include "css/check.h"
#include "css/font_face.h"
#include "css/font_rules.h"
#include "css/tokenizer.h"
#include <string>
#include <vector>
#include <memory>

namespace htmlayout::css {

class ContainerCondition;  // css/container_query.h

// A single CSS declaration: property: value
struct Declaration {
    std::string property;   // e.g. "color", "margin-left"
    std::string value;      // e.g. "red", "10px"
    bool important = false;
    // What is wrong with it. One with a BadValue takes no part in the cascade
    // (CSS Syntax 3 §9: it is ignored); it is kept to be told of.
    DeclarationProblem problem = DeclarationProblem::None;
    uint32_t line = 0;      // in the text it was parsed from, from 1; 0: not parsed
};

// A CSS selector + its declarations
// Nested style rules (css-nesting-1) are desugared by the parser into flat
// rules whose selector has `&` resolved, so a Rule never nests.
struct Rule {
    std::string selector;               // raw selector text
    std::vector<Declaration> declarations;
    // Position in the sheet's source order across rules, @media blocks, and
    // @layer blocks. Nesting can place a conditional rule (say, a nested
    // @media) between two plain rules, so the cascade orders by this rather
    // than by which list a rule sits in. 0 for rules not built by parse().
    size_t sourcePos = 0;
    // Inside an @starting-style block (CSS Transitions 2 §3.1), at any depth
    // or nested in a style rule. Such a rule applies only when the cascade
    // resolves an element's starting style (Cascade::resolve's startingStyle
    // argument), the style a transition runs from when the element has no
    // before-change style: its first style, or its first after display:none.
    bool startingStyle = false;
    // The @scope the rule sits in; null when it is in none.
    std::shared_ptr<const ScopeLimits> limits;
};

// A @media block: condition + contained rules
struct MediaBlock {
    std::string condition;          // e.g. "(min-width: 768px)"
    std::vector<Rule> rules;
    // Enclosing conditions that must also match: an @media nested inside
    // another @media, or inside a style rule that sits in an @media.
    std::vector<std::string> andConditions;
};

// A @layer block: named cascade layer with contained rules. Every anonymous
// layer (`@layer { }`, `@import ... layer`) is a distinct layer (css-cascade-5
// §6.4.2), so the parser names each one with a fresh segment from
// newAnonymousLayerName(): unique across every sheet parsed in the process,
// and never equal to an author name.
struct LayerBlock {
    std::string name;               // e.g. "reset", "base.utilities"
    std::vector<Rule> rules;
    std::vector<MediaBlock> mediaBlocks;
};

// One container query: `[name] <condition>`.
struct ContainerQuery {
    std::string name;               // container name (empty = any container)
    std::string condition;          // e.g. "(min-width: 400px)"
    // `condition` parsed (css/container_query.h). Null = not a valid query,
    // which never matches, or a query built by hand (the cascade parses it).
    std::shared_ptr<const ContainerCondition> parsed;
};

// A @container block: container query with contained rules
struct ContainerBlock {
    std::string name;               // container name (empty = any container)
    std::string condition;           // e.g. "(min-width: 400px)"
    std::shared_ptr<const ContainerCondition> parsed;  // as ContainerQuery::parsed
    std::vector<Rule> rules;
    // @media conditions that must also match: the block sits inside @media,
    // or holds an @media nested in the container query.
    std::vector<std::string> mediaConditions;
    // Enclosing @container queries, outermost first, that must also match: a
    // container query nested in another. Each finds its own query container
    // (css-contain-3 §2.2).
    std::vector<ContainerQuery> enclosing;
    // The cascade layer the rules belong to: the block sits inside @layer,
    // or holds an @layer. `layer` is the qualified name (an anonymous
    // layer's segment comes from newAnonymousLayerName()).
    bool layered = false;
    std::string layer;
};

// An @import rule: url + optional media/layer qualifiers
struct ImportRule {
    std::string url;
    std::string mediaCondition;  // e.g. "print", "(max-width: 600px)", or empty
    std::string layer;           // e.g. "reset"; an anonymous layer's generated name
    bool layered = false;        // `layer` or `layer(name)` was given
};

// A @keyframes rule: a single keyframe stop (e.g. "0%", "50%", "from", "to")
struct KeyframeStop {
    float offset;  // 0.0–1.0 (from=0, to=1)
    std::vector<Declaration> declarations;
    std::string range = {};  // the timeline range `offset` is a part of ("entry"), or empty
};

// A @keyframes block: named animation with keyframe stops
struct KeyframeBlock {
    std::string name;
    std::vector<KeyframeStop> stops;
};

// A @font-face rule: declares a face of a custom font family
struct FontFaceRule : FontFaceDescriptors {
    std::string family;       // font-family name
    std::string src;          // url(...) source: the first of `sources`
    // Every url() of the src list a loader can use, in order: a loader that
    // cannot read one goes on to the next (CSS Fonts 4 §4.3).
    std::vector<std::string> sources;
    // URL of the stylesheet that declared the rule; `src` is relative to it
    // (CSS Values 4 §4.5.1). Copied from Stylesheet::baseUrl when the sheet
    // is added to a cascade; empty means the document's base.
    std::string baseUrl;
};

// A @position-try rule: a named position option (css/anchor.h). It applies
// while every @media condition round it matches.
struct PositionTryRule {
    std::string name;  // with its dashes
    std::vector<Declaration> declarations;
    std::vector<std::string> mediaConditions;
};

// A parsed stylesheet
struct Stylesheet {
    std::vector<PositionTryRule> positionTries;
    std::vector<PropertyRule> properties;
    std::vector<FunctionRule> functions;
    std::vector<ImportRule> imports;
    std::vector<Rule> rules;
    std::vector<MediaBlock> mediaBlocks;
    std::vector<LayerBlock> layerBlocks;
    std::vector<ContainerBlock> containerBlocks;
    std::vector<KeyframeBlock> keyframes;
    std::vector<FontFaceRule> fontFaces;
    std::vector<FontPaletteRule> fontPalettes;
    std::vector<FontFeatureValuesRule> fontFeatureValues;
    std::vector<std::string> layerOrder;  // declared layer ordering from @layer statements
    SelectorNamespaces namespaces;        // what @namespace declares, for its selectors
    // Where the sheet came from: relative URLs in it (@import, @font-face
    // src) resolve against this. parse() leaves it empty — the consumer sets
    // it (a linked sheet's own URL or directory); empty means the document.
    std::string baseUrl;
    // What to call the sheet, and the line of that file its text starts on (a
    // <style>'s is in its page): for telling where a declaration is. The
    // consumer sets them; an @import's are filled in when it is added.
    std::string file;
    uint32_t firstLine = 1;
};

// Media query evaluation context — consumers set this to describe the viewport
struct MediaContext {
    float viewportWidth = 0;
    float viewportHeight = 0;
    std::string mediaType = "screen"; // "screen", "print", "all"
    std::string colorScheme = "light"; // "light" or "dark" — (prefers-color-scheme)
    float resolution = 1.0f;           // device pixels per CSS px, in dppx — (resolution)
    bool reducedMotion = false;        // the viewer asks for less motion — (prefers-reduced-motion)
    std::string contrast = "no-preference"; // "more", "less", "custom" — (prefers-contrast)
    bool forcedColors = false;         // the viewer's palette replaces the page's — (forced-colors)
    bool reducedTransparency = false;  // (prefers-reduced-transparency)
    float deviceWidth = 0;             // the screen's, in CSS px; 0: the viewport's — (device-width)
    float deviceHeight = 0;
    std::string pointer = "fine";      // the main one: "none", "coarse", "fine" — (pointer)
    bool hover = true;                 // it can rest over a thing — (hover)
    bool touch = false;                // there is a touch screen too — (any-pointer: coarse)
    std::string displayMode = "browser";
    std::string colorGamut = "srgb";   // "srgb", "p3", "rec2020"
    bool highDynamicRange = false;     // (dynamic-range: high)
};

// Evaluate whether a @media condition string matches the given context
bool evaluateMediaQuery(const std::string& condition, const MediaContext& ctx);

// Parse a CSS string into a Stylesheet
Stylesheet parse(const std::string& css);

// A fresh name segment for an anonymous cascade layer. It starts with a NUL
// byte, which no author layer name can hold (the tokenizer maps U+0000 and
// `\0` to U+FFFD), and holds no '.', so it qualifies like any other segment.
std::string newAnonymousLayerName();

// Parse an inline style string into declarations
std::vector<Declaration> parseInlineStyle(const std::string& style);

// CSS.supports(): the same probes @supports runs. supportsCondition takes a
// <supports-condition> ("(display: grid) and (not (color: nonsense))"; a bare
// declaration without parens is accepted too, as CSS.supports(text) does);
// supportsDeclaration asks about one `property: value` pair.
bool supportsCondition(const std::string& condition);
bool supportsDeclaration(const std::string& property, const std::string& value);

} // namespace htmlayout::css
