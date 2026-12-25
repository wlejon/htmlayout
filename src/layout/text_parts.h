#pragma once
#include "layout/box.h"
#include <cstdint>
#include <string>
#include <string_view>

namespace htmlayout::layout {

// ::first-letter and ::first-line: styles over part of a block's text.

inline constexpr int kFirstLetter = 1;
inline constexpr int kFirstLine = 2;

// Set once by the consumer when an element first gets such a style. Until then
// layout never asks a node for one.
void notePartStyles();
bool partStylesInUse();

// The box whose ::first-letter or ::first-line holds on the first formatted
// line of `block`: the block itself, or an ancestor whose first in-flow child
// leads down to it. Null when there is none.
const LayoutNode* partOwner(const LayoutNode* block, int part);

// What partOwner() answers for both parts, as one value to compare.
uintptr_t partKeyOf(const LayoutNode* block);

// The value of an inherited property for text of a part. `part` is the part's
// style, `base` the style of the box it belongs to, `el` that of the element
// the text sits in. ::first-line lies around the inline elements on its line,
// so what one of them sets for itself wins; ::first-letter lies inside them.
const std::string& partValue(int kind, const css::ComputedStyle& part,
                             const css::ComputedStyle& base,
                             const css::ComputedStyle& el, std::string_view property);

// The nearest box above a text node that has a style for `part`, or null.
const LayoutNode* partStyleHolder(const LayoutNode* text, int part);

// Whether the text of an inline-block asks for something only the block line
// builder does: a part style, breaks inside words, hanging punctuation,
// emphasis marks, an indent, justified lines or a last one aligned by itself.
bool needsLineFeatures(const LayoutNode* block);

// The font a placed run was measured with.
struct RunFont {
    float fontSize = 16.0f;
    const std::string* family = nullptr;
    const std::string* weight = nullptr;
    std::string_view features;
    float letterSpacing = 0, wordSpacing = 0;
};
// For a run whose `part` is not 0; false when its part has no style any more.
bool partRunFont(const LayoutNode* text, const PlacedTextRun& run, RunFont& out);

// `initial-letter: <size> [<sink> | drop | raise]`; false for normal.
bool parseInitialLetter(const std::string& value, float& size, float& sink);

// The font size at which a capital reaches from the cap line of the first of
// `lines` lines of `block`'s text to the baseline of the last.
float initialLetterSize(float lines, const std::string& family, const std::string& weight,
                        const LayoutNode* block, float blockFontSize, float blockLineHeight,
                        TextMetrics& metrics);

// What the part styles over a block's own text add to its max-content width
// (`wholeText`) or its min-content width, `width` being that without them.
float partIntrinsicExtra(const LayoutNode* block, float width, bool wholeText,
                         TextMetrics& metrics);

} // namespace htmlayout::layout
