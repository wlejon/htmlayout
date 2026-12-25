#pragma once
// The descriptors of an @font-face rule (CSS Fonts 4 §4), which a script's
// FontFace takes too.
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace htmlayout::css {

struct UnicodeRange {
    uint32_t first = 0, last = 0;  // both in it
    bool operator==(const UnicodeRange&) const = default;
};

struct FontFaceDescriptors {
    int weight = 400;     // font-weight, 1 to 1000
    int weightMax = 400;  // the end of a range ("100 900"); `weight` for a single one
    float stretch = 100, stretchMax = 100;  // font-stretch in percent, a range the same way
    bool italic = false;  // font-style: italic or oblique
    // unicode-range, sorted and joined; empty: every character.
    std::vector<UnicodeRange> unicodeRange;
    float sizeAdjust = 1;  // size-adjust, of 1
    // ascent-override and the like, of the font size; below 0: the font's own.
    float ascentOverride = -1, descentOverride = -1, lineGapOverride = -1;
    std::string display = "auto";  // font-display
    std::string featureSettings;   // font-feature-settings; empty for normal
    std::string variationSettings; // font-variation-settings; empty for normal

    bool operator==(const FontFaceDescriptors&) const = default;
};

// Takes one descriptor's value. False, with nothing changed, for a name that is
// none of those above and for a value it does not have.
bool readFontFaceDescriptor(std::string_view name, std::string_view value, FontFaceDescriptors& out);

// "U+0-FF, u+4??": sorted, those that touch joined. False for what is no
// unicode-range.
bool parseUnicodeRange(std::string_view value, std::vector<UnicodeRange>& out);
// As CSSOM writes them, "U+0-FF, U+400-4FF"; "U+0-10FFFF" for none.
std::string unicodeRangeText(const std::vector<UnicodeRange>& ranges);

// Whether a face with these ranges is for `c`.
bool coversCharacter(const std::vector<UnicodeRange>& ranges, uint32_t c);

}  // namespace htmlayout::css
