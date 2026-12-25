#pragma once
// What goes by the family of a font: @font-palette-values and
// @font-feature-values, the properties that name what they declare
// (font-palette, font-variant-alternates), and font-size-adjust (CSS Fonts 4
// §4.7, §6.9, §9; CSS Fonts 5 §2.1).
#include "css/color.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace htmlayout::css {

// @font-palette-values --name { font-family: A, B; base-palette: 1; override-colors: 0 red }
struct FontPaletteRule {
    // The first palette of the font meant for a light, or a dark, background.
    static constexpr int kLight = -1, kDark = -2;

    std::string name;  // with its dashes
    std::vector<std::string> families;
    int base = 0;      // the font's palette it starts from, or kLight or kDark
    std::vector<std::pair<uint32_t, Color>> overrides;  // by place in the palette
    std::vector<std::string> mediaConditions;           // the enclosing @media, all of which must match

    bool operator==(const FontPaletteRule&) const = default;
};

// @font-feature-values A, B { @styleset { nice: 1 3; } @swash { flowing: 2; } }
struct FontFeatureValuesRule {
    struct Entry {
        std::string of;    // "styleset", "swash", ...
        std::string name;
        std::vector<uint32_t> values;
        bool operator==(const Entry&) const = default;
    };
    std::vector<std::string> families;
    std::vector<Entry> entries;
    std::vector<std::string> mediaConditions;

    bool operator==(const FontFeatureValuesRule&) const = default;
};

// The rule a prelude and its block give, or false. A palette's block comes as
// its descriptors, the other's as its text.
bool parseFontPaletteRule(std::string_view prelude, const std::vector<std::pair<std::string, std::string>>& descriptors,
                          FontPaletteRule& out);
bool parseFontFeatureValuesRule(std::string_view prelude, std::string_view body, FontFeatureValuesRule& out);

// Whether the value is a font-palette: normal, light, dark or a --name.
bool isFontPalette(std::string_view value);
// The palette `value` picks for a family, the last rule for both winning. None
// for normal, and for a name no rule has for the family.
std::optional<FontPaletteRule> fontPaletteFor(std::string_view value, std::string_view family,
                                              const std::vector<FontPaletteRule>& rules);

// The names a font-variant-alternates value uses, "styleset:nice|round;swash:flowing";
// empty for none.
std::string alternateNames(std::string_view value);
// The OpenType features those are in a family, "ss01=1,ss03=1,swsh=2,cswh=2".
std::string alternateFeatures(std::string_view names, std::string_view family,
                              const std::vector<FontFeatureValuesRule>& rules);

// font-size-adjust: the size is such that `metric` is `value` of the font-size.
struct FontSizeAdjust {
    enum class Metric : uint8_t { ExHeight, CapHeight, ChWidth, IcWidth, IcHeight };
    static constexpr float kFromFont = -1;  // what it is in the first font of the list
    static constexpr float kNone = -2;

    Metric metric = Metric::ExHeight;
    float value = kNone;
};
// None for what is no font-size-adjust.
std::optional<FontSizeAdjust> parseFontSizeAdjust(std::string_view value);
// As an entry of a feature list has it, "0:0.5".
std::string fontSizeAdjustText(const FontSizeAdjust& adjust);
FontSizeAdjust fontSizeAdjustFrom(std::string_view text);

}  // namespace htmlayout::css
