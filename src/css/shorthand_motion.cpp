// The shorthands of Motion Path 1 (`offset`) and Scroll-driven Animations 1
// (`scroll-timeline`, `view-timeline`, `animation-range`).

#include "css/shorthand_internal.h"

#include <cctype>
#include <cstdlib>
#include <string_view>

namespace htmlayout::css {

namespace {

std::string lowered(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

// The value split at spaces outside parentheses and quotes; '/' and ',' are
// tokens of their own.
std::vector<std::string> tokens(const std::string& value) {
    std::vector<std::string> out;
    std::string tok;
    int depth = 0;
    char quote = 0;
    auto flush = [&] {
        if (!tok.empty()) out.push_back(std::move(tok));
        tok.clear();
    };
    for (char c : value) {
        if (quote) {
            tok += c;
            if (c == quote) quote = 0;
            continue;
        }
        if (c == '"' || c == '\'') quote = c;
        else if (c == '(') ++depth;
        else if (c == ')') --depth;
        if (depth == 0 && !quote) {
            if (std::isspace(static_cast<unsigned char>(c))) { flush(); continue; }
            if (c == '/' || c == ',') { flush(); out.emplace_back(1, c); continue; }
        }
        tok += c;
    }
    flush();
    return out;
}

bool isWide(const std::string& l) {
    return l == "inherit" || l == "initial" || l == "unset" || l == "revert" || l == "revert-layer";
}

void append(std::string& to, const std::string& tok) {
    if (!to.empty()) to += ' ';
    to += tok;
}

bool isOffsetPath(const std::string& l) {
    if (l == "none" || l == "border-box" || l == "padding-box" || l == "content-box" || l == "fill-box" ||
        l == "stroke-box" || l == "view-box" || l == "margin-box")
        return true;
    for (std::string_view fn : {"path(", "ray(", "url(", "circle(", "ellipse(", "inset(", "polygon(", "rect(", "xywh("})
        if (l.rfind(fn, 0) == 0) return true;
    return false;
}

bool isAngle(const std::string& l) {
    char* end = nullptr;
    std::strtod(l.c_str(), &end);
    if (end == l.c_str()) return false;
    const std::string_view unit(end);
    return unit == "deg" || unit == "rad" || unit == "grad" || unit == "turn";
}

// [ <offset-position>? [ <offset-path> [ <offset-distance> || <offset-rotate> ]? ]? ]! [ / <offset-anchor> ]?
std::vector<ExpandedDecl> expandOffset(const std::vector<std::string>& toks) {
    std::string position, path, distance, rotate, anchor;
    bool afterSlash = false;
    for (const std::string& t : toks) {
        const std::string l = lowered(t);
        if (t == "/") afterSlash = true;
        else if (afterSlash) append(anchor, t);
        else if (isOffsetPath(l)) append(path, t);
        else if (path.empty()) append(position, t);
        else if (l == "auto" || l == "reverse" || isAngle(l)) append(rotate, l);
        else if (distance.empty()) distance = t;
        else return {};
    }
    auto or_ = [](const std::string& v, const char* initial) { return v.empty() ? std::string(initial) : v; };
    return {{"offset-position", or_(position, "normal")}, {"offset-path", or_(path, "none")},
            {"offset-distance", or_(distance, "0px")},    {"offset-rotate", or_(rotate, "auto")},
            {"offset-anchor", or_(anchor, "auto")}};
}

// [ <name> || <axis> || <view-timeline-inset> ]#
std::vector<ExpandedDecl> expandTimeline(const std::string& property, const std::vector<std::string>& toks) {
    const bool view = property == "view-timeline";
    std::string names, axes, insets, name, axis, inset;
    auto flush = [&] {
        if (!names.empty()) { names += ", "; axes += ", "; insets += ", "; }
        names += name.empty() ? "none" : name;
        axes += axis.empty() ? "block" : axis;
        insets += inset.empty() ? "auto" : inset;
        name.clear();
        axis.clear();
        inset.clear();
    };
    for (const std::string& t : toks) {
        const std::string l = lowered(t);
        if (t == ",") flush();
        else if (t.rfind("--", 0) == 0 || l == "none") name = t;
        else if (l == "block" || l == "inline" || l == "x" || l == "y") axis = l;
        else if (view) append(inset, l);
        else return {};
    }
    flush();
    std::vector<ExpandedDecl> out = {{property + "-name", names}, {property + "-axis", axes}};
    if (view) out.push_back({"view-timeline-inset", insets});
    return out;
}

// [ <animation-range-start> <animation-range-end>? ]#, each
// normal | <length-percentage> | <timeline-range-name> <length-percentage>?
std::vector<ExpandedDecl> expandAnimationRange(const std::vector<std::string>& toks) {
    std::string starts, ends;
    size_t i = 0;
    auto side = [&](std::string& name) {
        std::string out;
        name.clear();
        if (i >= toks.size() || toks[i] == ",") return out;
        const std::string l = lowered(toks[i]);
        if (isTimelineRangeName(l)) {
            out = name = l;
            ++i;
            if (i < toks.size() && toks[i] != "," && !isTimelineRangeName(lowered(toks[i])) &&
                lowered(toks[i]) != "normal")
                append(out, toks[i++]);
            return out;
        }
        ++i;
        return l;
    };
    while (i < toks.size()) {
        std::string startName, endName;
        const std::string start = side(startName);
        std::string end = side(endName);
        if (start.empty() || (i < toks.size() && toks[i] != ",")) return {};
        if (end.empty()) end = startName.empty() ? "normal" : startName;
        if (!starts.empty()) { starts += ", "; ends += ", "; }
        starts += start;
        ends += end;
        ++i;  // the comma
    }
    if (starts.empty()) return {};
    return {{"animation-range-start", starts}, {"animation-range-end", ends}};
}

}  // namespace

bool isTimelineRangeName(std::string_view n) {
    return n == "cover" || n == "contain" || n == "entry" || n == "exit" || n == "entry-crossing" ||
           n == "exit-crossing" || n == "scroll";
}

bool isMotionShorthand(std::string_view property) {
    return property == "offset" || property == "scroll-timeline" || property == "view-timeline" ||
           property == "animation-range";
}

std::vector<ExpandedDecl> expandMotionShorthand(const std::string& property, const std::string& value) {
    const std::vector<std::string> toks = tokens(value);
    if (toks.empty()) return {};
    if (const std::string wide = lowered(toks[0]); toks.size() == 1 && isWide(wide)) {
        if (property == "offset")
            return {{"offset-position", wide}, {"offset-path", wide}, {"offset-distance", wide},
                    {"offset-rotate", wide},   {"offset-anchor", wide}};
        if (property == "animation-range") return {{"animation-range-start", wide}, {"animation-range-end", wide}};
        std::vector<ExpandedDecl> out = {{property + "-name", wide}, {property + "-axis", wide}};
        if (property == "view-timeline") out.push_back({"view-timeline-inset", wide});
        return out;
    }
    if (property == "offset") return expandOffset(toks);
    if (property == "animation-range") return expandAnimationRange(toks);
    return expandTimeline(property, toks);
}

}  // namespace htmlayout::css
