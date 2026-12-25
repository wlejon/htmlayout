#pragma once
// text-transform: Unicode case mapping with what Turkish, Greek, Dutch and
// Lithuanian ask for, and the full-width and full-size kana forms.
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace htmlayout::layout {

struct TransformContext {
    std::string lang;             // the content language's first subtag, in lower case
    bool insideWord = false;      // the text goes on a word begun before it
    bool preservedSpaces = false; // its spaces do not collapse: full-width widens them
};

struct TransformedText {
    std::string text;
    // For each byte of `text` and its end the byte of the source it came from;
    // empty when every byte stayed where it was.
    std::vector<uint32_t> source;

    uint32_t sourceOf(size_t at) const {
        return source.empty() ? static_cast<uint32_t>(at) : source[at < source.size() ? at : source.size() - 1];
    }
};

// `transform` as text-transform is written ("uppercase full-width").
TransformedText transformText(std::string_view text, std::string_view transform, const TransformContext& context = {});

// Whether a word that has reached the end of `text` goes on in what follows.
bool endsInsideWord(std::string_view text);

// The one upper or lower case character of `cp`, or `cp`.
uint32_t upperCase(uint32_t cp);
uint32_t lowerCase(uint32_t cp);
// A letter, a digit or a mark: what `capitalize` counts as part of a word.
bool isWordCharacter(uint32_t cp);

void appendUtf8(std::string& out, uint32_t cp);

}  // namespace htmlayout::layout
