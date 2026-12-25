// @font-face descriptors, the font-variant longhands and font-synthesis.
#include "test_font_rules.h"

#include "css/font_design.h"
#include "css/font_face.h"
#include "css/font_features.h"
#include "css/font_rules.h"
#include "css/font_variants.h"
#include "css/parser.h"
#include "test_helpers.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

using namespace htmlayout;

namespace {

void same(const std::string& got, const std::string& expected, const std::string& what) {
    if (got != expected) printf("  %s: expected \"%s\", got \"%s\"\n", what.c_str(), expected.c_str(), got.c_str());
    check(got == expected, what.c_str());
}

std::string ranges(std::string_view written) {
    std::vector<css::UnicodeRange> out;
    return css::parseUnicodeRange(written, out) ? css::unicodeRangeText(out) : "(invalid)";
}

std::string variant(std::string_view value) {
    std::string out;
    for (const auto& [name, v] : css::expandFontVariant(value))
        if (v != "normal") out += (out.empty() ? "" : "; ") + name + ": " + v;
    return out;
}

void descriptors() {
    same(ranges("U+26"), "U+26", "one character");
    same(ranges("u+0025-00ff, u+4??"), "U+25-FF, U+400-4FF", "a range and wildcards");
    same(ranges("U+100-1FF, U+0-FF, U+300"), "U+0-1FF, U+300", "ranges in order, joined");
    same(ranges("U+??????"), "(invalid)", "past the last character");
    same(ranges("U+FF-0"), "(invalid)", "a range backwards");
    same(ranges("U+1234567"), "(invalid)", "seven digits");
    same(ranges("U+0-10FFFF"), "U+0-10FFFF", "every character");

    // As the tokenizer cuts them up: +4E00 looks like a number with an exponent.
    const css::Stylesheet sheet = css::parse(
        "@font-face { font-family: A; src: url(a.ttf); font-weight: 100 900; font-style: oblique 5deg 10deg;"
        " unicode-range: U+4E00-9FFF, U+E0-EF, U+1F1E6; size-adjust: 90%; ascent-override: 80.5%;"
        " descent-override: normal; line-gap-override: 0%; font-display: swap; }"
        "@font-face { font-family: A; src: url(b.ttf); font-weight: 1200; size-adjust: -5%; unicode-range: none; }");
    check(sheet.fontFaces.size() == 2, "both rules are kept");
    if (sheet.fontFaces.size() != 2) return;
    const css::FontFaceRule& a = sheet.fontFaces[0];
    check(a.weight == 100 && a.weightMax == 900 && a.italic, "a weight range and an oblique range");
    same(css::unicodeRangeText(a.unicodeRange), "U+E0-EF, U+4E00-9FFF, U+1F1E6", "unicode-range in a sheet");
    check(std::fabs(a.sizeAdjust - 0.9f) < 1e-5f && std::fabs(a.ascentOverride - 0.805f) < 1e-5f &&
              a.descentOverride < 0 && a.lineGapOverride == 0 && a.display == "swap",
          "size-adjust and the metric overrides");
    check(css::coversCharacter(a.unicodeRange, 0x4E00) && css::coversCharacter(a.unicodeRange, 0xEF) &&
              !css::coversCharacter(a.unicodeRange, 0xF0) && !css::coversCharacter(a.unicodeRange, 'a'),
          "which characters are in a range");
    check(static_cast<const css::FontFaceDescriptors&>(sheet.fontFaces[1]) == css::FontFaceDescriptors{},
          "values that are not valid leave the descriptors as they were");
}

void variants() {
    css::FontVariants v;
    v.ligatures = "no-common-ligatures discretionary-ligatures";
    v.caps = "small-caps";
    v.synthesisWeight = "none";
    same(std::string(css::internFontFeatures(v, "")), "clig=0,dlig=1,liga=0,smcp=1,cap=1,syn=1", "ligatures and small capitals");
    v = {};
    v.eastAsian = "jis78 ruby";
    v.position = "super";
    v.numeric = "tabular-nums";
    same(std::string(css::internFontFeatures(v, "\"sups\" 0", "", "4", "", 7)), "jp78=1,ruby=1,sups=0,tnum=1,cjk=7,tab=4",
         "font-feature-settings goes over the longhands");
    v = {};
    v.ligatures = "none";
    same(css::resolveFontFeatures(v, ""), "calt=0,clig=0,dlig=0,hlig=0,liga=0", "no ligatures at all");

    v = {};
    v.stretch = "semi-condensed";
    v.opticalSizing = "none";
    v.variations = "\"wght\" 450, 'wdth' 80.5, \"wght\" 460";
    same(std::string(css::internFontFeatures(v, "", "", "4")), "wid=87.5,opt=0,var=77647468:80.5;77676874:460,tab=4",
         "a design of a variable font");
    v = {};
    v.style = "italic";
    v.caps = "small-caps";
    same(std::string(css::internFontFeatures(v, "")), "smcp=1,ita=1,cap=1", "a slanted font is measured as one");
    v = {};
    v.style = "oblique 10deg";
    same(std::string(css::internFontFeatures(v, "")), "ita=1", "an oblique one too");
    const css::FontAxes axes = css::fontAxesFrom("77647468:80.5;77676874:460");
    check(axes.size() == 2 && axes[0].first == 0x77647468 && axes[0].second == 80.5f && axes[1].second == 460, "and read back");
    css::FontAxes none;
    check(!css::parseFontVariations("\"wgh\" 4", none) && !css::parseFontVariations("\"wght\"", none) &&
              css::parseFontVariations("normal", none) && !css::fontStretchOf("-5%") && css::fontStretchOf("110%") == 110.0f,
          "what the design properties take");

    v = {};
    v.alternates = "styleset(Nice, round) historical-forms swash(flowing)";
    v.sizeAdjust = "cap-height 0.7";
    v.palette = "--Mine";
    same(std::string(css::internFontFeatures(v, "")), "hist=1,alt=styleset:Nice|round;swash:flowing,adj=1:0.7,pal=--Mine",
         "what goes by the font's family");
    const css::Stylesheet sheet = css::parse(
        "@font-feature-values Font One, 'Two' { @styleset { Nice: 1 12; round: 3; } @swash { flowing: 2; bad: 1 2; } }"
        "@font-palette-values --Mine { font-family: 'Two'; base-palette: 1; override-colors: 0 #f00, 3 rgb(0 0 255); }"
        "@font-palette-values --Mine { font-family: Three; base-palette: dark; }"
        "@font-palette-values Mine { font-family: Two; }");
    same(css::alternateFeatures("styleset:Nice|round;swash:flowing", "two", sheet.fontFeatureValues),
         "cswh=2,ss01=1,ss03=1,ss12=1,swsh=2", "the features they name");
    same(css::alternateFeatures("styleset:nice;swash:bad", "Font One", sheet.fontFeatureValues), "", "names of no value");
    check(sheet.fontPalettes.size() == 2, "a palette's name has dashes");
    const auto two = css::fontPaletteFor("--Mine", "Two", sheet.fontPalettes);
    const auto three = css::fontPaletteFor("--Mine", "Three", sheet.fontPalettes);
    check(two && two->base == 1 && two->overrides.size() == 2 && two->overrides[1].first == 3 &&
              two->overrides[1].second == css::Color{0, 0, 255, 255},
          "a palette with colours of its own");
    check(three && three->base == css::FontPaletteRule::kDark && !css::fontPaletteFor("--Mine", "Four", sheet.fontPalettes) &&
              css::fontPaletteFor("light", "Four", sheet.fontPalettes) && !css::fontPaletteFor("normal", "Two", sheet.fontPalettes),
          "palettes by family");
    check(css::parseFontSizeAdjust("from-font")->value == css::FontSizeAdjust::kFromFont && !css::parseFontSizeAdjust("-1") &&
              !css::parseFontSizeAdjust("0.5 0.5") && css::fontSizeAdjustFrom("1:0.7").value == 0.7f,
          "font-size-adjust");

    same(variant("small-caps tabular-nums"), "font-variant-caps: small-caps; font-variant-numeric: tabular-nums", "font-variant");
    same(variant("none"), "font-variant-ligatures: none", "font-variant: none");
    same(variant("Stylistic(Flowing) sub"), "font-variant-position: sub; font-variant-alternates: Stylistic(Flowing)",
         "font-variant with an alternate");
    check(css::expandFontVariant("small-caps unicase").empty() && css::expandFontVariant("normal sub").empty(),
          "two words of a kind are not a font-variant");
    check(css::isFontVariantValue("font-variant-ligatures", "none") && !css::isFontVariantValue("font-variant-caps", "none") &&
              !css::isFontVariantValue("font-variant-position", "sub super") &&
              css::isFontVariantValue("font-synthesis-weight", "none"),
          "what the longhands take");
    const auto synthesis = css::expandFontSynthesis("style weight");
    check(synthesis.size() == 3 && synthesis[0].second == "auto" && synthesis[1].second == "auto" &&
              synthesis[2].second == "none" && css::expandFontSynthesis("weight none").empty(),
          "font-synthesis");
}

}  // namespace

void testFontRules() {
    printf("--- font rules ---\n");
    descriptors();
    variants();
}
