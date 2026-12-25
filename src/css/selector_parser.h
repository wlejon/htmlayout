#pragma once
// Selector text to a SelectorChain, and to its canonical text (CSSOM §5).
#include "css/selector.h"

#include <string>
#include <string_view>
#include <vector>

namespace htmlayout::css {

// Where a selector is being read, which decides what may stand in it.
struct SelectorContext {
    const SelectorNamespaces* namespaces = nullptr;
    bool strict = false;            // :is() and :where() forgive nothing (@supports selector())
    bool text = false;              // the canonical text is wanted
    bool insideHas = false;         // in the argument of a :has(): no other :has()
    bool noPseudoElements = false;  // in an argument
    bool compoundOnly = false;      // in :host() or ::slotted(): no combinators
    bool afterPart = false;         // an argument after ::part(): pseudo-classes alone
    bool noDefaultNamespace = false;  // in :is(), :where() or :not()
};

// `in` with each comment as one kSelectorComment, a NUL as U+FFFD and what the
// end of the text closes written out (CSS Syntax 3 §5.4). False when a bracket
// closes another's kind or a string breaks off at a newline.
inline constexpr char kSelectorComment = '\x02';
bool prepareSelectorText(const std::string& in, std::string& out);

// The parts between the commas of `text` (prepared) outside brackets and strings.
std::vector<std::string> splitSelectorCommas(const std::string& text);

struct ParsedSelector {
    SelectorChain chain;  // empty when it is not one
    std::string text;     // canonical, when asked for
};
// One complex selector of prepared text.
ParsedSelector parseComplexSelector(const std::string& text, const SelectorContext& context);

}  // namespace htmlayout::css
