#include "layout/math/math_operators.h"

#include <cstddef>
#include <optional>

namespace htmlayout::layout::math {

namespace {

struct Range {
    char32_t first, last;
};

template <size_t N>
bool in(const Range (&ranges)[N], char32_t c) {
    for (const Range& r : ranges)
        if (c >= r.first && c <= r.last) return true;
    return false;
}

// Arrows between two things.
constexpr Range kArrows[] = {
    {0x2190, 0x21FF}, {0x27F0, 0x27F1}, {0x27F5, 0x27FF}, {0x2900, 0x297F}, {0x2B00, 0x2B11},
    {0x2B30, 0x2B4F}, {0x2B5A, 0x2B73}, {0x2B76, 0x2B95}, {0x1F800, 0x1F8AD},
};
constexpr Range kVerticalArrows[] = {
    {0x2191, 0x2191}, {0x2193, 0x2193}, {0x2195, 0x2195}, {0x219F, 0x219F}, {0x21A1, 0x21A1},
    {0x21A5, 0x21A5}, {0x21A7, 0x21A8}, {0x21B0, 0x21B3}, {0x21BE, 0x21BF}, {0x21C2, 0x21C3},
    {0x21C5, 0x21C5}, {0x21C8, 0x21C8}, {0x21CA, 0x21CA}, {0x21D1, 0x21D1}, {0x21D3, 0x21D3},
    {0x21D5, 0x21D5}, {0x21DE, 0x21DF}, {0x21E1, 0x21E1}, {0x21E3, 0x21E3}, {0x21E7, 0x21E7},
    {0x21E9, 0x21EF}, {0x21F3, 0x21F3}, {0x21F5, 0x21F5}, {0x27F0, 0x27F1}, {0x2908, 0x290B},
    {0x2912, 0x2913}, {0x2949, 0x2949}, {0x294C, 0x294D}, {0x294F, 0x294F}, {0x2951, 0x2951},
    {0x2954, 0x2955}, {0x2958, 0x2959}, {0x295C, 0x295D}, {0x2960, 0x2961}, {0x2963, 0x2963},
    {0x2965, 0x2965}, {0x296E, 0x296F}, {0x2B06, 0x2B07}, {0x2B0D, 0x2B0D},
};

// Added together: + and its like.
constexpr Range kAdditive[] = {
    {'+', '+'},       {'-', '-'},       {'/', '/'},       {0x00B1, 0x00B1}, {0x2044, 0x2044}, {0x2212, 0x2216},
    {0x2227, 0x222A}, {0x2236, 0x2236}, {0x2238, 0x2238}, {0x228C, 0x228E}, {0x2293, 0x2296}, {0x2298, 0x2298},
    {0x229D, 0x229F}, {0x22BB, 0x22BD}, {0x22CE, 0x22CF}, {0x22D2, 0x22D3}, {0x2305, 0x2306}, {0x27C7, 0x27C7},
    {0x27D1, 0x27D2}, {0x29B8, 0x29BA}, {0x29BC, 0x29BC}, {0x29C4, 0x29C5}, {0x29F5, 0x29FB}, {0x2A1F, 0x2A2E},
    {0x2A38, 0x2A3A}, {0x2A3E, 0x2A3E}, {0x2A40, 0x2A4F}, {0x2A51, 0x2A63}, {0x2ADB, 0x2ADB},
};
// Multiplied together.
constexpr Range kMultiplicative[] = {
    {'%', '%'},       {'*', '*'},       {'.', '.'},       {'?', '?'},       {'@', '@'},       {'^', '^'},
    {0x00B7, 0x00B7}, {0x00D7, 0x00D7}, {0x00F7, 0x00F7}, {0x2022, 0x2022}, {0x2043, 0x2043}, {0x2217, 0x2219},
    {0x2240, 0x2240}, {0x2297, 0x2297}, {0x2299, 0x229B}, {0x22A0, 0x22A1}, {0x22BA, 0x22BA}, {0x22C4, 0x22C7},
    {0x22C9, 0x22CC}, {0x2A2F, 0x2A37}, {0x2A3B, 0x2A3D}, {0x2A3F, 0x2A3F}, {0x2A50, 0x2A50}, {0x2A64, 0x2A65},
    {0x2ADC, 0x2ADD}, {0x2AFE, 0x2AFE},
};
// Set tight between its operands: the invisible operators, a subscript's
// underscore.
constexpr Range kTight[] = {{'\\', '\\'}, {'_', '_'}, {0x2061, 0x2064}, {0x2206, 0x2206}};

constexpr Range kPrefixSigns[] = {
    {'!', '!'},       {'+', '+'},       {'-', '-'},       {0x00AC, 0x00AC}, {0x00B1, 0x00B1}, {0x2018, 0x2018},
    {0x201C, 0x201C}, {0x2200, 0x2201}, {0x2203, 0x2204}, {0x2207, 0x2207}, {0x2212, 0x2213}, {0x221F, 0x2222},
    {0x2234, 0x2235}, {0x223C, 0x223C}, {0x22BE, 0x22BF}, {0x2310, 0x2310}, {0x2319, 0x2319}, {0x2795, 0x2796},
    {0x27C0, 0x27C0}, {0x299B, 0x29AF}, {0x2AEC, 0x2AED},
};
constexpr Range kDifferentials[] = {{0x2145, 0x2146}, {0x2202, 0x2202}, {0x221A, 0x221C}};

constexpr Range kPostfixSigns[] = {
    {'!', '!'},       {'"', '"'},       {'%', '\''},      {'`', '`'},       {0x00A8, 0x00A8}, {0x00B0, 0x00B0},
    {0x00B2, 0x00B4}, {0x00B8, 0x00B9}, {0x02CA, 0x02CB}, {0x02D8, 0x02DA}, {0x02DD, 0x02DD}, {0x0311, 0x0311},
    {0x2019, 0x201B}, {0x201D, 0x201F}, {0x2032, 0x2037}, {0x2057, 0x2057}, {0x20DB, 0x20DC}, {0x23CD, 0x23CD},
};
// Marks that stretch over or under their base.
constexpr Range kWideAccents[] = {
    {'^', '_'},       {'~', '~'},       {0x00AF, 0x00AF}, {0x02C6, 0x02C7}, {0x02C9, 0x02C9}, {0x02CD, 0x02CD},
    {0x02DC, 0x02DC}, {0x02F7, 0x02F7}, {0x0302, 0x0302}, {0x203E, 0x203E}, {0x2322, 0x2323}, {0x23B4, 0x23B5},
    {0x23DC, 0x23E1}, {0x1EEF0, 0x1EEF1},
};

constexpr Range kIntegrals[] = {{0x222B, 0x2233}, {0x2A0B, 0x2A1C}};
constexpr Range kSums[] = {
    {0x220F, 0x2211}, {0x22C0, 0x22C3}, {0x2A00, 0x2A0A}, {0x2A1D, 0x2A1E}, {0x2AFC, 0x2AFC}, {0x2AFF, 0x2AFF},
};

constexpr char32_t kOpen[] = {
    '(',    '[',    '{',    0x2308, 0x230A, 0x2329, 0x2772, 0x27E6, 0x27E8, 0x27EA, 0x27EC, 0x27EE,
    0x2980, 0x2983, 0x2985, 0x2987, 0x2989, 0x298B, 0x298D, 0x298F, 0x2991, 0x2993, 0x2995, 0x2997,
    0x2999, 0x29D8, 0x29DA, 0x29FC,
};
constexpr char32_t kClose[] = {
    ')',    ']',    '}',    0x2309, 0x230B, 0x232A, 0x2773, 0x27E7, 0x27E9, 0x27EB, 0x27ED, 0x27EF,
    0x2980, 0x2984, 0x2986, 0x2988, 0x298A, 0x298C, 0x298E, 0x2990, 0x2992, 0x2994, 0x2996, 0x2998,
    0x2999, 0x29D9, 0x29DB, 0x29FD,
};
bool isBar(char32_t c) { return c == '|' || c == 0x2016 || c == 0x2980; }

template <size_t N>
bool contains(const char32_t (&list)[N], char32_t c) {
    for (char32_t x : list)
        if (x == c) return true;
    return false;
}

OperatorEntry spaced(float l, float r) {
    OperatorEntry e;
    e.lspace = l / 18;
    e.rspace = r / 18;
    return e;
}

OperatorEntry fence() {
    OperatorEntry e = spaced(0, 0);
    e.stretchy = e.symmetric = e.fence = true;
    return e;
}

std::optional<OperatorEntry> infix(char32_t c) {
    // Among the relations by number, but not one of them.
    if (in(kIntegrals, c) || in(kSums, c)) return std::nullopt;
    if (in(kArrows, c)) {
        OperatorEntry e;
        e.stretchy = true;
        return e;
    }
    if (c == ',' || c == ';' || c == 0x2063) {
        OperatorEntry e = spaced(0, c == 0x2063 ? 0.0f : 3.0f);
        e.separator = true;
        return e;
    }
    if (c == ':') return spaced(0, 3);
    if (in(kTight, c)) return spaced(0, 0);
    if (in(kAdditive, c)) return spaced(4, 4);
    if (in(kMultiplicative, c)) return spaced(3, 3);
    if (isBar(c)) {
        OperatorEntry e;
        e.stretchy = e.symmetric = e.fence = true;
        return e;
    }
    // Relations.
    if (c == '<' || c == '=' || c == '>' || (c >= 0x2208 && c <= 0x220D) || (c >= 0x221D && c <= 0x22FF) ||
        (c >= 0x2A66 && c <= 0x2AFB) || c == 0x2AFD)
        return OperatorEntry{};
    return std::nullopt;
}

std::optional<OperatorEntry> prefix(char32_t c) {
    if (contains(kOpen, c) || isBar(c)) return fence();
    if (in(kIntegrals, c)) {
        OperatorEntry e = spaced(3, 3);
        e.symmetric = e.largeop = true;
        return e;
    }
    if (in(kSums, c)) {
        OperatorEntry e = spaced(3, 3);
        e.symmetric = e.largeop = e.movablelimits = true;
        return e;
    }
    if (in(kDifferentials, c)) return spaced(3, 0);
    if (in(kPrefixSigns, c)) return spaced(0, 0);
    return std::nullopt;
}

std::optional<OperatorEntry> postfix(char32_t c) {
    if (contains(kClose, c) || isBar(c)) return fence();
    if (in(kWideAccents, c)) {
        OperatorEntry e = spaced(0, 0);
        e.stretchy = true;
        return e;
    }
    if (in(kPostfixSigns, c)) return spaced(0, 0);
    return std::nullopt;
}

}  // namespace

OperatorEntry operatorEntry(char32_t c, Form form) {
    std::optional<OperatorEntry> e = form == Form::Infix    ? infix(c)
                                     : form == Form::Prefix ? prefix(c)
                                                            : postfix(c);
    if (!e) e = infix(c);
    if (!e) e = postfix(c);
    if (!e) e = prefix(c);
    return e.value_or(OperatorEntry{});
}

OperatorEntry operatorEntry(char32_t first, char32_t second, Form form) {
    if (first == second) {
        switch (first) {
        case '&': return spaced(4, 4);
        case '*': return spaced(3, 3);
        case '!': case '+': case '-': return spaced(0, 0);
        case '|': return form == Form::Infix ? OperatorEntry{} : spaced(0, 0);
        default: break;
        }
    }
    if (first == '<' && second == '>') return spaced(3, 3);
    return {};
}

bool stretchesHorizontally(char32_t c) {
    if (in(kArrows, c)) return !in(kVerticalArrows, c);
    return c == '=' || c == '-' || c == 0x2212 || c == 0x2015 || c == 0x2017 || in(kWideAccents, c);
}

bool isAccentOperator(char32_t c) {
    return c != '_' && (in(kWideAccents, c) || (in(kPostfixSigns, c) && c >= 0x00A8 && c < 0x2000) || c == '`' ||
                        c == 0x20DB || c == 0x20DC);
}

}  // namespace htmlayout::layout::math
