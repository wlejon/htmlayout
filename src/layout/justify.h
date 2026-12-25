#pragma once
// text-align: justify: where a line's spare room may go (CSS Text 4 §7.4).
// Internal to the layout library.

#include "layout/block_inline_items.h"
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace htmlayout::layout::ifc {

// text-justify: none, inter-word, auto (between words and between
// ideographs), inter-character.
enum class JustifyMode : uint8_t { None, Words, Auto, Characters };
JustifyMode justifyMode(const std::string& textJustify);

struct JustifyPlan {
    struct Item {
        std::vector<uint32_t> cuts;   // bytes of its text a gap stands before
        bool after = false;           // a gap stands after it
    };
    std::vector<Item> items;   // of the line, in order
    size_t gaps = 0;
};

// The gaps of the line of items [start, end).
JustifyPlan planJustify(const std::vector<IFCItem>& items, size_t start, size_t end, JustifyMode mode);

// The placed run of an item parted at `cuts`, each part `gap` further on than
// the text alone would put it.
std::vector<PlacedTextRun> partRun(const PlacedTextRun& whole, const IFCItem& item,
                                   const std::vector<uint32_t>& cuts, float gap, TextMetrics& metrics);

} // namespace htmlayout::layout::ifc
