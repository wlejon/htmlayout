#pragma once
// Which design of a font family is asked for: font-stretch and
// font-variation-settings (CSS Fonts 4 §2.4, §8.1).
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace htmlayout::css {

// font-stretch in percent: "condensed" is 75, "normal" 100. None for what is no
// font-stretch.
std::optional<float> fontStretchOf(std::string_view value);

// A variable font's axes and where to stand on them, by tag ("wght" is
// 0x77676874), each once.
using FontAxes = std::vector<std::pair<uint32_t, float>>;

// `"wght" 450, "wdth" 80`, a repeated tag's last; none for `normal`. False, with
// `out` empty, for what is no font-variation-settings.
bool parseFontVariations(std::string_view value, FontAxes& out);

// They as an entry of a feature list writes them, "77676874:450;77647468:80",
// and back.
std::string fontAxesText(const FontAxes& axes);
FontAxes fontAxesFrom(std::string_view text);

}  // namespace htmlayout::css
