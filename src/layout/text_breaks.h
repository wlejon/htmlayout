#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace htmlayout::layout {

struct LayoutNode;
struct TransformContext;   // text_case.h

// Where a line may break inside a stretch of text that has no white space: at
// soft hyphens and zero width spaces, between the characters of scripts
// written without spaces, and at hyphenation points.

// The code point at byte `i` of UTF-8 text; `i` moves past it. An ill-formed
// byte is returned as itself.
uint32_t nextCodePoint(std::string_view s, size_t& i);
// The code point that ends at byte `end`; `start` receives its first byte.
uint32_t codePointBefore(std::string_view s, size_t end, size_t& start);

inline constexpr uint32_t kSoftHyphen = 0x00AD;
inline constexpr uint32_t kZeroWidthSpace = 0x200B;

bool isPunctuation(uint32_t cp);          // Unicode P*
bool isOpeningPunctuation(uint32_t cp);   // Ps, Pi and the full-width brackets
bool isDashOrOpen(uint32_t cp);           // Ps and Pd: they never follow a first letter
bool isCombiningMark(uint32_t cp);        // marks, variation selectors and joiners
bool isIdeographic(uint32_t cp);          // characters that break on either side
bool isHangingStop(uint32_t cp);          // the stops and commas hanging-punctuation hangs
bool isHangingOpen(uint32_t cp);          // Ps, Pi, Pf and quotation marks
bool isHangingClose(uint32_t cp);         // Pe, Pi, Pf and quotation marks

struct BreakRules {
    enum Strictness : uint8_t { Loose, Normal, Strict };
    Strictness strictness = Normal;
    bool cjkLang = false;      // the content language is Chinese or Japanese
    bool keepAll = false;      // word-break: keep-all
    bool phrase = false;       // word-break: auto-phrase, Japanese content
    bool softHyphens = true;   // hyphens: manual or auto
    bool autoHyphens = false;  // hyphens: auto, in a language there are rules for
    std::string lang;          // the content language, where autoHyphens
    uint8_t minWord = 5, minBefore = 2, minAfter = 2;
};

// The rules a text node's own style and content language ask for.
BreakRules breakRulesOf(const LayoutNode* text);

struct TextBreak {
    uint32_t at = 0;      // byte offset the next line would start at
    bool hyphen = false;  // a line that breaks here ends with a hyphen
    bool poor = false;    // inside a phrase: used when nothing better fits
};

// Whether `text` could hold any break at all, without finding them.
bool mayBreakInside(std::string_view text, const BreakRules& rules);

// Every break inside `text`, ascending, none at either end.
void findTextBreaks(std::string_view text, const BreakRules& rules,
                    std::vector<TextBreak>& out);

// Whether a line may break between two adjoining characters.
bool breaksBetween(uint32_t before, uint32_t after, const BreakRules& rules);

// The string `hyphenate-character` puts at the end of a hyphenated line.
std::string hyphenString(const LayoutNode* text);

// The widest stretch of `word` no line may break inside, a hyphen counted
// where one would show.
float widestPiece(const LayoutNode* text, const std::string& word, const BreakRules& rules,
                  const std::function<float(const std::string&)>& measure);

// The content language in effect on a node, or empty.
std::string contentLanguage(const LayoutNode* node);

// What `transform` (text-transform) needs to know of a text node: its content
// language, looked up only when there is a transform.
TransformContext transformContextOf(const LayoutNode* text, std::string_view transform);

} // namespace htmlayout::layout
