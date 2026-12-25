#include "layout/grid_tracks.h"
#include "layout/formatting_context.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <sstream>
#include <string_view>

namespace htmlayout::layout {

float resolveDim(const std::string& value, float available, float fontSize) {
    if (value.empty() || value == "auto" || value == "none" || isIntrinsicSizingKeyword(value)) return -1.0f;
    return resolveLength(value, available, fontSize);
}

namespace {

constexpr int kMaxTracks = 10000;
using Kind = TrackBreadth::Kind;

std::string trimmed(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\n')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\n')) s.remove_suffix(1);
    return std::string(s);
}

// Splits on white space outside functions; a [bracketed] run is one token.
std::vector<std::string> tokenize(const std::string& value) {
    std::vector<std::string> tokens;
    std::string cur;
    int depth = 0;
    bool bracket = false;
    const auto flush = [&] {
        if (!cur.empty()) tokens.push_back(cur);
        cur.clear();
    };
    for (char c : value) {
        if (c == '[' && depth == 0) {
            flush();
            bracket = true;
        }
        if (!bracket && depth == 0 && (c == ' ' || c == '\t' || c == '\n')) {
            flush();
            continue;
        }
        if (c == '(') ++depth;
        if (c == ')') --depth;
        cur += c;
        if (c == ']' && bracket) {
            bracket = false;
            flush();
        }
    }
    flush();
    return tokens;
}

// Whether the token is `name(...)`, and what stands between the brackets.
bool functionOf(const std::string& token, std::string_view name, std::string& inside) {
    if (token.size() < name.size() + 2 || token.compare(0, name.size(), name) != 0 || token[name.size()] != '(' ||
        token.back() != ')')
        return false;
    inside = token.substr(name.size() + 1, token.size() - name.size() - 2);
    return true;
}

// Splits at the first comma outside functions.
bool splitComma(const std::string& s, std::string& first, std::string& second) {
    int depth = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '(') ++depth;
        else if (s[i] == ')') --depth;
        else if (s[i] == ',' && depth == 0) {
            first = trimmed(std::string_view(s).substr(0, i));
            second = trimmed(std::string_view(s).substr(i + 1));
            return true;
        }
    }
    return false;
}

TrackBreadth breadthOf(const std::string& token, float available, float fontSize) {
    if (token == "auto") return {Kind::Auto, 0};
    if (token == "min-content") return {Kind::MinContent, 0};
    if (token == "max-content") return {Kind::MaxContent, 0};
    if (token.size() > 2 && token.ends_with("fr")) {
        char* end = nullptr;
        const float v = std::strtof(token.c_str(), &end);
        if (end == token.c_str() + token.size() - 2) return {Kind::Fr, std::isfinite(v) ? std::max(0.0f, v) : 0.0f};
    }
    if (available < 0 && token.find('%') != std::string::npos) return {Kind::Auto, 0};
    const float v = resolveLength(token, std::max(0.0f, available), fontSize);
    return {Kind::Length, std::isfinite(v) ? std::max(0.0f, v) : 0.0f};
}

TrackSize trackOf(const std::string& token, float available, float fontSize) {
    TrackSize t;
    std::string inside;
    if (functionOf(token, "fit-content", inside)) {
        inside = trimmed(inside);
        if (available < 0 && inside.find('%') != std::string::npos) t.max.kind = Kind::MaxContent;
        else t.fitLimit = std::max(0.0f, resolveLength(inside, std::max(0.0f, available), fontSize));
        return t;
    }
    std::string lo, hi;
    if (functionOf(token, "minmax", inside) && splitComma(inside, lo, hi)) {
        t.min = breadthOf(lo, available, fontSize);
        t.max = breadthOf(hi, available, fontSize);
        if (t.min.kind == Kind::Fr) t.min = {Kind::Auto, 0};
        return t;
    }
    t.max = breadthOf(token, available, fontSize);
    // `1fr` is minmax(auto, 1fr).
    t.min = t.max.kind == Kind::Fr ? TrackBreadth{Kind::Auto, 0} : t.max;
    return t;
}

// What a track counts for in how often a pattern repeats: its definite
// maximum, else minimum (CSS Grid 2 §7.2.3.2).
float repeatSize(const TrackSize& t) {
    if (t.max.kind == Kind::Length)
        return t.min.kind == Kind::Length ? std::max(t.max.value, t.min.value) : t.max.value;
    return t.min.kind == Kind::Length ? t.min.value : 0.0f;
}

int trackCount(const std::vector<std::string>& tokens) {
    return static_cast<int>(std::count_if(tokens.begin(), tokens.end(),
                                          [](const std::string& t) { return t.front() != '['; }));
}

}  // namespace

ParsedTracks parseTracks(const std::string& value, float available, float fontSize, float gap, RepeatRoom room) {
    ParsedTracks out;
    out.names.emplace_back();
    if (value.empty() || value == "none") return out;
    const auto tokens = tokenize(value);
    if (tokens.empty() || tokens.front() == "subgrid" || tokens.front() == "masonry") return out;
    out.percent = value.find('%') != std::string::npos;

    const auto put = [&](const std::string& token) {
        if (token.front() == '[') {
            std::istringstream in(token.substr(1, token.size() - 2));
            for (std::string n; in >> n;) out.names.back().push_back(n);
        } else if (static_cast<int>(out.tracks.size()) < kMaxTracks) {
            out.tracks.push_back(trackOf(token, available, fontSize));
            out.names.emplace_back();
        }
    };

    // The size and number of the tracks beside the auto-repeat at `skip`.
    const auto othersSize = [&](size_t skip, int& count) {
        float sum = 0;
        for (size_t i = 0; i < tokens.size(); ++i) {
            if (i == skip || tokens[i].front() == '[') continue;
            std::string inside, times, pattern;
            if (functionOf(tokens[i], "repeat", inside) && splitComma(inside, times, pattern)) {
                const int n = std::clamp(std::atoi(times.c_str()), 1, kMaxTracks);
                for (const auto& t : tokenize(pattern)) {
                    if (t.front() == '[') continue;
                    sum += static_cast<float>(n) * repeatSize(trackOf(t, available, fontSize));
                    count += n;
                }
                continue;
            }
            sum += repeatSize(trackOf(tokens[i], available, fontSize));
            ++count;
        }
        return sum;
    };

    for (size_t i = 0; i < tokens.size(); ++i) {
        std::string inside, times, pattern;
        if (!functionOf(tokens[i], "repeat", inside) || !splitComma(inside, times, pattern)) {
            put(tokens[i]);
            continue;
        }
        const auto repeated = tokenize(pattern);
        const int each = std::max(1, trackCount(repeated));
        int count = 1;
        const bool fit = times == "auto-fit";
        if (fit || times == "auto-fill") {
            int others = 0;
            const float taken = othersSize(i, others);
            float one = 0;
            for (const auto& t : repeated)
                if (t.front() != '[') one += std::max(1.0f, repeatSize(trackOf(t, available, fontSize)));
            const double step = static_cast<double>(one) + static_cast<double>(each) * gap;
            const auto reps = [&](float size) {
                return (static_cast<double>(size) - taken - static_cast<double>(gap) * (others - 1)) / step;
            };
            const double most = kMaxTracks / each;
            if (room.most >= 0) count = static_cast<int>(std::clamp(std::floor(reps(room.most) + 1e-4), 1.0, most));
            else if (room.least >= 0) count = static_cast<int>(std::clamp(std::ceil(reps(room.least) - 1e-4), 1.0, most));
            if (fit) {
                out.autoBegin = static_cast<int>(out.tracks.size());
                out.autoEnd = out.autoBegin + count * each;
            }
        } else {
            count = std::clamp(std::atoi(times.c_str()), 1, std::max(1, kMaxTracks / each));
        }
        for (int r = 0; r < count; ++r)
            for (const auto& t : repeated) put(t);
    }
    return out;
}

ParsedAreas parseAreas(const std::string& value) {
    ParsedAreas out;
    if (value.empty() || value == "none") return out;
    std::vector<std::vector<std::string>> rows;
    for (size_t pos = 0;;) {
        const size_t open = value.find_first_of("\"'", pos);
        if (open == std::string::npos) break;
        const size_t close = value.find(value[open], open + 1);
        if (close == std::string::npos) break;
        std::vector<std::string> cells;
        std::string cur;
        // A run of dots is one empty cell, whatever stands beside it.
        for (size_t i = open + 1; i <= close; ++i) {
            const char c = i < close ? value[i] : ' ';
            const bool space = c == ' ' || c == '\t' || c == '\n';
            if (!cur.empty() && (space || (c == '.') != (cur[0] == '.'))) {
                cells.push_back(cur);
                cur.clear();
            }
            if (!space) cur += c;
        }
        if (cells.empty()) return {};
        rows.push_back(std::move(cells));
        pos = close + 1;
    }
    if (rows.empty()) return out;
    size_t named = 0;
    for (size_t r = 0; r < rows.size(); ++r) {
        if (rows[r].size() != rows[0].size()) return {};
        for (size_t c = 0; c < rows[r].size(); ++c) {
            if (rows[r][c][0] == '.') continue;
            ++named;
            const int row = static_cast<int>(r), col = static_cast<int>(c);
            const auto [it, first] = out.areas.try_emplace(rows[r][c], GridArea{row, col, row + 1, col + 1});
            if (first) continue;
            GridArea& a = it->second;
            a.rowStart = std::min(a.rowStart, row);
            a.colStart = std::min(a.colStart, col);
            a.rowEnd = std::max(a.rowEnd, row + 1);
            a.colEnd = std::max(a.colEnd, col + 1);
        }
    }
    // Every area is a filled rectangle, or the value is not one.
    size_t covered = 0;
    for (const auto& [name, a] : out.areas)
        covered += static_cast<size_t>(a.rowEnd - a.rowStart) * static_cast<size_t>(a.colEnd - a.colStart);
    if (covered != named) return {};
    out.rows = static_cast<int>(rows.size());
    out.columns = static_cast<int>(rows[0].size());
    return out;
}

} // namespace htmlayout::layout
