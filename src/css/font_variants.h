#pragma once
// The font-variant longhands (CSS Fonts 4 §6), font-synthesis and what picks a
// font's design, as what a shaper is asked for.
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace htmlayout::css {

// Computed values; an empty one is the initial value. The text they point at
// has to outlive this.
struct FontVariants {
    std::string_view numeric;     // font-variant-numeric
    std::string_view ligatures;   // font-variant-ligatures
    std::string_view caps;        // font-variant-caps
    std::string_view eastAsian;   // font-variant-east-asian
    std::string_view position;    // font-variant-position
    std::string_view alternates;  // font-variant-alternates
    std::string_view synthesisWeight, synthesisStyle, synthesisSmallCaps;  // font-synthesis-*: auto or none
    std::string_view stretch;        // font-stretch
    std::string_view opticalSizing;  // font-optical-sizing
    std::string_view variations;     // font-variation-settings
    std::string_view sizeAdjust;     // font-size-adjust
    std::string_view palette;        // font-palette
    std::string_view style;          // font-style

    // Whether the font is to be a slanted one, italic or oblique.
    bool slanted() const { return style == "italic" || style.starts_with("oblique"); }

    FontVariants() = default;
    FontVariants(std::string_view numeric) : numeric(numeric) {}
    FontVariants(const char* numeric) : numeric(numeric) {}
    FontVariants(const std::string& numeric) : numeric(numeric) {}

    // Whether every one is at its initial value.
    bool initial() const;
    // All of them in one string, unlike that of any others.
    std::string key() const;
};

// The variants of a style: `get(name)` gives the property's value, as text that
// outlives the call.
template <class Get>
FontVariants fontVariantsOf(Get&& get) {
    FontVariants v;
    v.numeric = get("font-variant-numeric");
    v.ligatures = get("font-variant-ligatures");
    v.caps = get("font-variant-caps");
    v.eastAsian = get("font-variant-east-asian");
    v.position = get("font-variant-position");
    v.alternates = get("font-variant-alternates");
    v.synthesisWeight = get("font-synthesis-weight");
    v.synthesisStyle = get("font-synthesis-style");
    v.synthesisSmallCaps = get("font-synthesis-small-caps");
    v.stretch = get("font-stretch");
    v.opticalSizing = get("font-optical-sizing");
    v.variations = get("font-variation-settings");
    v.sizeAdjust = get("font-size-adjust");
    v.palette = get("font-palette");
    v.style = get("font-style");
    return v;
}

// The OpenType features the longhands select, by tag. One whose value is not
// valid selects none.
//   ligatures   common -> liga clig, discretionary -> dlig, historical -> hlig,
//               contextual -> calt; `none` turns all of them off
//   caps        small-caps -> smcp, all-small-caps -> c2sc smcp,
//               petite-caps -> pcap, all-petite-caps -> c2pc pcap,
//               unicase -> unic, titling-caps -> titl
//   east-asian  jis78 jis83 jis90 jis04 simplified traditional -> jp78 jp83
//               jp90 jp04 smpl trad, full-width -> fwid,
//               proportional-width -> pwid, ruby -> ruby
//   position    sub -> subs, super -> sups
//   alternates  historical-forms -> hist (what the functions name is a matter
//               of the font's family: variantEntries())
void addVariantFeatures(const FontVariants& variants, std::map<std::string, uint32_t>& features);

// What is no OpenType feature but goes to the shaper with them: "ita=1" for an
// italic or oblique font, whose letters have widths of their own, "cap=1" for
// the small letters to be small capitals, made of capitals where the font has
// none (2: the capitals too, 3: the capitals alone), and "syn=" with 1 for no
// bold and 2 for no slant made of a face that has neither. After them what
// picks the font's design: "wid=75" for a font-stretch in percent other than
// 100, "opt=0" for no optical sizing, "var=" with fontAxesText()
// (css/font_design.h) for font-variation-settings. Last, what goes by its family
// (css/font_rules.h): "alt=" with alternateNames(), "adj=" with
// fontSizeAdjustText() and "pal=" with the font-palette. Joined by commas; empty
// for none.
std::string variantEntries(const FontVariants& variants);

// Whether `value` is one of `property`'s, a longhand of font-variant or
// font-synthesis.
bool isFontVariantValue(std::string_view property, std::string_view value);

// The longhands of `font-variant` and `font-synthesis`; none for a value that
// is not valid.
std::vector<std::pair<std::string, std::string>> expandFontVariant(std::string_view value);
std::vector<std::pair<std::string, std::string>> expandFontSynthesis(std::string_view value);

}  // namespace htmlayout::css
