#include "layout/counter_style.h"

#include <algorithm>
#include <cctype>
#include <utility>

namespace htmlayout::layout {
namespace {

// a..z, aa, ab, ... over `count` letters from `first`.
std::string alphabetic(int n, char32_t first, int count) {
    std::u32string s;
    for (; n > 0; n = (n - 1) / count) s.insert(s.begin(), first + static_cast<char32_t>((n - 1) % count));
    std::string out;
    for (char32_t c : s) {
        if (c < 0x80) out += static_cast<char>(c);
        else { out += static_cast<char>(0xC0 | (c >> 6)); out += static_cast<char>(0x80 | (c & 0x3F)); }
    }
    return out;
}

std::string roman(int n) {
    static constexpr std::pair<int, const char*> kParts[] = {
        {1000, "m"}, {900, "cm"}, {500, "d"}, {400, "cd"}, {100, "c"}, {90, "xc"}, {50, "l"},
        {40, "xl"},  {10, "x"},   {9, "ix"},  {5, "v"},    {4, "iv"},  {1, "i"}};
    std::string s;
    for (const auto& [value, letters] : kParts)
        for (; n >= value; n -= value) s += letters;
    return s;
}

std::string upper(std::string s) {
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

} // namespace

std::string counterText(int value, std::string_view style) {
    while (!style.empty() && std::isspace(static_cast<unsigned char>(style.front()))) style.remove_prefix(1);
    while (!style.empty() && std::isspace(static_cast<unsigned char>(style.back()))) style.remove_suffix(1);
    if (style == "none") return {};
    if (style == "disc") return "\u2022";
    if (style == "circle") return "\u25E6";
    if (style == "square") return "\u25AA";
    if (style == "decimal-leading-zero" && value > -10 && value < 10)
        return (value < 0 ? "-0" : "0") + std::to_string(value < 0 ? -value : value);
    if (value > 0) {
        if (style == "lower-alpha" || style == "lower-latin") return alphabetic(value, U'a', 26);
        if (style == "upper-alpha" || style == "upper-latin") return alphabetic(value, U'A', 26);
        if (value < 4000 && style == "lower-roman") return roman(value);
        if (value < 4000 && style == "upper-roman") return upper(roman(value));
        if (style == "lower-greek") {
            // No final sigma among the 24.
            std::string out;
            for (int n = value; n > 0; n = (n - 1) / 24) {
                const int i = (n - 1) % 24;
                out.insert(0, alphabetic(1, static_cast<char32_t>(0x3B1 + i + (i >= 17 ? 1 : 0)), 1));
            }
            return out;
        }
    }
    return std::to_string(value);
}

} // namespace htmlayout::layout
