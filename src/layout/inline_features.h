#pragma once
// What the line builder (block_inline.cpp) does only for some text: breaks
// inside words, ::first-letter, ::first-line and hanging punctuation. A run
// that has none of them costs one look at each of its items.

#include "layout/block_inline_items.h"
#include "layout/block_internal.h"
#include "layout/line_edges.h"
#include "layout/text_breaks.h"
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace htmlayout::layout::ifc {

class InlineFeatures {
public:
    InlineFeatures(LayoutNode* block, float available, float fontSize, TextMetrics& metrics,
                   std::vector<IFCItem>& items, std::vector<InlineBox>& boxes,
                   std::vector<PendingStatic>& pendingStatic)
        : block_(block), available_(available), fontSize_(fontSize), metrics_(metrics),
          items_(items), boxes_(boxes), pending_(pendingStatic) {}

    // Finds what applies to the run and takes a dropped first letter out of
    // it. A raised letter moves `cursorY` down.
    void prepare(const InlineCtx& blockCtx, const InlineRunEnv& env, float& cursorY, bool rtl);

    // -- breaks inside items --
    // Cut item i at the last place inside it that leaves at most `room`
    // before it. False when there is none. Breaks inside a phrase are taken
    // only with `anywhere`.
    bool cut(size_t i, float room, bool anywhere);
    // Whether the characters on either side of an item boundary part a line.
    bool breaksBetweenItems(size_t before, size_t after);
    // A line is about to end before item `end`: a soft hyphen there shows.
    void endLine(size_t end);
    // The line before item `end` is built: counts the hyphenated lines in a
    // row, of which hyphenate-limit-lines allows so many.
    void lineBuilt(size_t end);

    // -- space at the ends of runs --
    // A line starts with item `at`; it leads when it is the block's first or
    // follows a forced break. Takes off what the item had for the one before
    // it, and the empty half of an opening bracket as text-spacing-trim says.
    void lineStarts(size_t at, bool leads);

    // -- ::first-line --
    bool styledFirstLine() const { return line_ != nullptr; }
    void dress(size_t i);        // item i is being tried on the first line
    void undressFrom(size_t i);  // items from i on turned out not to be on it
    const StrutMetrics& strutOf(bool firstLine, const StrutMetrics& plain) const {
        return firstLine && line_ ? lineStrut_ : plain;
    }

    // -- a floated or initial first letter --
    bool narrowsLines() const { return ownFloat_; }
    std::pair<float, float> clearOfLetter(std::pair<float, float> band, float y) const;

    // -- hanging punctuation --
    float startHang() const { return startHang_; }
    // How much of item i may stand past the line's end if the line ends there.
    float endRoom(size_t i);
    // Takes hanging punctuation, and the empty half of a closing one that
    // text-spacing-trim takes, out of a built line's width; returns how far
    // left of its place the line starts.
    float hangLine(bool first, bool last, size_t start, size_t end, float available,
                   float& totalWidth);

    // -- records --
    void placedFirstLine(float x, float baseline, float width);
    void placedPart(const IFCItem& item, const PlacedTextRun& run);
    // After everything is rebased: records a dropped letter's runs, and its
    // float with the block or the formatting context around it. `originOf`
    // gives the content origin of an inline box.
    void finish(const std::function<void(const LayoutNode*, float&, float&)>& originOf,
                float& cursorY);

private:
    struct PartCtx { const LayoutNode* owner; int part; InlineCtx ctx; };
    struct LetterRun { LayoutNode* node; const LayoutNode* owner; PlacedTextRun run; };

    const BreakRules& rulesFor(const LayoutNode* text);
    void findBreakingItems();
    void readHanging();
    void spaceRuns();
    float endHalf(const IFCItem& it, std::string_view text) const;
    float hangWidth(const IFCItem& it, bool atEnd) const;
    const InlineCtx& partCtx(LayoutNode* owner, const LayoutNode* holder, int part, float size);
    void restyle(IFCItem& it, const InlineCtx& c, int part);
    std::string sourceText(const IFCItem& it, const std::string& transform) const;
    float measure(const std::string& text, const IFCItem& it) const;
    std::vector<size_t> letterItems();
    void applyLetter(const InlineCtx& blockCtx, const InlineRunEnv& env, float& cursorY, bool rtl);
    void dropLetter(const std::vector<size_t>& at, const css::ComputedStyle& style, float drop,
                    const InlineCtx& blockCtx, const InlineCtx& c, const InlineRunEnv& env,
                    float cursorY, bool isLeft);

    LayoutNode* block_;
    float available_, fontSize_;
    TextMetrics& metrics_;
    std::vector<IFCItem>& items_;
    std::vector<InlineBox>& boxes_;
    std::vector<PendingStatic>& pending_;

    bool breaks_ = false;
    const LayoutNode* rulesNode_ = nullptr;
    BreakRules rules_;
    std::vector<TextBreak> found_;
    int hyphenLimit_ = -1;   // hyphenate-limit-lines; -1 for no limit
    int hyphened_ = 0;       // hyphenated lines in a row up to here

    const LayoutNode* line_ = nullptr;     // whose ::first-line applies
    const LayoutNode* letter_ = nullptr;   // whose ::first-letter applies
    StrutMetrics lineStrut_;
    std::vector<std::unique_ptr<PartCtx>> partCtx_;

    std::vector<LetterRun> letterRuns_;
    Rect letterFloat_;
    bool letterLeft_ = true;
    bool ownFloat_ = false;

    bool hanging_ = false, hangFirst_ = false, hangLast_ = false;
    bool hangForce_ = false, hangAllow_ = false;
    bool rtl_ = false;
    float startHang_ = 0;

    bool spaced_ = false;   // some text is East Asian, on lines from left to right
    bool overhangs_ = false;  // a ruby annotation stands over the text beside its base
    bool started_ = false;  // the first line has
    EdgeTrim trim_;
};

} // namespace htmlayout::layout::ifc
