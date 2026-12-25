// The shorthands of painting: `background`, `mask` and its prefixed names,
// `corner-shape`; and `overscroll-behavior`, `interest-delay` and
// `contain-intrinsic-size`.

#include "css/math_functions.h"
#include "css/shorthand_internal.h"
#include "css/value_functions.h"

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>
#include <vector>

namespace htmlayout::css {

namespace {

std::string lowered(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

bool isWide(std::string_view l) {
    return l == "inherit" || l == "initial" || l == "unset" || l == "revert" || l == "revert-layer";
}

void append(std::string& to, std::string_view tok) {
    if (!to.empty()) to += ' ';
    to += tok;
}

// The words of a layer. The '/' between position and size may be written
// without spaces around it, and is a word of its own.
std::vector<std::string_view> layerWords(std::string_view layer) {
    std::vector<std::string_view> out;
    for (const std::string_view word : topLevelParts(layer, ' ')) {
        const auto parts = topLevelParts(word, '/');
        for (size_t i = 0; i < parts.size(); ++i) {
            if (i) out.push_back("/");
            if (!parts[i].empty()) out.push_back(parts[i]);
        }
    }
    return out;
}

bool isImage(const std::string& l) {
    if (l == "none") return true;
    const size_t open = l.find('(');
    if (open == std::string::npos) return false;
    const std::string_view name = std::string_view(l).substr(0, open);
    return name == "url" || name == "image" || name == "image-set" || name == "cross-fade" ||
           (name.ends_with("-gradient") && name[0] != '-');
}

bool isLengthOrPercent(std::string_view t) {
    const char c = t[0];
    if (c == '-' || c == '+' || c == '.' || std::isdigit(static_cast<unsigned char>(c))) return true;
    const size_t open = t.find('(');
    return open != std::string_view::npos && isMathFunctionName(lowered(t.substr(0, open)));
}

struct Layer {
    std::string image, position, size, repeat, origin, clip, color, composite, mode;
};

Layer parseLayer(std::string_view text, bool mask) {
    Layer out;
    bool sawSlash = false;
    for (const std::string_view t : layerWords(text)) {
        const std::string l = lowered(t);
        if (l == "/") {
            sawSlash = true;
        } else if (isImage(l)) {
            out.image = l == "none" ? l : std::string(t);
        } else if (l == "repeat" || l == "no-repeat" || l == "repeat-x" || l == "repeat-y" || l == "space" || l == "round") {
            append(out.repeat, l);
        } else if (l == "border-box" || l == "padding-box" || l == "content-box") {
            // The first box is the origin and the clip, a second the clip.
            if (out.origin.empty()) out.origin = l;
            else out.clip = l;
        } else if ((!mask && (l == "text" || l == "border-area")) || (mask && l == "no-clip")) {
            out.clip = l;
        } else if (mask && (l == "add" || l == "subtract" || l == "intersect" || l == "exclude")) {
            out.composite = l;
        } else if (mask && (l == "alpha" || l == "luminance" || l == "match-source")) {
            out.mode = l;
        } else if (l == "fixed" || l == "scroll" || l == "local") {
            // background-attachment is not carried by the shorthand.
        } else if (sawSlash && (l == "auto" || l == "cover" || l == "contain" || isLengthOrPercent(l))) {
            append(out.size, t);
        } else if (l == "left" || l == "right" || l == "top" || l == "bottom" || l == "center" || isLengthOrPercent(l)) {
            append(out.position, t);
        } else {
            append(out.color, t);
        }
    }
    if (out.clip.empty()) out.clip = out.origin.empty() ? "border-box" : out.origin;
    if (out.origin.empty()) out.origin = mask ? "border-box" : "padding-box";
    if (out.image.empty()) out.image = "none";
    if (out.position.empty()) out.position = "0% 0%";
    if (out.size.empty()) out.size = "auto";
    if (out.repeat.empty()) out.repeat = "repeat";
    if (out.composite.empty()) out.composite = "add";
    if (out.mode.empty()) out.mode = "match-source";
    return out;
}

std::string joined(const std::vector<Layer>& layers, std::string Layer::*field) {
    std::string out;
    for (const Layer& l : layers) {
        if (!out.empty()) out += ", ";
        out += l.*field;
    }
    return out;
}

std::vector<Layer> parseLayers(std::string value, bool mask) {
    for (char& c : value)
        if (std::isspace(static_cast<unsigned char>(c))) c = ' ';
    std::vector<Layer> out;
    for (const std::string_view layer : topLevelParts(value, ',')) out.push_back(parseLayer(layer, mask));
    return out;
}

// `mask` itself is kept as written: an SVG element's mask is that reference
// (url(#m)), which is no image, so it sets no mask-image.
std::vector<ExpandedDecl> expandMask(const std::string& value) {
    static constexpr std::string_view kLonghands[] = {"mask-image", "mask-position", "mask-size", "mask-repeat",
                                                      "mask-origin", "mask-clip", "mask-composite", "mask-mode"};
    std::vector<ExpandedDecl> out = {{"mask", value}};
    const std::string_view v = trimmed(value);
    if (const std::string wide = lowered(v); isWide(wide)) {
        for (const std::string_view n : kLonghands) out.push_back({std::string(n), wide});
        return out;
    }
    const std::vector<Layer> layers = parseLayers(value, true);
    const bool fragment = v.starts_with("url(#") || v.starts_with("url('#") || v.starts_with("url(\"#");
    if (!fragment) out.push_back({"mask-image", joined(layers, &Layer::image)});
    out.push_back({"mask-position", joined(layers, &Layer::position)});
    out.push_back({"mask-size", joined(layers, &Layer::size)});
    out.push_back({"mask-repeat", joined(layers, &Layer::repeat)});
    out.push_back({"mask-origin", joined(layers, &Layer::origin)});
    out.push_back({"mask-clip", joined(layers, &Layer::clip)});
    out.push_back({"mask-composite", joined(layers, &Layer::composite)});
    out.push_back({"mask-mode", joined(layers, &Layer::mode)});
    return out;
}

// -webkit-mask-composite says what mask-composite does in Porter-Duff's words.
std::string compositeOf(const std::string& value) {
    std::string out;
    for (const std::string_view part : topLevelParts(value, ',')) {
        const std::string l = lowered(part);
        if (!out.empty()) out += ", ";
        out += l == "source-over" ? "add" : l == "source-out" ? "subtract" : l == "source-in" ? "intersect" : l == "xor" ? "exclude" : l;
    }
    return out;
}

}  // namespace

std::vector<ExpandedDecl> expandBackgroundShorthand(const std::string& value) {
    static constexpr std::string_view kLonghands[] = {"background-color", "background-image", "background-position",
                                                      "background-size", "background-repeat", "background-clip",
                                                      "background-origin"};
    std::vector<ExpandedDecl> out;
    if (const std::string wide = lowered(trimmed(value)); isWide(wide)) {
        for (const std::string_view n : kLonghands) out.push_back({std::string(n), wide});
        return out;
    }
    const std::vector<Layer> layers = parseLayers(value, false);
    // Only the last layer may have the colour.
    out.push_back({"background-color", layers.back().color.empty() ? "transparent" : layers.back().color});
    out.push_back({"background-image", joined(layers, &Layer::image)});
    out.push_back({"background-position", joined(layers, &Layer::position)});
    out.push_back({"background-size", joined(layers, &Layer::size)});
    out.push_back({"background-repeat", joined(layers, &Layer::repeat)});
    out.push_back({"background-clip", joined(layers, &Layer::clip)});
    out.push_back({"background-origin", joined(layers, &Layer::origin)});
    return out;
}

bool isPaintShorthand(std::string_view p) {
    return p == "background" || p == "mask" || p == "corner-shape" || p == "overscroll-behavior" ||
           p == "interest-delay" || p == "contain-intrinsic-size" || p == "contain-intrinsic-inline-size" ||
           p == "contain-intrinsic-block-size" || p.starts_with("-webkit-mask");
}

std::vector<ExpandedDecl> expandPaintShorthand(const std::string& property, const std::string& value) {
    if (property == "background") return expandBackgroundShorthand(value);
    if (property == "mask" || property == "-webkit-mask") return expandMask(value);
    if (property == "-webkit-mask-composite") return {{"mask-composite", compositeOf(value)}};
    // The other prefixed longhands: the plain name, the value as written.
    if (property.starts_with("-webkit-mask-")) return {{property.substr(8), value}};
    if (property == "contain-intrinsic-inline-size") return {{"contain-intrinsic-width", value}};
    if (property == "contain-intrinsic-block-size") return {{"contain-intrinsic-height", value}};

    std::vector<std::string> words;
    for (const std::string_view w : topLevelParts(value, ' '))
        if (!w.empty()) words.emplace_back(lowered(w));
    if (words.empty()) return {};
    if (property == "overscroll-behavior") {
        if (words.size() > 2) return {};
        return {{"overscroll-behavior-x", words[0]}, {"overscroll-behavior-y", words.back()}};
    }
    if (property == "interest-delay") {
        if (words.size() > 2) return {};
        return {{"interest-delay-start", words[0]}, {"interest-delay-end", words.back()}};
    }
    if (property == "contain-intrinsic-size") {
        // [ auto? [ none | <length> ] ]{1,2}: the width, then the height.
        std::vector<std::string> sizes;
        for (size_t i = 0; i < words.size(); ++i) {
            if (words[i] != "auto") sizes.push_back(words[i]);
            else if (++i < words.size() && words[i] != "auto") sizes.push_back("auto " + words[i]);
            else return {};
        }
        if (sizes.size() > 2) return {};
        return {{"contain-intrinsic-width", sizes[0]}, {"contain-intrinsic-height", sizes.back()}};
    }
    // corner-shape: the corners as border-radius counts them.
    if (words.size() > 4) return {};
    const std::string& tr = words.size() > 1 ? words[1] : words[0];
    return {{"corner-top-left-shape", words[0]},
            {"corner-top-right-shape", tr},
            {"corner-bottom-right-shape", words.size() > 2 ? words[2] : words[0]},
            {"corner-bottom-left-shape", words.size() > 3 ? words[3] : tr}};
}

}  // namespace htmlayout::css
