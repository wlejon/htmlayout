#include "css/user_style.h"

#include "css/cascade.h"
#include "css/color.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace htmlayout::css {

namespace {

std::string lower(std::string_view s)
{
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::string pxText(float px)
{
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.3gpx", static_cast<double>(px));
    return buf;
}

// A number and its unit ("1.5em" -> 1.5, "em"); false for anything else
// (calc(), keywords, several values).
bool numberUnit(const std::string& v, float& n, std::string& unit)
{
    if (v.empty()) return false;
    const char* b = v.c_str();
    char* e = nullptr;
    const double d = std::strtod(b, &e);
    if (e == b || !std::isfinite(d)) return false;
    unit = lower(e);
    for (char c : unit)
        if (!std::isalpha(static_cast<unsigned char>(c)) && c != '%') return false;
    n = static_cast<float>(d);
    return true;
}

// An absolute length (or font-size keyword) in px; false when relative.
bool absolutePx(const std::string& v, float& px)
{
    static const struct { const char* k; float px; } kKeywords[] = {
        {"xx-small", 9}, {"x-small", 10}, {"small", 13}, {"medium", 16},
        {"large", 18}, {"x-large", 24}, {"xx-large", 32}, {"xxx-large", 48},
    };
    const std::string l = lower(v);
    for (const auto& k : kKeywords)
        if (l == k.k) { px = k.px; return true; }
    float n = 0;
    std::string u;
    if (!numberUnit(v, n, u)) return false;
    if (u == "px" || (u.empty() && n == 0)) px = n;
    else if (u == "pt") px = n * 96.0f / 72.0f;
    else if (u == "pc") px = n * 16.0f;
    else if (u == "in") px = n * 96.0f;
    else if (u == "cm") px = n * 96.0f / 2.54f;
    else if (u == "mm") px = n * 96.0f / 25.4f;
    else if (u == "q") px = n * 96.0f / 101.6f;
    else return false;
    return true;
}

bool pxOf(const ComputedStyle& s, const char* prop, float& px)
{
    auto it = s.find(prop);
    if (it == s.end()) return false;
    float n = 0;
    std::string u;
    if (!numberUnit(it->second, n, u) || u != "px") return false;
    px = n;
    return true;
}

// A spacing at least `em` of the font: "normal" counts as 0.
void atLeast(ComputedStyle& s, const char* prop, float em, float fontPx)
{
    if (em <= 0 || fontPx <= 0) return;
    const float want = em * fontPx;
    auto it = s.find(prop);
    float have = 0;
    if (it != s.end() && it->second != "normal") {
        float n = 0;
        std::string u;
        if (!numberUnit(it->second, n, u)) return;
        if (u == "px") have = n;
        else if (u == "em") have = n * fontPx;
        else if (!(u.empty() && n == 0)) return;   // a bare 0 is nothing
    }
    if (have < want) s[prop] = pxText(want);
}

bool isControl(std::string_view tag)
{
    const std::string t = lower(tag);
    return t == "button" || t == "input" || t == "select" || t == "textarea";
}

void forceColors(ComputedStyle& s, std::string_view tag, const UserStyle& u)
{
    auto adjust = s.find("forced-color-adjust");
    if (adjust != s.end() && adjust->second == "none") return;
    const std::string t = lower(tag);
    const bool control = isControl(tag);
    const std::string& text = t == "a" ? u.linkText : control ? u.buttonText : u.canvasText;
    s["color"] = text;
    // A background the page painted becomes the canvas, and the root's always
    // does unless the document is drawn over another (UserStyle::canvasRoot).
    auto bg = s.find("background-color");
    const bool painted = bg != s.end() && bg->second != "transparent" && bg->second != "rgba(0, 0, 0, 0)" &&
                         bg->second != "initial";
    if ((t == "html" && u.canvasRoot) || painted || control) s["background-color"] = control ? u.buttonFace : u.canvas;
    auto img = s.find("background-image");
    if (img != s.end() && img->second.find("gradient") != std::string::npos) s["background-image"] = "none";
    for (const char* p : {"border-top-color", "border-right-color", "border-bottom-color", "border-left-color",
                          "outline-color", "text-decoration-color", "column-rule-color", "caret-color"})
        s[p] = text;
    s["accent-color"] = u.highlight;
    s["box-shadow"] = "none";
    s["text-shadow"] = "none";
}

// The viewer's accent: controls the page leaves to the system (accent-color
// auto) take it, and so does the AccentColor system colour wherever the page
// names it, with AccentColorText readable over it.
void applyAccent(ComputedStyle& s, const UserStyle& u)
{
    auto ac = s.find("accent-color");
    if (ac == s.end() || ac->second == "auto") s["accent-color"] = u.accent;
    std::string over = "#ffffff";
    const Color c = parseColor(u.accent);
    if (0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b > 150.0f) over = "#000000";
    for (auto& [prop, value] : s) {
        if (value.size() < 11 || value.size() > 15 || (value[0] != 'a' && value[0] != 'A')) continue;
        const std::string v = lower(value);
        if (v == "accentcolor") value = u.accent;
        else if (v == "accentcolortext") value = over;
    }
}

} // namespace

void applyUserStyle(ComputedStyle& style, const ComputedStyle* parentStyle, bool fontSizeHere,
                    std::string_view tagName, const UserStyle& u)
{
    if (!u.active()) return;

    // Font size. An absolute size set here is scaled; a relative one is
    // computed against the parent's (already scaled) size; an inherited one
    // was handled where it was set. Then the minimum.
    float parentPx = 16.0f * u.textScale;
    if (parentStyle) pxOf(*parentStyle, "font-size", parentPx);
    auto fs = style.find("font-size");
    if (fs != style.end() && fontSizeHere) {
        const bool inherited = parentStyle && [&] {
            auto p = parentStyle->find("font-size");
            return p != parentStyle->end() && p->second == fs->second;
        }();
        float px = 0, n = 0;
        std::string unit;
        if (!inherited) {
            if (absolutePx(fs->second, px)) fs->second = pxText(px * u.textScale);
            else if (numberUnit(fs->second, n, unit) && (unit == "em" || unit == "%"))
                fs->second = pxText(unit == "em" ? n * parentPx : n / 100.0f * parentPx);
        }
    }
    float fontPx = 0;
    if (pxOf(style, "font-size", fontPx) && u.minFontPx > 0 && fontPx < u.minFontPx) {
        fontPx = u.minFontPx;
        style["font-size"] = pxText(fontPx);
    }

    if (!u.fontFamily.empty()) {
        auto ff = style.find("font-family");
        const std::string fam = ff != style.end() ? ff->second : std::string();
        std::string first = lower(fam.substr(0, fam.find(',')));
        first.erase(std::remove_if(first.begin(), first.end(), [](char c) { return c == ' ' || c == '"' || c == '\''; }),
                    first.end());
        const std::string quoted = "\"" + u.fontFamily + "\"";
        if (first != "monospace" && fam.rfind(quoted, 0) != 0)
            style["font-family"] = fam.empty() ? quoted : quoted + ", " + fam;
    }

    if (u.lineHeight > 0) {
        auto lh = style.find("line-height");
        const std::string v = lh != style.end() ? lh->second : "normal";
        float n = 0;
        std::string unit;
        char num[32];
        std::snprintf(num, sizeof(num), "%.3g", static_cast<double>(u.lineHeight));
        if (v == "normal") style["line-height"] = num;
        else if (numberUnit(v, n, unit)) {
            if (unit.empty() && n < u.lineHeight) style["line-height"] = num;
            else if (unit == "px" && fontPx > 0 && n < u.lineHeight * fontPx) style["line-height"] = pxText(u.lineHeight * fontPx);
        }
    }
    atLeast(style, "letter-spacing", u.letterSpacingEm, fontPx);
    atLeast(style, "word-spacing", u.wordSpacingEm, fontPx);
    if (u.paragraphSpacingEm > 0 && lower(tagName) == "p") atLeast(style, "margin-bottom", u.paragraphSpacingEm, fontPx);

    if (!u.accent.empty()) applyAccent(style, u);

    if (u.forcedColors) forceColors(style, tagName, u);
}

} // namespace htmlayout::css
