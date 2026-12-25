#include "css/font_design.h"

#include "../from_chars_compat.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <system_error>

namespace htmlayout::css {

namespace {

bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }

std::string_view trim(std::string_view s) {
    while (!s.empty() && isSpace(s.front())) s.remove_prefix(1);
    while (!s.empty() && isSpace(s.back())) s.remove_suffix(1);
    return s;
}

bool sameWord(std::string_view s, std::string_view lowered) {
    if (s.size() != lowered.size()) return false;
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i] >= 'A' && s[i] <= 'Z' ? static_cast<char>(s[i] + 32) : s[i];
        if (c != lowered[i]) return false;
    }
    return true;
}

std::optional<float> number(std::string_view s) {
    if (s.starts_with('+')) s.remove_prefix(1);
    double v = 0;
    const auto [end, problem] = htmlayout::from_chars_fp(s.data(), s.data() + s.size(), v);
    if (s.empty() || problem != std::errc() || end != s.data() + s.size() || !std::isfinite(v)) return std::nullopt;
    return static_cast<float>(v);
}

void put(FontAxes& axes, uint32_t tag, float value) {
    const auto at = std::lower_bound(axes.begin(), axes.end(), tag, [](const auto& a, uint32_t t) { return a.first < t; });
    if (at != axes.end() && at->first == tag) at->second = value;
    else axes.insert(at, {tag, value});
}

}  // namespace

std::optional<float> fontStretchOf(std::string_view value) {
    struct Named {
        std::string_view name;
        float percent;
    };
    static constexpr Named kNamed[] = {
        {"normal", 100},         {"ultra-condensed", 50}, {"extra-condensed", 62.5f}, {"condensed", 75},
        {"semi-condensed", 87.5f}, {"semi-expanded", 112.5f}, {"expanded", 125},        {"extra-expanded", 150},
        {"ultra-expanded", 200},
    };
    value = trim(value);
    for (const Named& n : kNamed)
        if (sameWord(value, n.name)) return n.percent;
    if (!value.ends_with('%')) return std::nullopt;
    value.remove_suffix(1);
    const auto v = number(value);
    return v && *v >= 0 ? v : std::nullopt;
}

bool parseFontVariations(std::string_view value, FontAxes& out) {
    out.clear();
    value = trim(value);
    if (sameWord(value, "normal")) return true;
    while (true) {
        value = trim(value);
        if (value.size() < 6 || (value[0] != '"' && value[0] != '\'') || value[5] != value[0]) break;
        uint32_t tag = 0;
        bool plain = true;
        for (size_t k = 1; k < 5; ++k) {
            const auto c = static_cast<unsigned char>(value[k]);
            plain = plain && c >= 0x20 && c <= 0x7E;
            tag = tag << 8 | c;
        }
        value.remove_prefix(6);
        const size_t comma = std::min(value.find(','), value.size());
        const auto v = number(trim(value.substr(0, comma)));
        if (!plain || !v) break;
        put(out, tag, *v);
        if (comma == value.size()) return true;
        value.remove_prefix(comma + 1);
    }
    out.clear();
    return false;
}

std::string fontAxesText(const FontAxes& axes) {
    std::string out;
    for (const auto& [tag, value] : axes) {
        char text[48];
        std::snprintf(text, sizeof text, "%s%08x:%g", out.empty() ? "" : ";", static_cast<unsigned>(tag),
                      static_cast<double>(value));
        out += text;
    }
    return out;
}

FontAxes fontAxesFrom(std::string_view text) {
    FontAxes out;
    while (text.size() > 9 && text[8] == ':') {
        uint32_t tag = 0;
        for (size_t k = 0; k < 8; ++k)
            tag = tag << 4 | static_cast<uint32_t>(text[k] >= 'a' ? text[k] - 'a' + 10 : text[k] - '0');
        const size_t end = std::min(text.find(';'), text.size());
        if (const auto v = number(text.substr(9, end - 9))) put(out, tag, *v);
        text.remove_prefix(std::min(end + 1, text.size()));
    }
    return out;
}

}  // namespace htmlayout::css
