#include "css/font_face.h"

#include "css/font_design.h"

#include "../from_chars_compat.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <optional>
#include <system_error>

namespace htmlayout::css {

namespace {

bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }

std::string_view trim(std::string_view s) {
    while (!s.empty() && isSpace(s.front())) s.remove_prefix(1);
    while (!s.empty() && isSpace(s.back())) s.remove_suffix(1);
    return s;
}

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return out;
}

std::vector<std::string_view> words(std::string_view s) {
    std::vector<std::string_view> out;
    for (size_t i = 0; i < s.size();) {
        while (i < s.size() && isSpace(s[i])) ++i;
        const size_t from = i;
        while (i < s.size() && !isSpace(s[i])) ++i;
        if (i > from) out.push_back(s.substr(from, i - from));
    }
    return out;
}

// The number `s` is, with `unit` after it.
std::optional<double> numberWith(std::string_view s, std::string_view unit) {
    if (!s.ends_with(unit)) return std::nullopt;
    s.remove_suffix(unit.size());
    if (s.starts_with('+')) s.remove_prefix(1);
    double v = 0;
    const auto [end, problem] = htmlayout::from_chars_fp(s.data(), s.data() + s.size(), v);
    if (s.empty() || problem != std::errc() || end != s.data() + s.size()) return std::nullopt;
    return v;
}

std::optional<int> weightOf(std::string_view s) {
    if (s == "normal") return 400;
    if (s == "bold") return 700;
    const auto v = numberWith(s, "");
    if (!v || *v < 1 || *v > 1000) return std::nullopt;
    return static_cast<int>(*v + 0.5);
}

bool parseWeight(const std::string& value, FontFaceDescriptors& out) {
    const std::vector<std::string_view> given = words(value);
    if (given.size() == 1 && given[0] == "auto") {
        out.weight = out.weightMax = 400;
        return true;
    }
    if (given.empty() || given.size() > 2) return false;
    const auto from = weightOf(given.front()), to = weightOf(given.back());
    if (!from || !to) return false;
    out.weight = std::min(*from, *to);
    out.weightMax = std::max(*from, *to);
    return true;
}

bool parseStretch(const std::string& value, FontFaceDescriptors& out) {
    const std::vector<std::string_view> given = words(value);
    if (given.size() == 1 && given[0] == "auto") {
        out.stretch = out.stretchMax = 100;
        return true;
    }
    if (given.empty() || given.size() > 2) return false;
    const auto from = fontStretchOf(given.front()), to = fontStretchOf(given.back());
    if (!from || !to) return false;
    out.stretch = std::min(*from, *to);
    out.stretchMax = std::max(*from, *to);
    return true;
}

bool parseStyle(const std::string& value, FontFaceDescriptors& out) {
    const std::vector<std::string_view> given = words(value);
    if (given.empty()) return false;
    if (given[0] == "oblique") {
        if (given.size() > 3) return false;
        // "oblique 0deg" stands upright; a range leans when its far end does.
        double most = given.size() == 1 ? 14 : 0;
        for (size_t k = 1; k < given.size(); ++k) {
            const auto angle = numberWith(given[k], "deg");
            if (!angle || *angle < -90 || *angle > 90) return false;
            most = std::max(most, std::abs(*angle));
        }
        out.italic = most > 0;
        return true;
    }
    if (given.size() != 1 || (given[0] != "normal" && given[0] != "auto" && given[0] != "italic")) return false;
    out.italic = given[0] == "italic";
    return true;
}

// A percentage that is not negative, as a part of 1; "normal" is `normal`.
bool parsePart(const std::string& value, std::optional<float> normal, float& out) {
    if (value == "normal" && normal) {
        out = *normal;
        return true;
    }
    const auto v = numberWith(value, "%");
    if (!v || *v < 0) return false;
    out = static_cast<float>(*v / 100);
    return true;
}

int hexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// One to six hexadecimal digits at the front of `s`, which are taken off it.
std::optional<uint32_t> takeHex(std::string_view& s, int& digits) {
    uint32_t v = 0;
    digits = 0;
    while (!s.empty() && hexDigit(s.front()) >= 0) {
        if (++digits > 6) return std::nullopt;
        v = v << 4 | static_cast<uint32_t>(hexDigit(s.front()));
        s.remove_prefix(1);
    }
    return v;
}

constexpr uint32_t kLastCharacter = 0x10FFFF;

std::optional<UnicodeRange> parseRange(std::string_view s) {
    s = trim(s);
    if (s.size() < 3 || (s[0] != 'u' && s[0] != 'U') || s[1] != '+') return std::nullopt;
    s.remove_prefix(2);
    int digits = 0;
    const auto first = takeHex(s, digits);
    if (!first) return std::nullopt;
    UnicodeRange out{*first, *first};
    if (s.starts_with('?')) {
        for (; s.starts_with('?'); s.remove_prefix(1)) {
            if (++digits > 6) return std::nullopt;
            out.first <<= 4;
            out.last = out.last << 4 | 0xF;
        }
    } else if (digits == 0) {
        return std::nullopt;
    } else if (s.starts_with('-')) {
        s.remove_prefix(1);
        const auto last = takeHex(s, digits);
        if (!last || digits == 0) return std::nullopt;
        out.last = *last;
    }
    if (!s.empty() || out.last > kLastCharacter || out.first > out.last) return std::nullopt;
    return out;
}

}  // namespace

bool parseUnicodeRange(std::string_view value, std::vector<UnicodeRange>& out) {
    std::vector<UnicodeRange> all;
    for (size_t from = 0; from <= value.size();) {
        const size_t comma = std::min(value.find(',', from), value.size());
        const auto range = parseRange(value.substr(from, comma - from));
        if (!range) return false;
        all.push_back(*range);
        from = comma + 1;
    }
    std::sort(all.begin(), all.end(), [](const UnicodeRange& a, const UnicodeRange& b) { return a.first < b.first; });
    out.clear();
    for (const UnicodeRange& r : all) {
        if (!out.empty() && r.first <= out.back().last + 1) out.back().last = std::max(out.back().last, r.last);
        else out.push_back(r);
    }
    if (out.size() == 1 && out[0] == UnicodeRange{0, kLastCharacter}) out.clear();
    return true;
}

std::string unicodeRangeText(const std::vector<UnicodeRange>& ranges) {
    if (ranges.empty()) return "U+0-10FFFF";
    std::string out;
    for (const UnicodeRange& r : ranges) {
        char text[32];
        if (r.first == r.last) std::snprintf(text, sizeof text, "U+%X", static_cast<unsigned>(r.first));
        else std::snprintf(text, sizeof text, "U+%X-%X", static_cast<unsigned>(r.first), static_cast<unsigned>(r.last));
        if (!out.empty()) out += ", ";
        out += text;
    }
    return out;
}

bool coversCharacter(const std::vector<UnicodeRange>& ranges, uint32_t c) {
    if (ranges.empty()) return true;
    const auto after = std::upper_bound(ranges.begin(), ranges.end(), c,
                                        [](uint32_t v, const UnicodeRange& r) { return v < r.first; });
    return after != ranges.begin() && c <= std::prev(after)->last;
}

bool readFontFaceDescriptor(std::string_view name, std::string_view value, FontFaceDescriptors& out) {
    const std::string v = lower(trim(value));
    if (name == "font-weight") return parseWeight(v, out);
    if (name == "font-stretch" || name == "font-width") return parseStretch(v, out);
    if (name == "font-style") return parseStyle(v, out);
    if (name == "unicode-range") return parseUnicodeRange(v, out.unicodeRange);
    if (name == "size-adjust") return parsePart(v, std::nullopt, out.sizeAdjust);
    if (name == "ascent-override") return parsePart(v, -1.0f, out.ascentOverride);
    if (name == "descent-override") return parsePart(v, -1.0f, out.descentOverride);
    if (name == "line-gap-override") return parsePart(v, -1.0f, out.lineGapOverride);
    if (name == "font-display") {
        if (v != "auto" && v != "block" && v != "swap" && v != "fallback" && v != "optional") return false;
        out.display = v;
        return true;
    }
    if (name == "font-feature-settings" || name == "font-variation-settings") {
        if (v.empty()) return false;
        std::string& kept = name == "font-feature-settings" ? out.featureSettings : out.variationSettings;
        kept = v == "normal" ? std::string() : std::string(trim(value));  // (a tag's case counts)
        return true;
    }
    return false;
}

}  // namespace htmlayout::css
