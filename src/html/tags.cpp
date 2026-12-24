#include "html/tags.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <string>
#include <unordered_map>

namespace htmlayout::html {

namespace {

constexpr std::string_view kNames[] = {
    "",
#define X(id, name, kinds) name,
    HTMLAYOUT_HTML_TAGS(X)
#undef X
};
constexpr uint8_t kKinds[] = {
    0,
#define X(id, name, kinds) kinds,
    HTMLAYOUT_HTML_TAGS(X)
#undef X
};

// Names whose only difference is case: looked up by the lower-case one.
constexpr std::string_view kSvgElements[] = {
    "altGlyph", "altGlyphDef", "altGlyphItem", "animateColor", "animateMotion", "animateTransform", "clipPath",
    "feBlend", "feColorMatrix", "feComponentTransfer", "feComposite", "feConvolveMatrix", "feDiffuseLighting",
    "feDisplacementMap", "feDistantLight", "feDropShadow", "feFlood", "feFuncA", "feFuncB", "feFuncG", "feFuncR",
    "feGaussianBlur", "feImage", "feMerge", "feMergeNode", "feMorphology", "feOffset", "fePointLight",
    "feSpecularLighting", "feSpotLight", "feTile", "feTurbulence", "foreignObject", "glyphRef", "linearGradient",
    "radialGradient", "textPath",
};
constexpr std::string_view kSvgAttributes[] = {
    "attributeName", "attributeType", "baseFrequency", "baseProfile", "calcMode", "clipPathUnits", "diffuseConstant",
    "edgeMode", "filterUnits", "glyphRef", "gradientTransform", "gradientUnits", "kernelMatrix", "kernelUnitLength",
    "keyPoints", "keySplines", "keyTimes", "lengthAdjust", "limitingConeAngle", "markerHeight", "markerUnits",
    "markerWidth", "maskContentUnits", "maskUnits", "numOctaves", "pathLength", "patternContentUnits",
    "patternTransform", "patternUnits", "pointsAtX", "pointsAtY", "pointsAtZ", "preserveAlpha",
    "preserveAspectRatio", "primitiveUnits", "refX", "refY", "repeatCount", "repeatDur", "requiredExtensions",
    "requiredFeatures", "specularConstant", "specularExponent", "spreadMethod", "startOffset", "stdDeviation",
    "stitchTiles", "surfaceScale", "systemLanguage", "tableValues", "targetX", "targetY", "textLength", "viewBox",
    "viewTarget", "xChannelSelector", "yChannelSelector", "zoomAndPan",
};

using CaseMap = std::unordered_map<std::string, std::string_view>;

template <size_t N>
CaseMap caseMap(const std::string_view (&names)[N]) {
    CaseMap map;
    for (std::string_view name : names) {
        std::string lower(name);
        for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        map.emplace(std::move(lower), name);
    }
    return map;
}

std::string_view adjusted(const CaseMap& map, std::string_view name) {
    const auto it = map.find(std::string(name));
    return it == map.end() ? name : it->second;
}

}  // namespace

Tag tagOf(std::string_view name) {
    static const std::unordered_map<std::string_view, Tag> map = [] {
        std::unordered_map<std::string_view, Tag> m;
        for (size_t i = 1; i < std::size(kNames); ++i) m.emplace(kNames[i], static_cast<Tag>(i));
        return m;
    }();
    const auto it = map.find(name);
    return it == map.end() ? Tag::Unknown : it->second;
}

std::string_view tagName(Tag tag) { return kNames[static_cast<size_t>(tag)]; }
uint8_t tagKinds(Tag tag) { return kKinds[static_cast<size_t>(tag)]; }

std::string_view svgElementName(std::string_view name) {
    static const CaseMap map = caseMap(kSvgElements);
    return adjusted(map, name);
}

std::string_view svgAttributeName(std::string_view name) {
    static const CaseMap map = caseMap(kSvgAttributes);
    return adjusted(map, name);
}

}  // namespace htmlayout::html
