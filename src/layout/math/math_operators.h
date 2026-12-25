#pragma once
// The operator dictionary (MathML Core, appendix B): how an operator is spaced
// and whether it stretches, by its character and the form it is used in.

#include <cstdint>

namespace htmlayout::layout::math {

enum class Form : uint8_t { Infix, Prefix, Postfix };

struct OperatorEntry {
    float lspace = 5.0f / 18, rspace = 5.0f / 18;   // em
    bool stretchy = false;
    bool symmetric = false;
    bool largeop = false;
    bool movablelimits = false;
    bool fence = false;
    bool separator = false;
};

// The entry of `c` in `form`, or, when it has none there, in the first of
// infix, postfix and prefix that has one. A character the dictionary does not
// know is spaced as a relation.
OperatorEntry operatorEntry(char32_t c, Form form);
// The same for an operator written as two characters: && and ++ and :=.
OperatorEntry operatorEntry(char32_t first, char32_t second, Form form);

// Whether the operator stretches along the line (an arrow, a brace over a
// row) and not across it (a fence, an integral).
bool stretchesHorizontally(char32_t c);

// Whether the character is a mark set close over or under its base: a hat, a
// macron, a horizontal brace.
bool isAccentOperator(char32_t c);

}  // namespace htmlayout::layout::math
