#pragma once
// The characters of mathematical tokens: UTF-8 in and out, the Mathematical
// Alphanumeric Symbols that mathvariant and text-transform: math-auto stand
// for, and the mirror images of fences and relations in right-to-left math.

#include <string>
#include <string_view>

namespace htmlayout::layout::math {

std::u32string decodeUtf8(std::string_view s);
void appendUtf8(std::string& out, char32_t c);

// `c` in a mathvariant ("bold", "double-struck", "fraktur", ...), or `c`
// itself where the variant has no character for it. "normal" and an unknown
// name change nothing.
char32_t mathVariant(char32_t c, std::string_view variant);

// The character that mirrors `c`, or `c`.
char32_t mirrored(char32_t c);

}  // namespace htmlayout::layout::math
