#pragma once
#include "layout/box.h"
#include "layout/text_case.h"
#include <string>
#include <vector>

namespace htmlayout::layout {

// A segment of text that fits on one line.
//
// srcStart/srcEnd point into the original (uncollapsed) source string so
// consumers can map runs back to DOM character offsets for caret placement
// and selection geometry. `text` is the post-whitespace-processing string
// actually rendered — its length may differ from (srcEnd - srcStart) when
// whitespace is collapsed.
//
// kFitSlack: slack for line-fit comparisons. A box shrink-wrapped to its
// max-content width re-tests the same words against that width with a
// different float summation order; a last-bit difference must not split the
// line. Chromium is immune because LayoutUnit quantizes all layout math to
// 1/64 px — use that quantum as the tolerance.
inline constexpr float kFitSlack = 1.0f / 64.0f;

struct TextRun {
    std::string text;
    float width;
    float height;
    int srcStart = 0;
    int srcEnd   = 0;
    // True when a soft line-break is allowed immediately before/after this
    // run. Populated by the word-boundary splitter: intermediate runs are
    // always breakable on the interior side, and the outer sides inherit
    // whether the original source had collapsible whitespace at its edges.
    // The line-box builder uses these (plus leading/trailing whitespace in
    // .text) to decide where a width-driven wrap may actually land.
    bool canBreakBefore = false;
    bool canBreakAfter  = false;
    // Advance of the collapsed whitespace immediately before this run, taken
    // in context rather than by measuring " " on its own. Word-mode callers
    // re-insert the inter-word gaps as their own items and must use this, not
    // an isolated space measurement: a word's own advance already absorbed
    // whatever kerning straddles the space, so an isolated " " double-counts
    // the difference and the reassembled line comes out wider than the same
    // text measured whole. Zero on the first run of a text node.
    float spaceBefore = 0.0f;
    // True when a hard line break (a literal newline preserved by
    // white-space: pre/pre-wrap/pre-line) immediately follows this run.
    // The IFC line builder treats this like a <br>: terminate the
    // current line after this run regardless of available width.
    bool forceBreakAfter = false;
    // Advance of preserved white space at the end of the run (white-space:
    // pre-wrap). It hangs: a line may end with it past its edge, so it does
    // not count when the line builder tests whether the run fits.
    float hangWidth = 0.0f;
};

// How many letter-spacing advances a string carries: one per code point,
// the trailing one included (CSS Text §10.1, as Chromium measures it). Every
// intrinsic-size measurement has to count the way the layout does, or a box
// sized to its content is narrower or wider than the text it then holds.
size_t letterSpacingSlots(const std::string& s);

// How many word-spacing advances a string carries: one per space and per
// no-break space (CSS Text's word-separator characters).
size_t wordSpacingSlots(std::string_view s);

// Text under CSS text-transform (text_case.h). Layout applies it before it
// measures and breaks, so that it does both with the characters shown.
std::string applyTextTransform(const std::string& text, const std::string& transform,
                               const TransformContext& context = {});

// Intrinsic widths of a collapsing-whitespace (white-space: normal) text string,
// measured the SAME way block.cpp's word-granularity IFC builder reconstructs a
// line: each word's advance is measured on its own (letter-spacing applied to
// every slot INCLUDING the trailing one, matching breakTextIntoRuns'
// measureWithSpacing), and adjacent words are separated by one synthetic space
// advance (space glyph + letter-spacing + word-spacing, matching block.cpp's
// spaceWidth). Because the whole-string measurement and the per-word sum differ
// by sub-pixel font accumulation, sizing a box to the whole-string width can
// leave its own reconstructed line a hair too wide and force a spurious wrap;
// computing max-content this way keeps the intrinsic-sizing and layout paths in
// lockstep so a box sized to max-content always fits its text on one line.
//
//   outMin — widest single word (words never share a line, so no space advance).
//   outMax — the whole string on one line: Σ word advances + (n-1) space advances.
//
// Only the collapsing/wrapping path uses this; nowrap/pre and break-word/
// break-all are measured elsewhere (they don't build word+space items).
// Keep this in lockstep with layoutBlock's word-mode item construction in
// block.cpp.
void measureWordModeIntrinsics(const std::string& text,
                               const std::string& fontFamily,
                               float fontSize,
                               const std::string& fontWeight,
                               float letterSpacing,
                               float wordSpacing,
                               const std::string& textTransform,
                               TextMetrics& metrics,
                               float& outMin,
                               float& outMax,
                               const TransformContext& context = {});

// Break text into runs that fit within availableWidth.
// Uses TextMetrics for measurement.
// textTransform: CSS text-transform applied before measuring (so the box and
//   wrap match the painted glyphs). "none" (default) leaves text untouched.
// overflowWrap: "normal" (default) or "break-word" / "anywhere"
// wordBreak: "normal" (default) or "break-all" / "keep-all"
std::vector<TextRun> breakTextIntoRuns(const std::string& text,
                                        float availableWidth,
                                        const std::string& fontFamily,
                                        float fontSize,
                                        const std::string& fontWeight,
                                        const std::string& whiteSpace,
                                        TextMetrics& metrics,
                                        const std::string& overflowWrap = "normal",
                                        const std::string& wordBreak = "normal",
                                        float letterSpacing = 0,
                                        float wordSpacing = 0,
                                        const std::string& textTransform = "none",
                                        const TransformContext& context = {});

// Break white-space: pre-wrap text into its wrap segments, for a line builder
// that places them itself: each source line is cut after every run of spaces
// (and tabs), so a segment is a word followed by the white space after it —
// the white space stays on the line it ends (it hangs there) and a soft wrap
// lands after it. `hangWidth` is that trailing white space's advance. A
// preserved newline marks the last segment of its source line
// forceBreakAfter; an empty source line is an empty segment carrying the
// break. Widths are taken in context (the whole source line shaped once), so
// the segments of a line sum to the line.
std::vector<TextRun> segmentPreservedText(const std::string& text,
                                          const std::string& fontFamily,
                                          float fontSize,
                                          const std::string& fontWeight,
                                          TextMetrics& metrics,
                                          float letterSpacing = 0,
                                          float wordSpacing = 0,
                                          const std::string& textTransform = "none",
                                          const TransformContext& context = {});

// Measure `s` the way the text breaker measures a run: glyph advance plus one
// letter-spacing slot per code point and word-spacing per word separator.
float measureRunWidth(const std::string& s, const std::string& fontFamily,
                      float fontSize, const std::string& fontWeight,
                      TextMetrics& metrics, float letterSpacing, float wordSpacing);

} // namespace htmlayout::layout
