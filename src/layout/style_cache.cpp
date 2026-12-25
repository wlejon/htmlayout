#include "layout/style_cache.h"
#include "css/font_features.h"
#include "css/properties.h"
#include "layout/flow_axes.h"
#include "layout/style_util.h"
#include <unordered_map>

namespace htmlayout::layout {

namespace {

// name -> Prop. Consulted only when building a node's cache — once per property
// the node's style actually holds, per pass — never when reading one.
const std::unordered_map<std::string_view, Prop>& propIndex() {
    static const std::unordered_map<std::string_view, Prop> m = [] {
        std::unordered_map<std::string_view, Prop> t;
        t.reserve(kPropCount * 2);
        for (size_t i = 0; i < kPropCount; i++) t.emplace(kPropNames[i], Prop(i));
        return t;
    }();
    return m;
}

// Prop -> its initial value, resolved once. These strings outlive every node, so
// a slot for a property the cascade did not set can point straight at one and a
// miss becomes as cheap as a hit.
const std::array<std::string, kPropCount>& initialValues() {
    static const std::array<std::string, kPropCount> v = [] {
        std::array<std::string, kPropCount> t;
        for (size_t i = 0; i < kPropCount; i++)
            t[i] = css::initialValueRef(kPropNames[i]);
        return t;
    }();
    return v;
}

// Single-threaded, one tree at a time — the same reasoning as g_layoutPass, which
// this is read alongside. See styleVal() in the header for why a cache is trusted
// only inside the pass that built it.
bool g_passActive = false;

} // namespace

const Prop* g_flowProps = nullptr;

bool styleCachePassActive() { return g_passActive; }
void beginStyleCachePass() { g_passActive = true; }
void endStyleCachePass() { g_passActive = false; }

// `display: -webkit-inline-box` is the inline-level counterpart of
// -webkit-box, which layout treats as a block container that establishes a
// BFC; so to layout it is an inline-block. Every display read comes through
// styleVal(), so mapping it here covers all of them. The consumer's
// ComputedStyle keeps the authored value (line_clamp.cpp reads it there to
// recognise the legacy -webkit-line-clamp box). `math` is inline-level too; a
// `block math` is a block. A `ruby` is an inline box and its `ruby-text` an
// atomic inline that ruby.cpp places.
static const std::string* layoutDisplay(const std::string* v) {
    static const std::string kInlineBlock = "inline-block", kInline = "inline";
    if (*v == "ruby") return &kInline;
    return *v == "-webkit-inline-box" || *v == "math" || *v == "inline math" || *v == "ruby-text" ? &kInlineBlock : v;
}

// An inline box whose lines go another way than its parent's is an inline-block
// (CSS Writing Modes §3.1).
static const std::string* displayInFlow(const LayoutNode* node, const std::string* v) {
    static const std::string kInlineBlock = "inline-block";
    return *v == "inline" && !node->isTextNode() && breaksFlow(node) ? &kInlineBlock : v;
}

const std::string& styleValLive(const LayoutNode* node, Prop p) {
    // A dirty node is one this pass is going to lay out, so beginLayoutNode()
    // is going to project its style anyway: project it now, at the first read,
    // and serve this read and the rest from the array. Where that matters is a
    // subtree laid out for the first time — a flex container reads flex-grow,
    // flex-basis, margins and min sizes off every item before it lays the item
    // out, and a fresh row of five columns paid ~40 hashed reads an element for
    // it. A clean node is only glanced at (the reasoning in style_cache.h) and
    // stays on the live map. Text nodes are never laid out on their own and
    // keep their dirty flag, so they are left out.
    if (g_passActive && !node->isTextNode()) {
        if (node->box.dirty) {
            buildStyleCache(node);
            return *node->styleCache->slot[size_t(p)];
        }
        // Clean nodes touched only a few times in a pass (e.g., hit-bounds walk
        // reading `overflow`) stay on the live map. Once a clean node is read
        // repeatedly in the same pass (e.g., clean grid/flex items queried for
        // ~20 sizing/placement properties), project its style cache for the
        // rest of the pass so the remaining lookups are O(1) array indexing.
        const uint32_t pass = currentLayoutPass();
        if (node->styleLivePass != pass) {
            node->styleLivePass = pass;
            node->styleLiveReads = 1;
        } else if (++node->styleLiveReads >= 5) {
            buildStyleCache(node);
            return *node->styleCache->slot[size_t(p)];
        }
    }
#ifdef HTMLAYOUT_STYLE_PROFILE
    const std::string& v = styleVal(node->computedStyle(), kPropNames[size_t(p)]);
    return p == Prop::Display ? *layoutDisplay(&v) : v;
#else
    layoutStatsMut().styleLookups++;
    const auto& cs = node->computedStyle();
    auto it = cs.find(kPropNames[size_t(p)]);
    if (it != cs.end()) {
        if (p != Prop::Display) return it->second;
        const std::string* v = layoutDisplay(&it->second);
        return !g_passActive || flowsInUse() ? *displayInFlow(node, v) : *v;
    }
    layoutStatsMut().styleMisses++;
    const std::string* v = &initialValues()[size_t(p)];
    return p == Prop::Display && (!g_passActive || flowsInUse()) ? *displayInFlow(node, v) : *v;
#endif
}

void buildStyleCache(const LayoutNode* node) {
    if (!g_passActive) return;  // nothing outside a pass may trust a cache anyway
    // Already projected this pass (a first read of a dirty node got here before
    // beginLayoutNode did): a style cannot change while a pass runs.
    if (node->styleCachePass == currentLayoutPass() && node->styleCache) return;

    auto& cache = node->styleCache;
    if (!cache) cache = std::make_unique<NodeStyleCache>();

    // Every slot starts at its property's initial value, so a property the cascade
    // never set costs a read exactly what a set one does. That is what removes the
    // miss path — and 72% of layout's reads were misses, each paying a failed probe
    // and then a second hash lookup in the property registry to find this value.
    static const auto initial = [] {
        decltype(NodeStyleCache::slot) t{};
        for (size_t i = 0; i < kPropCount; i++) t[i] = &initialValues()[i];
        return t;
    }();
    cache->slot = initial;

    // Then point the ones it did set at the live value. This is the only hashing
    // this node's style costs for the entire pass: once per property it actually
    // holds (a mean of 17), against the ~250 reads layout is about to make of it.
    const auto& cs = node->computedStyle();
    const auto& index = propIndex();
    for (const auto& [name, value] : cs) {
        auto it = index.find(std::string_view(name));
        if (it != index.end()) cache->slot[size_t(it->second)] = &value;
    }
    auto& disp = cache->slot[size_t(Prop::Display)];
    disp = layoutDisplay(disp);
    if (const std::string& mode = *cache->slot[size_t(Prop::WritingMode)]; !mode.empty() && mode[0] != 'h') noteFlow();
    if (flowsInUse()) disp = displayInFlow(node, disp);

    node->styleCachePass = currentLayoutPass();
}

std::string_view fontFeaturesOf(const LayoutNode* node) {
    if (!node) return {};
    css::FontVariants variants(styleVal(node, Prop::FontVariantNumeric));
    variants.ligatures = styleVal(node, Prop::FontVariantLigatures);
    variants.caps = styleVal(node, Prop::FontVariantCaps);
    variants.eastAsian = styleVal(node, Prop::FontVariantEastAsian);
    variants.position = styleVal(node, Prop::FontVariantPosition);
    variants.alternates = styleVal(node, Prop::FontVariantAlternates);
    variants.synthesisWeight = styleVal(node, Prop::FontSynthesisWeight);
    variants.synthesisStyle = styleVal(node, Prop::FontSynthesisStyle);
    variants.synthesisSmallCaps = styleVal(node, Prop::FontSynthesisSmallCaps);
    variants.stretch = styleVal(node, Prop::FontStretch);
    variants.opticalSizing = styleVal(node, Prop::FontOpticalSizing);
    variants.variations = styleVal(node, Prop::FontVariationSettings);
    variants.sizeAdjust = styleVal(node, Prop::FontSizeAdjust);
    variants.palette = styleVal(node, Prop::FontPalette);
    variants.style = styleVal(node, Prop::FontStyle);
    return css::internFontFeatures(variants,
                                   styleVal(node, Prop::FontFeatureSettings),
                                   styleVal(node, Prop::FontKerning),
                                   styleVal(node, Prop::TabSize),
                                   styleVal(node, Prop::MathDepth),
                                   css::cjkSpacing(styleVal(node, Prop::TextAutospace),
                                                   styleVal(node, Prop::TextSpacingTrim)));
}

} // namespace htmlayout::layout
