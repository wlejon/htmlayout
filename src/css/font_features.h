#pragma once
#include "css/font_variants.h"
#include <string>
#include <string_view>

namespace htmlayout::css {

// OpenType features from `font-variant-numeric`, `font-feature-settings` and `font-kerning`.
//
// The properties resolve to one list of (tag, value) features, written in a
// canonical text form: `tag=value` pairs joined by commas, sorted by tag, one
// entry per tag ("tnum=1,zero=1"). Equal feature sets give equal strings, so
// the string is usable as-is in a measurement or shaping cache key, and the
// empty string means "no features" — the common case, which every consumer can
// keep on exactly its featureless path.
//
// font-variant-numeric: normal | [ lining-nums | oldstyle-nums ] ||
//   [ proportional-nums | tabular-nums ] || [ diagonal-fractions |
//   stacked-fractions ] || ordinal || slashed-zero
//   → lnum / onum, pnum / tnum, frac / afrc, ordn, zero (all = 1).
// font-kerning: auto | normal | none → kern = 0 for none; a shaper kerns by itself.
// font-feature-settings: normal | [ <string> [ <integer> | on | off ]? ]#
//   → the tag with 1 (no value / on), 0 (off) or the integer.
//
// font-feature-settings is applied after the others, so it wins for
// a tag both set (CSS Fonts 4 §7.2). A value that does not parse (an unknown
// keyword, two values from one group, a tag that is not four printable ASCII
// characters) makes that property contribute nothing, as an invalid
// declaration would.
//
// The other font-variant longhands come in `variants` with the numeric one,
// which alone may stand for it (css/font_variants.h has their features).
std::string resolveFontFeatures(const FontVariants& variants,
                                std::string_view featureSettings,
                                std::string_view kerning = {});

// resolveFontFeatures(), interned: the returned view stays valid for the life
// of the process. All at `normal` (or empty) return an empty view
// without taking the intern lock. Safe to call from any thread.
//
// `tabSize` (tab-size) is no OpenType feature, but goes the same way from the
// style to the shaper, which widens tabs: other than the initial 8 it is the
// last entry, "tab=4" in spaces or "tabpx=30".
//
// `mathDepth` (the computed math-depth) above 0 asks for the letterforms a
// mathematical font draws for scripts, ssty=1 or 2, unless
// font-feature-settings has an "ssty" of its own.
//
// `cjkSpacing` (cjkSpacing() below) goes to the shaper the same way, as
// "cjk=7" before the tab entry: 1 for a gap between ideographs and letters,
// 2 for one between ideographs and digits, 4 for narrowing full-width
// punctuation that stands beside other such punctuation. What variantEntries()
// has of `variants` comes before it.
std::string_view internFontFeatures(const FontVariants& variants,
                                    std::string_view featureSettings,
                                    std::string_view kerning = {},
                                    std::string_view tabSize = {},
                                    std::string_view mathDepth = {},
                                    int cjkSpacing = 0);

// What text-autospace and text-spacing-trim ask for; an empty value is the
// initial one, `normal`.
int cjkSpacing(std::string_view autospace, std::string_view spacingTrim);

} // namespace htmlayout::css
