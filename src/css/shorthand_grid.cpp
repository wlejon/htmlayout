// The grid shorthands: `grid`, and `grid-area`, `grid-row`, `grid-column` into
// the four placement longhands.
#include "css/shorthand_internal.h"
#include <cctype>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace htmlayout::css {

namespace {

bool isSpace(char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; }

std::string trimmed(std::string_view s) {
    while (!s.empty() && isSpace(s.front())) s.remove_prefix(1);
    while (!s.empty() && isSpace(s.back())) s.remove_suffix(1);
    return std::string(s);
}

// Splits at `/` outside strings, brackets and functions.
std::vector<std::string> splitSlashes(std::string_view value) {
    std::vector<std::string> out;
    int depth = 0;
    char quote = 0;
    size_t from = 0;
    for (size_t i = 0; i < value.size(); ++i) {
        const char c = value[i];
        if (quote) {
            if (c == quote) quote = 0;
        } else if (c == '"' || c == '\'') {
            quote = c;
        } else if (c == '(' || c == '[') {
            ++depth;
        } else if (c == ')' || c == ']') {
            --depth;
        } else if (c == '/' && depth == 0) {
            out.push_back(trimmed(value.substr(from, i - from)));
            from = i + 1;
        }
    }
    out.push_back(trimmed(value.substr(from)));
    return out;
}

std::vector<std::string> words(std::string_view value) {
    std::vector<std::string> out;
    int depth = 0;
    std::string cur;
    for (char c : value) {
        if (c == '(' || c == '[') ++depth;
        if (c == ')' || c == ']') --depth;
        if (isSpace(c) && depth == 0) {
            if (!cur.empty()) out.push_back(std::move(cur));
            cur.clear();
        } else {
            cur += c;
        }
    }
    if (!cur.empty()) out.push_back(std::move(cur));
    return out;
}

std::string lowered(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool isWide(const std::string& v) {
    return v == "inherit" || v == "initial" || v == "unset" || v == "revert" || v == "revert-layer";
}

struct Line {
    std::string text;
    bool nameOnly = false;   // a <custom-ident> alone, which an omitted end repeats
};

// One <grid-line> as it is serialized (`2 i span` is `span 2 i`), or nullopt.
std::optional<Line> parseLine(const std::string& value) {
    const auto parts = words(value);
    if (parts.empty()) return std::nullopt;
    if (parts.size() == 1 && lowered(parts[0]) == "auto") return Line{"auto", false};
    bool span = false;
    std::string number, name;
    for (size_t i = 0; i < parts.size(); ++i) {
        const std::string& p = parts[i];
        const std::string low = lowered(p);
        if (low == "span") {
            // First or last, never between the number and the name.
            if (span || (i != 0 && i + 1 != parts.size())) return std::nullopt;
            span = true;
            continue;
        }
        const size_t digits = p[0] == '+' || p[0] == '-' ? 1 : 0;
        if (p.size() > digits && p.find_first_not_of("0123456789", digits) == std::string::npos) {
            if (!number.empty()) return std::nullopt;
            number = p[0] == '+' ? p.substr(1) : p;
            const size_t nonZero = number.find_first_not_of("-0");
            if (nonZero == std::string::npos) return std::nullopt;   // no line 0
            number = (number[0] == '-' ? "-" : "") + number.substr(nonZero);
            continue;
        }
        if (low.find('(') != std::string::npos) {   // calc() and the like
            if (!number.empty()) return std::nullopt;
            number = p;
            continue;
        }
        const char c = p[0];
        const bool identStart = std::isalpha(static_cast<unsigned char>(c)) || c == '_' || c == '\\' ||
                                static_cast<unsigned char>(c) >= 0x80 ||
                                (c == '-' && p.size() > 1 && !std::isdigit(static_cast<unsigned char>(p[1])));
        if (!identStart || !name.empty() || low == "auto" || low == "default" || isWide(low)) return std::nullopt;
        if (p.find_first_of(",.;:\"'#%&!*+=<>?@") != std::string::npos && c != '\\') return std::nullopt;
        name = p;
    }
    if (span) {
        if (number.empty() && name.empty()) return std::nullopt;
        if (!number.empty() && number[0] == '-') return std::nullopt;
        std::string out = "span";
        if (!number.empty() && !(number == "1" && !name.empty())) out += " " + number;
        if (!name.empty()) out += " " + name;
        return Line{out, false};
    }
    if (number.empty()) return Line{name, true};
    return Line{name.empty() ? number : number + " " + name, false};
}

std::vector<ExpandedDecl> everyOne(std::initializer_list<const char*> names, const std::string& value) {
    std::vector<ExpandedDecl> out;
    for (const char* n : names) out.push_back({n, value});
    return out;
}

std::string orNone(const std::string& s) { return s.empty() ? "none" : s; }

// `auto-flow` and `dense`, in either order, before the tracks: the tracks left,
// or nullopt when this half of the value is not of that form.
std::optional<std::string> takeAutoFlow(const std::string& half, bool& dense) {
    auto parts = words(half);
    bool flow = false;
    size_t i = 0;
    for (; i < parts.size() && i < 2; ++i) {
        const std::string low = lowered(parts[i]);
        if (low == "auto-flow" && !flow) flow = true;
        else if (low == "dense" && !dense) dense = true;
        else break;
    }
    if (!flow) return std::nullopt;
    std::string rest;
    for (; i < parts.size(); ++i) rest += (rest.empty() ? "" : " ") + parts[i];
    return rest;
}

}  // namespace

bool isGridShorthand(std::string_view p) {
    return p == "grid" || p == "grid-area" || p == "grid-row" || p == "grid-column";
}

std::vector<ExpandedDecl> expandGridShorthand(const std::string& property, const std::string& value) {
    const std::string wide = lowered(trimmed(value));
    if (property == "grid") {
        if (isWide(wide))
            return everyOne({"grid-template-rows", "grid-template-columns", "grid-template-areas",
                             "grid-auto-rows", "grid-auto-columns", "grid-auto-flow"}, wide);
        const auto halves = splitSlashes(value);
        bool dense = false;
        std::string rows = "none", columns = "none", autoRows = "auto", autoColumns = "auto", flow = "row";
        if (halves.size() == 2) {
            if (const auto rest = takeAutoFlow(halves[0], dense)) {
                if (halves[1].empty()) return {};
                autoRows = rest->empty() ? "auto" : *rest;
                columns = halves[1];
                return {{"grid-template-rows", rows}, {"grid-template-columns", orNone(columns)},
                        {"grid-template-areas", "none"}, {"grid-auto-rows", autoRows},
                        {"grid-auto-columns", autoColumns}, {"grid-auto-flow", dense ? "dense" : "row"}};
            }
            dense = false;
            if (const auto rest = takeAutoFlow(halves[1], dense)) {
                if (halves[0].empty()) return {};
                rows = halves[0];
                autoColumns = rest->empty() ? "auto" : *rest;
                return {{"grid-template-rows", rows}, {"grid-template-columns", columns},
                        {"grid-template-areas", "none"}, {"grid-auto-rows", autoRows},
                        {"grid-auto-columns", autoColumns}, {"grid-auto-flow", dense ? "column dense" : "column"}};
            }
        }
        auto out = expandShorthand("grid-template", value);
        out.push_back({"grid-auto-rows", autoRows});
        out.push_back({"grid-auto-columns", autoColumns});
        out.push_back({"grid-auto-flow", flow});
        return out;
    }

    const bool area = property == "grid-area";
    const std::string start = property + "-start", end = property + "-end";
    if (isWide(wide)) {
        if (area) return everyOne({"grid-row-start", "grid-column-start", "grid-row-end", "grid-column-end"}, wide);
        return {{start, wide}, {end, wide}};
    }
    const auto parts = splitSlashes(value);
    if (parts.size() > (area ? 4u : 2u)) return {};
    std::vector<Line> lines;
    for (const auto& p : parts) {
        auto line = parseLine(p);
        if (!line) return {};
        lines.push_back(std::move(*line));
    }
    const auto given = [&](size_t i, const Line& opposite) {
        if (i < lines.size()) return lines[i];
        return opposite.nameOnly ? opposite : Line{"auto", false};
    };
    if (!area) return {{start, lines[0].text}, {end, given(1, lines[0]).text}};
    const Line column = given(1, lines[0]);
    return {{"grid-row-start", lines[0].text},
            {"grid-column-start", column.text},
            {"grid-row-end", given(2, lines[0]).text},
            {"grid-column-end", given(3, column).text}};
}

} // namespace htmlayout::css
