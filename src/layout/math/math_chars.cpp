#include "layout/math/math_chars.h"

#include <cstdint>
#include <iterator>
#include <utility>

namespace htmlayout::layout::math {

std::u32string decodeUtf8(std::string_view s) {
    std::u32string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        const auto b = static_cast<unsigned char>(s[i]);
        const int extra = b < 0x80 ? 0 : (b >> 5) == 6 ? 1 : (b >> 4) == 14 ? 2 : (b >> 3) == 30 ? 3 : -1;
        if (extra < 0 || i + static_cast<size_t>(extra) >= s.size()) {
            out.push_back(0xFFFD);
            ++i;
            continue;
        }
        char32_t c = extra == 0 ? b : b & (0x3F >> extra);
        for (int k = 1; k <= extra; ++k)
            c = (c << 6) | (static_cast<unsigned char>(s[i + static_cast<size_t>(k)]) & 0x3F);
        out.push_back(c);
        i += static_cast<size_t>(extra) + 1;
    }
    return out;
}

void appendUtf8(std::string& out, char32_t c) {
    if (c < 0x80) {
        out += static_cast<char>(c);
    } else if (c < 0x800) {
        out += static_cast<char>(0xC0 | (c >> 6));
        out += static_cast<char>(0x80 | (c & 0x3F));
    } else if (c < 0x10000) {
        out += static_cast<char>(0xE0 | (c >> 12));
        out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (c & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (c >> 18));
        out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (c & 0x3F));
    }
}

namespace {

// Where each variant's capitals, Greek capitals and digits start; 0 for none.
// The small letters follow the capitals.
struct VariantRow {
    std::string_view name;
    char32_t latin, greek, digits;
};
constexpr VariantRow kVariants[] = {
    {"bold", 0x1D400, 0x1D6A8, 0x1D7CE},
    {"italic", 0x1D434, 0x1D6E2, 0},
    {"bold-italic", 0x1D468, 0x1D71C, 0x1D7CE},
    {"script", 0x1D49C, 0, 0},
    {"bold-script", 0x1D4D0, 0, 0x1D7CE},
    {"fraktur", 0x1D504, 0, 0},
    {"double-struck", 0x1D538, 0, 0x1D7D8},
    {"bold-fraktur", 0x1D56C, 0, 0x1D7CE},
    {"sans-serif", 0x1D5A0, 0, 0x1D7E2},
    {"bold-sans-serif", 0x1D5D4, 0x1D756, 0x1D7EC},
    {"sans-serif-italic", 0x1D608, 0, 0x1D7E2},
    {"sans-serif-bold-italic", 0x1D63C, 0x1D790, 0x1D7EC},
    {"monospace", 0x1D670, 0, 0x1D7F6},
};

// Letters that had a character before the block was added, whose place in it
// is empty.
constexpr std::pair<char32_t, char32_t> kElsewhere[] = {
    {0x1D455, 0x210E}, {0x1D49D, 0x212C}, {0x1D4A0, 0x2130}, {0x1D4A1, 0x2131}, {0x1D4A3, 0x210B}, {0x1D4A4, 0x2110},
    {0x1D4A7, 0x2112}, {0x1D4A8, 0x2133}, {0x1D4AD, 0x211B}, {0x1D4BA, 0x212F}, {0x1D4BC, 0x210A}, {0x1D4C4, 0x2134},
    {0x1D506, 0x212D}, {0x1D50B, 0x210C}, {0x1D50C, 0x2111}, {0x1D515, 0x211C}, {0x1D51D, 0x2128}, {0x1D53A, 0x2102},
    {0x1D53F, 0x210D}, {0x1D545, 0x2115}, {0x1D547, 0x2119}, {0x1D548, 0x211A}, {0x1D549, 0x211D}, {0x1D551, 0x2124},
};

// The Greek symbols after the letters of each Greek alphabet, in its order
// from offset 51.
constexpr char32_t kGreekSymbols[] = {0x2202, 0x03F5, 0x03D1, 0x03F0, 0x03D5, 0x03F1, 0x03D6};

}  // namespace

char32_t mathVariant(char32_t c, std::string_view variant) {
    const VariantRow* row = nullptr;
    for (const VariantRow& v : kVariants)
        if (v.name == variant) row = &v;
    if (!row) return c;

    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) {
        const char32_t at = row->latin + (c <= 'Z' ? c - 'A' : c - 'a' + 26);
        for (const auto& [hole, there] : kElsewhere)
            if (hole == at) return there;
        return at;
    }
    if (c >= '0' && c <= '9') return row->digits ? row->digits + (c - '0') : c;
    if (c == 0x0131) return variant == "italic" ? char32_t(0x1D6A4) : c;
    if (c == 0x0237) return variant == "italic" ? char32_t(0x1D6A5) : c;
    if (variant == "bold" && (c == 0x03DC || c == 0x03DD)) return 0x1D7CA + (c - 0x03DC);
    if (!row->greek) return c;
    if (c >= 0x0391 && c <= 0x03A9 && c != 0x03A2) return row->greek + (c - 0x0391);
    if (c == 0x03F4) return row->greek + 17;
    if (c == 0x2207) return row->greek + 25;
    if (c >= 0x03B1 && c <= 0x03C9) return row->greek + 26 + (c - 0x03B1);
    for (size_t i = 0; i < std::size(kGreekSymbols); ++i)
        if (kGreekSymbols[i] == c) return row->greek + 51 + static_cast<char32_t>(i);
    return c;
}

char32_t mirrored(char32_t c) {
    static constexpr std::pair<char32_t, char32_t> kPairs[] = {
        {'(', ')'},       {'<', '>'},       {'[', ']'},       {'{', '}'},       {0x00AB, 0x00BB}, {0x2039, 0x203A},
        {0x2208, 0x220B}, {0x2209, 0x220C}, {0x220A, 0x220D}, {0x2243, 0x22CD}, {0x2252, 0x2253}, {0x2254, 0x2255},
        {0x2264, 0x2265}, {0x2266, 0x2267}, {0x2268, 0x2269}, {0x226A, 0x226B}, {0x226E, 0x226F}, {0x2270, 0x2271},
        {0x2272, 0x2273}, {0x2274, 0x2275}, {0x2276, 0x2277}, {0x2278, 0x2279}, {0x227A, 0x227B}, {0x227C, 0x227D},
        {0x227E, 0x227F}, {0x2280, 0x2281}, {0x2282, 0x2283}, {0x2284, 0x2285}, {0x2286, 0x2287}, {0x2288, 0x2289},
        {0x228A, 0x228B}, {0x228F, 0x2290}, {0x2291, 0x2292}, {0x22A2, 0x22A3}, {0x22B0, 0x22B1}, {0x22B2, 0x22B3},
        {0x22B4, 0x22B5}, {0x22B6, 0x22B7}, {0x22C9, 0x22CA}, {0x22CB, 0x22CC}, {0x22D0, 0x22D1}, {0x22D6, 0x22D7},
        {0x22D8, 0x22D9}, {0x22DA, 0x22DB}, {0x22DC, 0x22DD}, {0x22DE, 0x22DF}, {0x2308, 0x2309}, {0x230A, 0x230B},
        {0x2329, 0x232A}, {0x2772, 0x2773}, {0x27E6, 0x27E7}, {0x27E8, 0x27E9}, {0x27EA, 0x27EB}, {0x27EC, 0x27ED},
        {0x27EE, 0x27EF}, {0x2983, 0x2984}, {0x2985, 0x2986}, {0x2987, 0x2988}, {0x2989, 0x298A}, {0x2A7D, 0x2A7E},
        {0x2AAF, 0x2AB0},
    };
    for (const auto& [a, b] : kPairs) {
        if (c == a) return b;
        if (c == b) return a;
    }
    return c;
}

}  // namespace htmlayout::layout::math
