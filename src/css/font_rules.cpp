#include "css/font_rules.h"

#include "../from_chars_compat.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <map>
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

// The parts of a list, `separator` within parentheses and quotes apart.
std::vector<std::string_view> parts(std::string_view s, char separator) {
    std::vector<std::string_view> out;
    size_t from = 0;
    int depth = 0;
    char quote = 0;
    for (size_t i = 0; i <= s.size(); ++i) {
        if (i == s.size() || (s[i] == separator && depth == 0 && !quote)) {
            out.push_back(trim(s.substr(from, i - from)));
            from = i + 1;
        } else if (quote) {
            if (s[i] == quote) quote = 0;
        } else if (s[i] == '"' || s[i] == '\'') {
            quote = s[i];
        } else if (s[i] == '(') {
            ++depth;
        } else if (s[i] == ')') {
            --depth;
        }
    }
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

std::vector<std::string> familiesOf(std::string_view list) {
    std::vector<std::string> out;
    for (std::string_view name : parts(list, ',')) {
        if (name.size() >= 2 && (name.front() == '"' || name.front() == '\'') && name.back() == name.front())
            name = name.substr(1, name.size() - 2);
        if (!name.empty()) out.emplace_back(name);
    }
    return out;
}

bool names(const std::vector<std::string>& families, std::string_view family) {
    const std::string wanted = lower(family);
    return std::any_of(families.begin(), families.end(), [&](const std::string& f) { return lower(f) == wanted; });
}

std::optional<uint32_t> whole(std::string_view s) {
    uint32_t v = 0;
    const auto [end, problem] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (s.empty() || problem != std::errc() || end != s.data() + s.size()) return std::nullopt;
    return v;
}

// A name of the page's, as the entries of a feature list can hold it.
bool isPlainName(std::string_view s) {
    if (s.empty() || (s[0] >= '0' && s[0] <= '9')) return false;
    return std::none_of(s.begin(), s.end(), [](char c) {
        return isSpace(c) || c == ',' || c == ';' || c == '|' || c == ':' || c == '=' || c == '(' || c == ')' || c == '"' ||
               c == '\'';
    });
}

struct Alternate {
    std::string_view name;
    size_t mostValues;      // that a declared name has
};
constexpr Alternate kAlternates[] = {{"stylistic", 1}, {"styleset", 99},  {"character-variant", 2},
                                     {"swash", 1},     {"ornaments", 1}, {"annotation", 1}};

const Alternate* alternateOf(std::string_view name) {
    const auto at = std::find_if(std::begin(kAlternates), std::end(kAlternates), [&](const Alternate& a) { return a.name == name; });
    return at == std::end(kAlternates) ? nullptr : at;
}

}  // namespace

bool parseFontPaletteRule(std::string_view prelude, const std::vector<std::pair<std::string, std::string>>& descriptors,
                          FontPaletteRule& out) {
    prelude = trim(prelude);
    if (prelude.size() < 3 || !prelude.starts_with("--") || !isPlainName(prelude)) return false;
    out.name = prelude;
    for (const auto& [property, value] : descriptors) {
        const std::string name = lower(property);
        if (name == "font-family") {
            out.families = familiesOf(value);
        } else if (name == "base-palette") {
            const std::string v = lower(trim(value));
            if (v == "light") out.base = FontPaletteRule::kLight;
            else if (v == "dark") out.base = FontPaletteRule::kDark;
            else if (const auto index = whole(v); index && *index < 0x10000) out.base = static_cast<int>(*index);
        } else if (name == "override-colors") {
            std::vector<std::pair<uint32_t, Color>> overrides;
            bool valid = true;
            for (const std::string_view one : parts(value, ',')) {
                const size_t space = std::min(one.find_first_of(" \t\n"), one.size());
                const auto index = whole(one.substr(0, space));
                Color color;
                if (!index || !tryParseColor(std::string(trim(one.substr(space))), color)) {
                    valid = false;
                    break;
                }
                overrides.emplace_back(*index, color);
            }
            if (valid) out.overrides = std::move(overrides);
        }
    }
    return !out.families.empty();
}

bool parseFontFeatureValuesRule(std::string_view prelude, std::string_view body, FontFeatureValuesRule& out) {
    out.families = familiesOf(prelude);
    while (true) {
        const size_t at = body.find('@');
        if (at == std::string_view::npos) break;
        const size_t open = body.find('{', at);
        if (open == std::string_view::npos) break;
        const size_t close = std::min(body.find('}', open), body.size());
        const std::string of = lower(trim(body.substr(at + 1, open - at - 1)));
        const Alternate* const kind = alternateOf(of);
        for (const std::string_view line : parts(body.substr(open + 1, close - open - 1), ';')) {
            const size_t colon = line.find(':');
            if (!kind || colon == std::string_view::npos) continue;
            FontFeatureValuesRule::Entry entry{of, std::string(trim(line.substr(0, colon))), {}};
            bool valid = isPlainName(entry.name);
            for (const std::string_view word : words(line.substr(colon + 1))) {
                const auto v = whole(word);
                valid = valid && v;
                entry.values.push_back(v.value_or(0));
            }
            if (valid && !entry.values.empty() && entry.values.size() <= kind->mostValues) out.entries.push_back(std::move(entry));
        }
        body.remove_prefix(std::min(close + 1, body.size()));
    }
    return !out.families.empty();
}

bool isFontPalette(std::string_view value) {
    value = trim(value);
    const std::string v = lower(value);
    return v == "normal" || v == "light" || v == "dark" || (value.size() > 2 && value.starts_with("--") && isPlainName(value));
}

std::optional<FontPaletteRule> fontPaletteFor(std::string_view value, std::string_view family,
                                              const std::vector<FontPaletteRule>& rules) {
    value = trim(value);
    if (value.starts_with("--")) {
        for (auto it = rules.rbegin(); it != rules.rend(); ++it)
            if (it->name == value && names(it->families, family)) return *it;
        return std::nullopt;
    }
    const std::string v = lower(value);
    if (v != "light" && v != "dark") return std::nullopt;
    FontPaletteRule plain;
    plain.base = v == "light" ? FontPaletteRule::kLight : FontPaletteRule::kDark;
    return plain;
}

std::string alternateNames(std::string_view value) {
    std::string out;
    for (size_t open = value.find('('); open != std::string_view::npos; open = value.find('(')) {
        const size_t close = std::min(value.find(')', open), value.size());
        size_t from = open;
        while (from > 0 && !isSpace(value[from - 1])) --from;
        const std::string of = lower(value.substr(from, open - from));
        std::string list;
        if (alternateOf(of))
            for (const std::string_view name : parts(value.substr(open + 1, close - open - 1), ','))
                if (isPlainName(name)) list += (list.empty() ? "" : "|") + std::string(name);
        if (!list.empty()) out += (out.empty() ? "" : ";") + of + ':' + list;
        value.remove_prefix(std::min(close + 1, value.size()));
    }
    return out;
}

std::string alternateFeatures(std::string_view text, std::string_view family, const std::vector<FontFeatureValuesRule>& rules) {
    std::map<std::string, uint32_t> features;
    const auto numbered = [&](const char* prefix, uint32_t n, uint32_t v) {
        if (n < 1 || n > 99) return;
        char tag[8];
        std::snprintf(tag, sizeof tag, "%s%02u", prefix, static_cast<unsigned>(n));
        features[tag] = v;
    };
    for (const std::string_view group : parts(text, ';')) {
        const size_t colon = group.find(':');
        if (colon == std::string_view::npos) continue;
        const std::string_view of = group.substr(0, colon);
        for (const std::string_view name : parts(group.substr(colon + 1), '|')) {
            const std::vector<uint32_t>* values = nullptr;
            for (const FontFeatureValuesRule& rule : rules) {
                if (!names(rule.families, family)) continue;
                for (const auto& entry : rule.entries)
                    if (entry.of == of && entry.name == name) values = &entry.values;
            }
            if (!values) continue;
            const uint32_t first = values->front();
            if (of == "stylistic") features["salt"] = first;
            else if (of == "swash") features["swsh"] = features["cswh"] = first;
            else if (of == "ornaments") features["ornm"] = first;
            else if (of == "annotation") features["nalt"] = first;
            else if (of == "character-variant") numbered("cv", first, values->size() > 1 ? (*values)[1] : 1);
            else
                for (const uint32_t set : *values) numbered("ss", set, 1);
        }
    }
    std::string out;
    for (const auto& [tag, v] : features) out += (out.empty() ? "" : ",") + tag + '=' + std::to_string(v);
    return out;
}

std::optional<FontSizeAdjust> parseFontSizeAdjust(std::string_view value) {
    const std::string text = lower(trim(value));
    std::vector<std::string_view> w = words(text);
    FontSizeAdjust out;
    if (w.size() == 1 && w[0] == "none") return out;
    if (w.size() == 2) {
        constexpr std::string_view kMetrics[] = {"ex-height", "cap-height", "ch-width", "ic-width", "ic-height"};
        const auto at = std::find(std::begin(kMetrics), std::end(kMetrics), w[0]);
        if (at == std::end(kMetrics)) return std::nullopt;
        out.metric = static_cast<FontSizeAdjust::Metric>(at - std::begin(kMetrics));
        w.erase(w.begin());
    }
    if (w.size() != 1) return std::nullopt;
    if (w[0] == "from-font") {
        out.value = FontSizeAdjust::kFromFont;
        return out;
    }
    std::string_view digits = w[0];
    if (digits.starts_with('+')) digits.remove_prefix(1);
    double v = 0;
    const auto [end, problem] = htmlayout::from_chars_fp(digits.data(), digits.data() + digits.size(), v);
    if (digits.empty() || problem != std::errc() || end != digits.data() + digits.size() || !std::isfinite(v) || v < 0)
        return std::nullopt;
    out.value = static_cast<float>(v);
    return out;
}

std::string fontSizeAdjustText(const FontSizeAdjust& adjust) {
    char text[32];
    std::snprintf(text, sizeof text, "%d:%g", static_cast<int>(adjust.metric), static_cast<double>(adjust.value));
    return text;
}

FontSizeAdjust fontSizeAdjustFrom(std::string_view text) {
    FontSizeAdjust out;
    if (text.size() < 3 || text[0] < '0' || text[0] > '4' || text[1] != ':') return out;
    double v = 0;
    const auto [end, problem] = htmlayout::from_chars_fp(text.data() + 2, text.data() + text.size(), v);
    if (problem != std::errc() || end != text.data() + text.size()) return out;
    out.metric = static_cast<FontSizeAdjust::Metric>(text[0] - '0');
    out.value = static_cast<float>(v);
    return out;
}

}  // namespace htmlayout::css
