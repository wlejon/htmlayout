#pragma once
// Where lines start and end, for every line builder: text-indent, text-align
// with text-align-last, and the space text-autospace and text-spacing-trim give
// or take at the ends of a run, where a shaper sees one side only (CSS Text 4
// §7, §8).

#include "layout/box.h"
#include "layout/text_parts.h"
#include <string>
#include <string_view>

namespace htmlayout::layout {

struct TextIndent {
    std::string length = "0";
    bool hanging = false;    // every line but those it would indent
    bool eachLine = false;   // the line after a forced break too

    // Whether a line is indented: the block's first, or one after a forced break.
    bool indents(bool first, bool afterBreak) const { return (first || (eachLine && afterBreak)) != hanging; }
};
TextIndent textIndentOf(const LayoutNode* block);

// What text-indent adds to the first and to the other lines in an intrinsic
// width: of a block container whose content is all inline-level, else nothing.
struct IntrinsicIndent {
    float first = 0, rest = 0;
};
IntrinsicIndent intrinsicIndentOf(const LayoutNode* block, float fontSize);

// left, right, center or justify, for a line that is or is not the last or
// ended by a forced break.
std::string lineAlignment(const LayoutNode* block, bool last);

// How much further apart (or, negative, nearer) the last character of `before`
// and the first of `after` stand than in runs of their own.
float spaceBetweenRuns(std::string_view before, std::string_view after, const RunFont& font, TextMetrics& metrics);
// The empty half of the full-width bracket `text` starts with, or of the one or
// the stop it ends with; 0 for anything else, and where the text or its font has
// none to lose.
float emptyHalfAtStart(std::string_view text, const RunFont& font, TextMetrics& metrics);
float emptyHalfAtEnd(std::string_view text, const RunFont& font, TextMetrics& metrics);

// Which of those halves text-spacing-trim takes at the edges of a block's lines.
struct EdgeTrim {
    bool firstStart = false;   // on the first line and those after a forced break
    bool start = false;        // on the other lines
    bool end = false;
    bool endToFit = false;     // only where the line would be too long with it
};
EdgeTrim edgeTrimOf(const LayoutNode* block);

// What spaceBetweenRuns() adds to a block's max-content width.
float spacesInMaxContent(const LayoutNode* block, TextMetrics& metrics);

} // namespace htmlayout::layout
