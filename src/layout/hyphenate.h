#pragma once
#include <cstdint>
#include <string_view>
#include <vector>

namespace htmlayout::layout {

// Where an English word may be divided. `word` is ASCII letters only; each
// value put in `points` is the byte offset of the letter that would start the
// next line, ascending. The division is that of TeX's patterns for American
// English (data/hyph-en-us.tex).
void hyphenateEnglish(std::string_view word, std::vector<uint32_t>& points);

// Whether there are rules for a language ("de", "pt-BR"), and a word divided
// by them: UTF-8 letters, and points as above (hyphenate_languages.cpp).
bool canHyphenate(std::string_view lang);
void hyphenateWord(std::string_view word, std::string_view lang, std::vector<uint32_t>& points);

} // namespace htmlayout::layout
