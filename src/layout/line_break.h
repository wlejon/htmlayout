#pragma once
// Where a line may break between two characters: the Unicode line breaking
// algorithm (UAX #14) with what CSS Text asks of it for `line-break`,
// `word-break` and the content language.
#include <cstdint>

namespace htmlayout::layout {

// The line breaking classes, with those that have no rule of their own folded
// into the one they act as (AI, SA, SG and XX are AL).
enum class LineClass : uint8_t {
    AL, BK, CR, LF, NL, CM, SP, ZW, ZWJ, WJ, GL, B2, BA, BB, HY, CB, CL, CP, EX, IN, NS, OP, QU, IS, NU, PO, PR, SY,
    CJ, EB, EM, H2, H3, HL, ID, JL, JV, JT, RI,
};

LineClass lineClassOf(uint32_t cp);

// Whether `cp` is of East Asian width F, W or H.
bool isEastAsianWide(uint32_t cp);

struct LineBreakStyle {
    enum Strictness : uint8_t { Loose, Normal, Strict };
    Strictness strictness = Normal;
    bool cjkLang = false;     // the content language is Chinese or Japanese
    bool keepAll = false;     // letters of every script stay together
    bool keepHangul = false;  // Korean letters stay together
    bool breakAll = false;    // letters of every script part
};

// Reads a text character by character and says before each whether a line may
// start with it.
class LineBreaker {
public:
    explicit LineBreaker(const LineBreakStyle& style) : style_(style) {}

    // `next` is the character after `cp`, 0 when there is none.
    bool breaksBefore(uint32_t cp, uint32_t next = 0);

private:
    LineClass classFor(uint32_t cp) const;
    bool between(LineClass c, uint32_t cp, uint32_t next) const;
    void take(LineClass c, uint32_t cp);

    LineBreakStyle style_;
    bool any_ = false;          // a character was read
    LineClass prev_ = LineClass::AL;  // the last one's class, marks folded into their base
    LineClass prev2_ = LineClass::AL; // the one before it
    bool two_ = false;          // there is one before it
    uint32_t prevCp_ = 0, prev2Cp_ = 0;
    bool spaces_ = false;       // spaces came after prev_
    bool joiner_ = false;       // a zero width joiner came last
    bool number_ = false;       // prev_ ends a number (NU (SY | IS)*)
    bool numberClosed_ = false; // and a closing bracket came after it
    bool opensQuote_ = false;   // prev_ is an opening quotation mark at the start of a word
    bool oddFlags_ = false;     // an odd count of regional indicators ends here
};

}  // namespace htmlayout::layout
