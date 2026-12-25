#include "layout/text.h"
#include <sstream>
#include <cctype>

namespace htmlayout::layout {

namespace {

// A word extracted from the source text along with its byte position in the
// original string. Needed so caller can round-trip DOM char offsets.
struct SourceWord {
    std::string text;
    int srcStart;
    int srcEnd; // exclusive
};

// Scan a source string into words (runs of non-whitespace) with their source
// byte ranges. Leading/trailing whitespace is discarded; only word positions
// survive. Used by the collapsing whitespace paths ("normal", "nowrap").
// Byte length of the UTF-8 sequence starting at `i`, clamped to the bytes
// remaining. Stray continuation / invalid lead bytes count as length 1 so
// callers always make progress. Character-level wrapping must consume whole
// sequences — slicing mid-sequence hands invalid UTF-8 to the measurer, and
// Skia's text APIs fatally abort on it.
size_t utf8SeqLen(const std::string& s, size_t i) {
    unsigned char b = static_cast<unsigned char>(s[i]);
    size_t n = 1;
    if      ((b & 0xE0) == 0xC0) n = 2;
    else if ((b & 0xF0) == 0xE0) n = 3;
    else if ((b & 0xF8) == 0xF0) n = 4;
    if (i + n > s.size()) n = s.size() - i;
    return n;
}

// Number of codepoints in a UTF-8 string — the letter-spacing slot count.
size_t utf8CodepointCount(const std::string& s) {
    size_t count = 0;
    for (size_t i = 0; i < s.size(); i += utf8SeqLen(s, i)) ++count;
    return count;
}

std::vector<SourceWord> scanWords(const std::string& text) {
    std::vector<SourceWord> words;
    std::string current;
    int currentStart = -1;
    for (size_t i = 0; i < text.size(); ++i) {
        char c = text[i];
        if (std::isspace(static_cast<unsigned char>(c))) {
            if (!current.empty()) {
                words.push_back({std::move(current), currentStart, static_cast<int>(i)});
                current.clear();
                currentStart = -1;
            }
        } else {
            if (currentStart < 0) currentStart = static_cast<int>(i);
            current += c;
        }
    }
    if (!current.empty()) {
        words.push_back({std::move(current), currentStart, static_cast<int>(text.size())});
    }
    return words;
}

} // namespace

size_t letterSpacingSlots(const std::string& s) {
    return utf8CodepointCount(s);
}

size_t wordSpacingSlots(std::string_view s) {
    size_t count = 0;
    for (size_t i = 0; i < s.size(); ++i)
        if (s[i] == ' ' || (s[i] == '\xC2' && i + 1 < s.size() && s[i + 1] == '\xA0')) ++count;
    return count;
}

std::string applyTextTransform(const std::string& text,
                               const std::string& transform,
                               const TransformContext& context) {
    if (transform.empty() || transform == "none") return text;
    return transformText(text, transform, context).text;
}

void measureWordModeIntrinsics(const std::string& srcText,
                               const std::string& fontFamily,
                               float fontSize,
                               const std::string& fontWeight,
                               float letterSpacing,
                               float wordSpacing,
                               const std::string& textTransform,
                               TextMetrics& metrics,
                               float& outMin,
                               float& outMax,
                               const TransformContext& context) {
    outMin = 0.0f;
    outMax = 0.0f;
    // text-transform first so measurements use the painted glyphs, exactly as
    // breakTextIntoRuns does before scanning words.
    const std::string text = applyTextTransform(srcText, textTransform, context);
    std::vector<SourceWord> words = scanWords(text);
    if (words.empty()) return;

    // Per-word advance — mirrors breakTextIntoRuns' measureWithSpacing (n slots,
    // trailing included).
    auto measureWord = [&](const std::string& s) -> float {
        float w = metrics.measureWidth(s, fontFamily, fontSize, fontWeight);
        if (letterSpacing != 0 && !s.empty())
            w += letterSpacing * static_cast<float>(utf8CodepointCount(s));
        if (wordSpacing != 0) w += wordSpacing * static_cast<float>(wordSpacingSlots(s));
        return w;
    };
    // Inter-word space advance — mirrors block.cpp's
    // spaceWidth = measureWidth(" ") + letter-spacing + word-spacing.
    float spaceWidth = metrics.measureWidth(" ", fontFamily, fontSize, fontWeight)
                       + letterSpacing + wordSpacing;

    // min-content puts each word on a line of its own, so measuring words in
    // isolation is exactly right here.
    for (const auto& word : words) {
        outMin = std::max(outMin, measureWord(word.text));
    }

    // max-content is the whole thing on ONE line. What it must equal is not
    // "the whole string measured at once" but "whatever the line packer will
    // total up for that one line" — those are the same number only when the
    // metric is additive, and a box sized to a max-content the packer
    // disagrees with wraps immediately. Measuring the whole string was the
    // reason a table cell sized to its own max-content wrapped anyway; summing
    // words measured in ISOLATION plus isolated spaces was the reason a
    // shrink-to-fit box came out wider than the text it wraps, because that
    // drops every kern pair straddling a space.
    //
    // So sum the same pieces the packer sums, each taken in context. For a
    // shaper the words and gaps partition the collapsed string's clusters, so
    // this telescopes back to the whole-string advance exactly and the kerning
    // stays captured; for a metric that rounds every call up it stays
    // super-additive, which is what keeps the box wide enough to hold the line.
    const bool contextualWidths = (letterSpacing == 0 && wordSpacing == 0);
    std::string collapsed;
    std::vector<int> wStart(words.size()), wEnd(words.size());
    for (size_t i = 0; i < words.size(); ++i) {
        if (i) collapsed += ' ';
        wStart[i] = static_cast<int>(collapsed.size());
        collapsed += words[i].text;
        wEnd[i] = static_cast<int>(collapsed.size());
    }

    if (contextualWidths) {
        for (size_t i = 0; i < words.size(); ++i) {
            if (i) {
                outMax += metrics.advanceBetween(collapsed, wEnd[i - 1], wStart[i],
                                                 fontFamily, fontSize, fontWeight);
            }
            outMax += metrics.advanceBetween(collapsed, wStart[i], wEnd[i],
                                             fontFamily, fontSize, fontWeight);
        }
    } else {
        // letter-spacing / word-spacing insert advances the shaping knows
        // nothing about; the packer falls back to isolated arithmetic here too.
        for (size_t i = 0; i < words.size(); ++i) {
            if (i) outMax += spaceWidth;
            outMax += measureWord(words[i].text);
        }
    }
}

// The runs of text as it is shown, their offsets into that text.
static std::vector<TextRun> breakShownText(const std::string& text,
                                        float availableWidth,
                                        const std::string& fontFamily,
                                        float fontSize,
                                        const std::string& fontWeight,
                                        const std::string& whiteSpace,
                                        TextMetrics& metrics,
                                        const std::string& overflowWrap,
                                        const std::string& wordBreak,
                                        float letterSpacing,
                                        float wordSpacing) {
    std::vector<TextRun> runs;
    if (text.empty() || availableWidth <= 0) return runs;

    // Runs carry the font's natural rect height (ascent+descent, no line
    // gap) — the height Chromium reports for text/inline rects. Line boxes
    // still advance by line-height via the strut in block.cpp.
    float lineH = metrics.naturalHeight(fontFamily, fontSize, fontWeight);

    // Helper: measure text width with letter-spacing applied between glyphs.
    // CSS adds letter-spacing as advance after every character INCLUDING the
    // last — Chromium's measured box carries the trailing slot too, so apply
    // n spacings to match its geometry.
    auto measureWithSpacing = [&](const std::string& s) -> float {
        float w = metrics.measureWidth(s, fontFamily, fontSize, fontWeight);
        if (letterSpacing != 0 && !s.empty()) {
            w += letterSpacing * static_cast<float>(utf8CodepointCount(s));
        }
        // word-spacing widens every separator the string carries INSIDE it:
        // the nowrap / pre whole-line measurements, and a word's no-break
        // spaces; word-mode gaps get it via measureSpace instead.
        if (wordSpacing != 0) w += wordSpacing * static_cast<float>(wordSpacingSlots(s));
        return w;
    };

    // Space width including word-spacing
    auto measureSpace = [&]() -> float {
        float w = metrics.measureWidth(" ", fontFamily, fontSize, fontWeight);
        if (letterSpacing != 0) w += letterSpacing;
        w += wordSpacing;
        return w;
    };

    // white-space: pre-line — collapse spaces but preserve newlines, wrap at width
    if (whiteSpace == "pre-line") {
        // Track source offsets while splitting by newlines.
        size_t cursor = 0;
        while (cursor <= text.size()) {
            size_t nl = text.find('\n', cursor);
            size_t lineEnd = (nl == std::string::npos) ? text.size() : nl;
            std::string rawLine = text.substr(cursor, lineEnd - cursor);
            int lineBase = static_cast<int>(cursor);

            // Collapse whitespace within each line, tracking source offsets
            auto words = scanWords(rawLine);
            // Offset words' src by lineBase so they point into the original text.
            for (auto& w : words) { w.srcStart += lineBase; w.srcEnd += lineBase; }

            if (words.empty()) {
                TextRun r{"", 0, lineH, lineBase, static_cast<int>(lineEnd)};
                if (nl != std::string::npos) r.forceBreakAfter = true;
                runs.push_back(std::move(r));
                cursor = (nl == std::string::npos) ? text.size() + 1 : nl + 1;
                continue;
            }

            // Greedy line packing within this source line
            std::string currentLine;
            float currentWidth = 0;
            int runSrcStart = words.front().srcStart;
            int runSrcEnd   = words.front().srcEnd;
            float spaceWidth = measureSpace();
            for (size_t i = 0; i < words.size(); i++) {
                float wordWidth = measureWithSpacing(words[i].text);
                if (currentLine.empty()) {
                    currentLine = words[i].text;
                    currentWidth = wordWidth;
                    runSrcStart = words[i].srcStart;
                    runSrcEnd   = words[i].srcEnd;
                } else {
                    float testWidth = currentWidth + spaceWidth + wordWidth;
                    if (testWidth <= availableWidth + kFitSlack) {
                        currentLine += " " + words[i].text;
                        currentWidth = testWidth;
                        runSrcEnd = words[i].srcEnd;
                    } else {
                        runs.push_back({currentLine, currentWidth, lineH, runSrcStart, runSrcEnd});
                        currentLine = words[i].text;
                        currentWidth = wordWidth;
                        runSrcStart = words[i].srcStart;
                        runSrcEnd   = words[i].srcEnd;
                    }
                }
            }
            if (!currentLine.empty()) {
                runs.push_back({currentLine, currentWidth, lineH, runSrcStart, runSrcEnd});
            }
            // Mark the last run produced for this source line as ending in
            // a hard break so the IFC builder starts the next source line
            // on its own line box.
            if (nl != std::string::npos && !runs.empty()) {
                runs.back().forceBreakAfter = true;
            }

            cursor = (nl == std::string::npos) ? text.size() + 1 : nl + 1;
        }
        return runs;
    }

    // white-space: pre / pre-wrap — preserve all whitespace.
    if (whiteSpace == "pre" || whiteSpace == "pre-wrap") {
        size_t cursor = 0;
        while (cursor <= text.size()) {
            size_t nl = text.find('\n', cursor);
            size_t lineEnd = (nl == std::string::npos) ? text.size() : nl;
            std::string line = text.substr(cursor, lineEnd - cursor);
            int lineBase = static_cast<int>(cursor);

            float w = measureWithSpacing(line);
            if (whiteSpace == "pre-wrap" && w > availableWidth && !line.empty()) {
                std::string current;
                float currentW = 0;
                int segStart = lineBase;
                for (size_t i = 0; i < line.size();) {
                    size_t n = utf8SeqLen(line, i);
                    std::string test = current + line.substr(i, n);
                    float testW = measureWithSpacing(test);
                    if (testW > availableWidth && !current.empty()) {
                        runs.push_back({current, currentW, lineH,
                                        segStart, static_cast<int>(lineBase + i)});
                        current = line.substr(i, n);
                        currentW = measureWithSpacing(current);
                        segStart = static_cast<int>(lineBase + i);
                    } else {
                        current = std::move(test);
                        currentW = testW;
                    }
                    i += n;
                }
                if (!current.empty()) {
                    runs.push_back({current, currentW, lineH,
                                    segStart, static_cast<int>(lineEnd)});
                }
            } else {
                runs.push_back({line, w, lineH, lineBase, static_cast<int>(lineEnd)});
            }

            // Mark the last run produced for this source line as ending in
            // a hard break (preserved literal newline).
            if (nl != std::string::npos && !runs.empty()) {
                runs.back().forceBreakAfter = true;
            }

            cursor = (nl == std::string::npos) ? text.size() + 1 : nl + 1;
        }
        return runs;
    }

    // white-space: nowrap — collapse whitespace, no wrapping, single run.
    if (whiteSpace == "nowrap") {
        auto words = scanWords(text);
        if (words.empty()) return runs;
        std::string collapsed = words.front().text;
        for (size_t i = 1; i < words.size(); ++i) {
            collapsed += ' ';
            collapsed += words[i].text;
        }
        float w = measureWithSpacing(collapsed);
        TextRun run{collapsed, w, lineH,
                    words.front().srcStart, words.back().srcEnd};
        // Edge white space collapses to ONE space, not to none — exactly as
        // the wrapping path below keeps it. `nowrap` forbids the line break,
        // not the space: "RNG " + <b>7/14</b> + " T" painted as RNG7/14T
        // because the node's own trailing and leading spaces were scanned
        // away here, while the intrinsic-width path (which reads the source
        // edges) still counted them — a box one space wider than its text.
        // The line builder trims a kept edge space that lands at a line edge.
        bool hasLeading  = std::isspace(static_cast<unsigned char>(text.front()));
        bool hasTrailing = std::isspace(static_cast<unsigned char>(text.back()));
        if (hasLeading || hasTrailing) {
            float spaceW = measureSpace();
            if (hasLeading) {
                run.text.insert(run.text.begin(), ' ');
                run.width += spaceW;
                run.srcStart = 0;
            }
            if (hasTrailing) {
                run.text.push_back(' ');
                run.width += spaceW;
                run.srcEnd = static_cast<int>(text.size());
            }
        }
        runs.push_back(std::move(run));
        return runs;
    }

    // white-space: normal — collapse whitespace, wrap at word boundaries.
    auto words = scanWords(text);
    if (words.empty()) return runs;

    // Kerning does not stop at a space. Measuring each word on its own and
    // adding a space width between them drops every kern pair that straddles
    // one, so a line comes out wider than the same string shaped in one go —
    // "A V" at 28px Arial by 1.5px — and text overflows the box that was
    // measured for it.
    //
    // So shape the collapsed text ONCE and take every width below as the
    // difference of two caret positions inside that shaping. Word widths and
    // the gaps between them then carry their real context, and the parts sum
    // to the whole by construction.
    //
    // Only for plain spacing: letter-spacing and word-spacing insert advances
    // the shaping does not know about, and their arithmetic below is already
    // correct. Without a cluster-aware consumer caretXAtOffset falls back to
    // prefix measurement, which reproduces the old sum exactly.
    const bool contextualWidths = (letterSpacing == 0 && wordSpacing == 0);
    std::string collapsed;
    std::vector<int> wStart(words.size()), wEnd(words.size());
    if (contextualWidths) {
        for (size_t i = 0; i < words.size(); ++i) {
            if (i) collapsed += ' ';
            wStart[i] = static_cast<int>(collapsed.size());
            collapsed += words[i].text;
            wEnd[i] = static_cast<int>(collapsed.size());
        }
    }
    // Advance summed over the clusters the byte range covers — a length, so it
    // stays correct when the text reorders. Differencing the two endpoints'
    // caret POSITIONS instead looks equivalent and is not: in right-to-left
    // text x decreases with byte offset, and at a direction boundary both
    // endpoints resolve to the same edge, which made a Hebrew word measure
    // 10.7px wider than it is and shifted everything after it.
    auto spanWidth = [&](size_t first, size_t last) -> float {
        return metrics.advanceBetween(collapsed, wStart[first], wEnd[last],
                                      fontFamily, fontSize, fontWeight);
    };
    // The collapsed gap before word k, in context. Word-mode callers re-emit
    // these as their own items, so this has to be the same number the span
    // arithmetic above would attribute to the gap — otherwise the reassembled
    // line disagrees with the one-line measurement of the same words.
    auto gapWidth = [&](size_t k) -> float {
        if (k == 0) return 0.0f;
        if (!contextualWidths) return measureSpace();
        return metrics.advanceBetween(collapsed, wEnd[k - 1], wStart[k],
                                      fontFamily, fontSize, fontWeight);
    };

    // Greedy line packing
    std::string currentLine;
    float currentWidth = 0;
    size_t lineFirstWord = 0;
    // Gap preceding the line currently being built, carried onto its run.
    float curSpaceBefore = 0.0f;
    int runSrcStart = words.front().srcStart;
    int runSrcEnd   = words.front().srcEnd;
    float spaceWidth = measureSpace();

    bool canBreakWord = (overflowWrap == "break-word" || overflowWrap == "anywhere" ||
                         wordBreak == "break-all");

    // Character-level break: called when a single word doesn't fit on the line.
    // Emits one run per character slice, tracking source offsets by adjusting
    // `base` as we advance through the word's source range.
    auto breakWordByChar = [&](const SourceWord& w) {
        std::string partial;
        float partialW = 0;
        int partialStart = w.srcStart;
        for (size_t ci = 0; ci < w.text.size();) {
            size_t n = utf8SeqLen(w.text, ci);
            std::string test = partial + w.text.substr(ci, n);
            float testW = measureWithSpacing(test);
            if (testW > availableWidth && !partial.empty()) {
                runs.push_back({partial, partialW, lineH,
                                partialStart,
                                static_cast<int>(w.srcStart + ci)});
                partial = w.text.substr(ci, n);
                partialW = measureWithSpacing(partial);
                partialStart = static_cast<int>(w.srcStart + ci);
            } else {
                partial = std::move(test);
                partialW = testW;
            }
            ci += n;
        }
        currentLine = partial;
        currentWidth = partialW;
        runSrcStart = partialStart;
        runSrcEnd   = w.srcEnd;
    };

    for (size_t i = 0; i < words.size(); i++) {
        float wordWidth = measureWithSpacing(words[i].text);

        auto startLineAt = [&](size_t k) {
            currentLine = words[k].text;
            lineFirstWord = k;
            currentWidth = contextualWidths ? spanWidth(k, k)
                                            : measureWithSpacing(words[k].text);
            curSpaceBefore = gapWidth(k);
            runSrcStart = words[k].srcStart;
            runSrcEnd   = words[k].srcEnd;
        };

        if (currentLine.empty()) {
            if (canBreakWord && wordWidth > availableWidth) {
                breakWordByChar(words[i]);
            } else {
                startLineAt(i);
            }
        } else {
            // The candidate line measured as one shaped string, not as the
            // running total plus a space plus the word.
            float testWidth = contextualWidths
                ? spanWidth(lineFirstWord, i)
                : currentWidth + spaceWidth + wordWidth;
            if (testWidth <= availableWidth + kFitSlack) {
                currentLine += " " + words[i].text;
                currentWidth = testWidth;
                runSrcEnd = words[i].srcEnd;
            } else {
                runs.push_back({currentLine, currentWidth, lineH,
                                runSrcStart, runSrcEnd});
                runs.back().spaceBefore = curSpaceBefore;

                if (canBreakWord && wordWidth > availableWidth) {
                    breakWordByChar(words[i]);
                } else {
                    startLineAt(i);
                }
            }
        }
    }

    if (!currentLine.empty()) {
        runs.push_back({currentLine, currentWidth, lineH, runSrcStart, runSrcEnd});
        runs.back().spaceBefore = curSpaceBefore;
    }

    // Preserve leading/trailing whitespace from the source as a single space
    // attached to the first/last run. Needed so inline boundaries ("foo "
    // + <em>bar</em>) don't collapse into "foobar" at draw time, and so the
    // line breaker can treat inter-item whitespace as a valid break point.
    if (!runs.empty()) {
        bool hasLeading  = std::isspace(static_cast<unsigned char>(text.front()));
        bool hasTrailing = std::isspace(static_cast<unsigned char>(text.back()));
        float spaceW = measureSpace();
        if (hasLeading) {
            auto& first = runs.front();
            first.text.insert(first.text.begin(), ' ');
            first.width += spaceW;
            first.srcStart = 0;
        }
        if (hasTrailing) {
            auto& last = runs.back();
            last.text.push_back(' ');
            last.width += spaceW;
            last.srcEnd = static_cast<int>(text.size());
        }
        // Tag break opportunities. Every run boundary inside `runs` was a
        // word-space in the source (the packer only splits at whitespace),
        // so interior edges are always breakable. The outer edges inherit
        // whether the source itself had leading/trailing whitespace.
        for (size_t i = 0; i < runs.size(); ++i) {
            runs[i].canBreakBefore = (i > 0) || hasLeading;
            runs[i].canBreakAfter  = (i + 1 < runs.size()) || hasTrailing;
        }
    }

    return runs;
}

static bool transforms(const std::string& textTransform) {
    return !textTransform.empty() && textTransform != "none";
}

// The runs' offsets, which are into the text shown, as offsets into its source.
static void offsetsToSource(std::vector<TextRun>& runs, const TransformedText& shown) {
    if (shown.source.empty()) return;
    for (TextRun& r : runs) {
        r.srcStart = static_cast<int>(shown.sourceOf(static_cast<size_t>(r.srcStart)));
        r.srcEnd = static_cast<int>(shown.sourceOf(static_cast<size_t>(r.srcEnd)));
    }
}

std::vector<TextRun> breakTextIntoRuns(const std::string& srcText,
                                        float availableWidth,
                                        const std::string& fontFamily,
                                        float fontSize,
                                        const std::string& fontWeight,
                                        const std::string& whiteSpace,
                                        TextMetrics& metrics,
                                        const std::string& overflowWrap,
                                        const std::string& wordBreak,
                                        float letterSpacing,
                                        float wordSpacing,
                                        const std::string& textTransform,
                                        const TransformContext& context) {
    // Transformed first, so that every measurement and wrap decision is made
    // with the characters shown.
    if (!transforms(textTransform))
        return breakShownText(srcText, availableWidth, fontFamily, fontSize, fontWeight, whiteSpace, metrics,
                              overflowWrap, wordBreak, letterSpacing, wordSpacing);
    const TransformedText shown = transformText(srcText, textTransform, context);
    auto runs = breakShownText(shown.text, availableWidth, fontFamily, fontSize, fontWeight, whiteSpace, metrics,
                               overflowWrap, wordBreak, letterSpacing, wordSpacing);
    offsetsToSource(runs, shown);
    return runs;
}

float measureRunWidth(const std::string& s, const std::string& fontFamily,
                      float fontSize, const std::string& fontWeight,
                      TextMetrics& metrics, float letterSpacing, float wordSpacing) {
    float w = metrics.measureWidth(s, fontFamily, fontSize, fontWeight);
    if (letterSpacing != 0 && !s.empty())
        w += letterSpacing * static_cast<float>(utf8CodepointCount(s));
    if (wordSpacing != 0) w += wordSpacing * static_cast<float>(wordSpacingSlots(s));
    return w;
}

std::vector<TextRun> segmentPreservedText(const std::string& srcText,
                                          const std::string& fontFamily,
                                          float fontSize,
                                          const std::string& fontWeight,
                                          TextMetrics& metrics,
                                          float letterSpacing,
                                          float wordSpacing,
                                          const std::string& textTransform,
                                          const TransformContext& context) {
    std::vector<TextRun> runs;
    if (srcText.empty()) return runs;
    const TransformedText shown = transforms(textTransform) ? transformText(srcText, textTransform, context)
                                                            : TransformedText{srcText, {}};
    const std::string& text = shown.text;
    const float lineH = metrics.naturalHeight(fontFamily, fontSize, fontWeight);
    const bool contextual = (letterSpacing == 0 && wordSpacing == 0);
    auto isBlank = [](char c) { return c == ' ' || c == '\t'; };

    size_t cursor = 0;
    while (cursor <= text.size()) {
        size_t nl = text.find('\n', cursor);
        size_t lineEnd = (nl == std::string::npos) ? text.size() : nl;
        const std::string line = text.substr(cursor, lineEnd - cursor);
        const int base = static_cast<int>(cursor);
        auto width = [&](size_t a, size_t b) -> float {
            if (a >= b) return 0.0f;
            if (contextual)
                return metrics.advanceBetween(line, static_cast<int>(a), static_cast<int>(b),
                                              fontFamily, fontSize, fontWeight);
            return measureRunWidth(line.substr(a, b - a), fontFamily, fontSize,
                                   fontWeight, metrics, letterSpacing, wordSpacing);
        };

        const size_t firstRun = runs.size();
        size_t p = 0;
        while (p < line.size()) {
            size_t q = p;
            while (q < line.size() && !isBlank(line[q])) ++q;
            size_t r = q;
            while (r < line.size() && isBlank(line[r])) ++r;
            TextRun run{line.substr(p, r - p), width(p, r), lineH,
                        base + static_cast<int>(p), base + static_cast<int>(r)};
            run.hangWidth = width(q, r);
            run.canBreakBefore = runs.size() > firstRun;
            run.canBreakAfter = r > q;
            runs.push_back(std::move(run));
            p = r;
        }
        if (nl != std::string::npos) {
            if (runs.size() == firstRun)
                runs.push_back({"", 0, lineH, base, static_cast<int>(lineEnd)});
            runs.back().forceBreakAfter = true;
        }
        cursor = (nl == std::string::npos) ? text.size() + 1 : nl + 1;
    }
    offsetsToSource(runs, shown);
    return runs;
}

} // namespace htmlayout::layout
