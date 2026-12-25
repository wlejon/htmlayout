#include "layout/inline_features.h"
#include "css/font_features.h"
#include "layout/block.h"
#include "layout/formatting_context.h"
#include "layout/ruby.h"
#include "layout/style_cache.h"
#include "layout/style_util.h"
#include "layout/text.h"
#include "layout/text_parts.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <utility>

namespace htmlayout::layout::ifc {

namespace {

bool isText(const IFCItem& it) {
    return !it.isElement && !it.forceBreak && !it.isFloat && it.edge == 0 && !it.dropped &&
           !it.taken && it.node;
}

bool blank(char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; }

// One side of a part's margin, padding or border.
float side(const css::ComputedStyle& s, std::string_view property, float reference, float size) {
    const std::string& v = styleVal(s, property);
    return v == "auto" ? 0.0f : resolveLength(v, reference, size);
}

float borderSide(const css::ComputedStyle& s, std::string_view style, std::string_view width,
                 float reference, float size) {
    const std::string& v = styleVal(s, style);
    if (v.empty() || v == "none" || v == "hidden") return 0.0f;
    return resolveLength(styleVal(s, width), reference, size);
}

LayoutBox::PartBox partEdges(const css::ComputedStyle& s, int part, float reference, float size) {
    LayoutBox::PartBox b;
    b.part = static_cast<uint8_t>(part);
    b.margin = {side(s, "margin-top", reference, size), side(s, "margin-right", reference, size),
                side(s, "margin-bottom", reference, size), side(s, "margin-left", reference, size)};
    b.padding = {side(s, "padding-top", reference, size), side(s, "padding-right", reference, size),
                 side(s, "padding-bottom", reference, size),
                 side(s, "padding-left", reference, size)};
    b.border = {borderSide(s, "border-top-style", "border-top-width", reference, size),
                borderSide(s, "border-right-style", "border-right-width", reference, size),
                borderSide(s, "border-bottom-style", "border-bottom-width", reference, size),
                borderSide(s, "border-left-style", "border-left-width", reference, size)};
    return b;
}

float leftOf(const LayoutBox::PartBox& b) { return b.margin.left + b.border.left + b.padding.left; }
float rightOf(const LayoutBox::PartBox& b) {
    return b.margin.right + b.border.right + b.padding.right;
}

} // namespace

void InlineFeatures::prepare(const InlineCtx& blockCtx, const InlineRunEnv& env, float& cursorY,
                             bool rtl) {
    rtl_ = rtl;
    findBreakingItems();
    if (const std::string& limit = styleVal(block_, Prop::HyphenateLimitLines);
        !limit.empty() && std::isdigit(static_cast<unsigned char>(limit[0])))
        hyphenLimit_ = std::atoi(limit.c_str());
    if (partStylesInUse() && env.startsBlock) {
        letter_ = partOwner(block_, kFirstLetter);
        line_ = partOwner(block_, kFirstLine);
        if (line_) lineStrut_ = partCtx(block_, line_, kFirstLine, 0).strut;
        if (letter_) applyLetter(blockCtx, env, cursorY, rtl);
    }
    readHanging();
    overhangs_ = !rtl && std::any_of(items_.begin(), items_.end(), [](const IFCItem& it) { return it.rubyText; }) &&
                 overhangRubies(items_);
    spaceRuns();
    lineStarts(0, true);
}

// ---------------------------------------------------------------------------
// Space at the ends of runs
// ---------------------------------------------------------------------------

namespace {

RunFont fontOf(const IFCItem& it) {
    RunFont f;
    f.fontSize = it.fontSize;
    f.family = it.family;
    f.weight = it.weight;
    f.features = it.features;
    return f;
}

} // namespace

// text-autospace and text-spacing-trim between runs that stand beside each
// other. The shaper leaves right-to-left text alone, and so does this.
void InlineFeatures::spaceRuns() {
    if (rtl_) return;
    for (const IFCItem& it : items_)
        spaced_ = spaced_ || (isText(it) && it.family &&
                              std::any_of(it.text.begin(), it.text.end(),
                                          [](char c) { return static_cast<unsigned char>(c) >= 0xE3; }));
    if (!spaced_) return;
    trim_ = edgeTrimOf(block_);
    const IFCItem* before = nullptr;
    for (IFCItem& it : items_) {
        if ((it.edge != 0 && it.width == 0) || it.dropped) continue;
        if (!isText(it) || !it.family || it.text.empty() || it.part == kFirstLetter) {
            before = nullptr;
            continue;
        }
        if (before) {
            const float space = spaceBetweenRuns(before->text, it.text, fontOf(it), metrics_);
            it.joinW += space;
            it.leadW += space;
            it.width += space;
        }
        before = &it;
    }
}

void InlineFeatures::lineStarts(size_t at, bool leads) {
    if (!spaced_ && !overhangs_) return;
    while (at < items_.size() && (items_[at].edge != 0 || items_[at].dropped || items_[at].isFloat ||
                                  isSpaceItem(items_[at])))
        ++at;
    if (at == items_.size()) return;
    IFCItem& it = items_[at];
    if (!isText(it) || !it.family) return;
    float less = std::exchange(it.joinW, 0.0f);
    const bool hangs = !std::exchange(started_, true) && startHang_ > 0;
    if ((leads ? trim_.firstStart : trim_.start) && !hangs)
        less += emptyHalfAtStart(it.text, fontOf(it), metrics_);
    it.leadW -= less;
    it.width -= less;
}

// What the line loses of the mark `text`, of item `it`, ends with.
float InlineFeatures::endHalf(const IFCItem& it, std::string_view text) const {
    if (!spaced_ || !(trim_.end || trim_.endToFit) || !isText(it) || !it.family || it.generated) return 0;
    return emptyHalfAtEnd(text, fontOf(it), metrics_);
}

// ---------------------------------------------------------------------------
// Breaks inside items
// ---------------------------------------------------------------------------

const BreakRules& InlineFeatures::rulesFor(const LayoutNode* text) {
    if (text != rulesNode_) {
        rulesNode_ = text;
        rules_ = breakRulesOf(text);
    }
    return rules_;
}

void InlineFeatures::findBreakingItems() {
    const LayoutNode* node = nullptr;
    bool candidate = false;
    for (auto& it : items_) {
        if (it.ruby != 0) {   // whole, with breaks on either side of it
            breaks_ = true;
            continue;
        }
        if (!isText(it) || !it.family) continue;
        if (it.node != node) {
            node = it.node;
            const std::string& ws = styleVal(it.owner, Prop::WhiteSpace);
            const auto src = node->textContent();
            candidate = ws != "nowrap" && ws != "pre" &&
                        (styleVal(node, Prop::Hyphens) == "auto" ||
                         std::any_of(src.begin(), src.end(), [](char c) {
                             return static_cast<unsigned char>(c) >= 0xC2 || c == '-' || c == '?' || c == '|';
                         }));
        }
        if (!candidate) continue;
        it.inner = mayBreakInside(it.text, rulesFor(node));
        breaks_ = breaks_ || it.inner;
    }
}

float InlineFeatures::measure(const std::string& text, const IFCItem& it) const {
    FontFeatureScope features(metrics_, it.features);
    return measureRunWidth(text, *it.family, it.fontSize, *it.weight, metrics_, it.ls, it.ws);
}

bool InlineFeatures::cut(size_t i, float room, bool anywhere) {
    {
        const IFCItem& it = items_[i];
        if (!it.inner || !it.family || it.generated) return false;
        findTextBreaks(it.text, rulesFor(it.node), found_);
        if (!anywhere)
            found_.erase(std::remove_if(found_.begin(), found_.end(),
                                        [](const TextBreak& b) { return b.poor; }),
                         found_.end());
        if (hyphenLimit_ >= 0 && hyphened_ >= hyphenLimit_)
            std::erase_if(found_, [](const TextBreak& b) { return b.hyphen; });
        if (found_.empty()) return false;
    }
    const IFCItem& it = items_[i];
    std::string hyphen;
    float hyphenW = 0;
    if (std::any_of(found_.begin(), found_.end(), [](const TextBreak& b) { return b.hyphen; })) {
        hyphen = hyphenString(it.node);
        hyphenW = measure(hyphen, it);
    }
    auto fits = [&](size_t k) {
        const std::string head = it.text.substr(0, found_[k].at);
        float w = measure(head, it) + it.leadW;
        if (found_[k].hyphen) {
            w += hyphenW;
        } else {
            size_t at = 0;
            const uint32_t cp = codePointBefore(head, head.size(), at);
            if ((hangForce_ || hangAllow_) && isHangingStop(cp)) w -= measure(head.substr(at), it);
            else w -= endHalf(it, head);
        }
        return w <= room + kFitSlack;
    };
    if (!fits(0)) return false;
    // The last break that fits: a line holds a small part of a long text, so
    // step out from the start before closing in.
    size_t good = 0, bad = found_.size();
    for (size_t step = 1; good + step < bad; step *= 2) {
        if (fits(good + step)) good += step;
        else bad = good + step;
    }
    while (bad - good > 1) {
        const size_t mid = (good + bad) / 2;
        if (fits(mid)) good = mid;
        else bad = mid;
    }

    const TextBreak at = found_[good];
    const float headW = measure(it.text.substr(0, at.at), it) + it.leadW;
    cutTextItem(items_, i, at.at, headW, boxes_, pending_);
    IFCItem& head = items_[i];
    IFCItem& rest = items_[i + 1];
    if (rest.text.size() <= 256) rest.width = measure(rest.text, rest);
    head.inner = false;
    if (at.hyphen) {
        head.text += hyphen;
        head.generated = static_cast<int>(hyphen.size());
        head.width += hyphenW;
    }
    return true;
}

bool InlineFeatures::breaksBetweenItems(size_t before, size_t after) {
    if (!breaks_) return false;
    // After a ruby annotation it is its base that the text follows.
    while (before > 0 && (items_[before].rubyText || items_[before].edge != 0)) --before;
    const IFCItem& a = items_[before];
    const IFCItem& b = items_[after];
    if (!isText(a) || !isText(b) || a.text.empty() || b.text.empty()) return false;
    if (!(a.inner || b.inner || a.ruby != 0 || b.ruby != 0)) return false;
    size_t at = 0;
    const uint32_t last = codePointBefore(a.text, a.text.size(), at);
    at = 0;
    const uint32_t first = nextCodePoint(b.text, at);
    if (last < 0x80 && first < 0x80) return false;
    const BreakRules& r = rulesFor(a.node);
    if (last == kSoftHyphen) return r.softHyphens;
    return breaksBetween(last, first, r);
}

void InlineFeatures::lineBuilt(size_t end) {
    if (hyphenLimit_ < 0) return;
    while (end > 0 && items_[end - 1].edge != 0) --end;
    hyphened_ = end > 0 && isText(items_[end - 1]) && items_[end - 1].generated > 0 ? hyphened_ + 1 : 0;
}

void InlineFeatures::endLine(size_t end) {
    if (!breaks_ || end == 0 || end >= items_.size()) return;
    size_t p = end;
    while (p > 0 && !isText(items_[p - 1])) {
        if (items_[p - 1].edge == 0) return;
        --p;
    }
    if (p == 0) return;
    size_t n = end;
    while (n < items_.size() && items_[n].edge != 0) ++n;
    if (n == items_.size() || !isText(items_[n]) || isSpaceItem(items_[n])) return;
    IFCItem& it = items_[p - 1];
    size_t at = 0;
    if (!it.family || it.generated ||
        codePointBefore(it.text, it.text.size(), at) != kSoftHyphen ||
        !rulesFor(it.node).softHyphens)
        return;
    const std::string hyphen = hyphenString(it.node);
    it.width += measure(hyphen, it);
    it.text += hyphen;
    it.generated = static_cast<int>(hyphen.size());
    it.inner = false;
}

// ---------------------------------------------------------------------------
// Part styles
// ---------------------------------------------------------------------------

const InlineCtx& InlineFeatures::partCtx(LayoutNode* owner, const LayoutNode* holder, int part,
                                         float size) {
    for (const auto& p : partCtx_)
        if (p->owner == owner && p->part == part) return p->ctx;
    const css::ComputedStyle& style = *holder->partStyle(part);
    const css::ComputedStyle& base = holder->computedStyle();
    // The block may only have inherited the part from an ancestor: what it
    // sets for itself counts as an inner element's does.
    const css::ComputedStyle& own = owner->computedStyle();
    auto value = [&](std::string_view p) -> const std::string& {
        return partValue(part, style, base, own, p);
    };
    auto entry = std::make_unique<PartCtx>();
    entry->owner = owner;
    entry->part = part;
    InlineCtx& c = entry->ctx;
    c.box = owner;
    c.fontSize = size > 0 ? size : resolveLength(value("font-size"), fontSize_, fontSize_);
    c.family = &value("font-family");
    c.weight = &value("font-weight");
    c.features = css::internFontFeatures(css::fontVariantsOf(value),
                                         value("font-feature-settings"), value("font-kerning"),
                                         value("tab-size"), {},
                                         css::cjkSpacing(value("text-autospace"), value("text-spacing-trim")));
    c.whiteSpace = &styleVal(owner, Prop::WhiteSpace);
    c.transform = &value("text-transform");
    c.ls = resolveLength(value("letter-spacing"), 0, c.fontSize);
    c.ws = resolveLength(value("word-spacing"), 0, c.fontSize);
    {
        FontFeatureScope features(metrics_, c.features);
        c.spaceWidth =
            metrics_.measureWidth(" ", *c.family, c.fontSize, *c.weight) + c.ls + c.ws;
    }
    c.strut = computeStrut(*c.family, *c.weight, value("line-height"), c.fontSize, metrics_);
    const std::string& emphasis = value("text-emphasis-style");
    if (!emphasis.empty() && emphasis != "none")
        roomForEmphasis(c.strut, value("text-emphasis-position"), *c.family, *c.weight, c.fontSize,
                        metrics_);
    partCtx_.push_back(std::move(entry));
    return partCtx_.back()->ctx;
}

// An item's text from its source again, under another text-transform.
std::string InlineFeatures::sourceText(const IFCItem& it, const std::string& transform) const {
    const std::string_view src = it.node->textContent();
    std::string text = it.text.substr(0, it.text.size() - static_cast<size_t>(it.generated));
    if (it.srcStart >= 0 && it.srcEnd <= static_cast<int>(src.size()) && it.srcStart < it.srcEnd) {
        const std::string_view own = src.substr(static_cast<size_t>(it.srcStart),
                                                static_cast<size_t>(it.srcEnd - it.srcStart));
        if (std::none_of(own.begin(), own.end(), blank)) text = std::string(own);
        if (transform == "capitalize" && it.srcStart > 0 &&
            !blank(src[static_cast<size_t>(it.srcStart) - 1]))
            return text;
    }
    if (transform.empty() || transform == "none") return text;
    return applyTextTransform(text, transform, {.lang = contentLanguage(it.node)});
}

void InlineFeatures::restyle(IFCItem& it, const InlineCtx& c, int part) {
    it.above = c.strut.above;
    it.below = c.strut.below;
    it.baseline = c.strut.ascent;
    if (it.edge != 0) return;
    it.part = static_cast<uint8_t>(part);
    it.spaceW = c.spaceWidth;
    if (it.text == " " && !it.preserved) {
        it.width = c.spaceWidth;
        if (it.height > 0) it.height = c.strut.ascent + c.strut.descent;
        it.fontSize = c.fontSize;
        return;
    }
    it.family = c.family;
    it.weight = c.weight;
    it.features = c.features;
    it.fontSize = c.fontSize;
    it.ls = c.ls;
    it.ws = c.ws;
    it.height = c.strut.ascent + c.strut.descent;
    it.text = sourceText(it, *c.transform);
    const float before = it.width;
    it.width = measure(it.text, it) + it.leadW + it.trailW;
    if (it.hangW > 0 && before > 0) it.hangW *= it.width / before;
}

void InlineFeatures::dress(size_t i) {
    IFCItem& it = items_[i];
    if (it.plain || it.part != 0 || it.isElement || it.forceBreak || it.isFloat || it.dropped ||
        it.taken || !it.node)
        return;
    LayoutNode* owner = it.edge != 0 ? it.node : it.owner;
    if (!owner) return;
    it.plain = std::make_shared<IFCItem>(it);
    restyle(it, partCtx(owner, line_, kFirstLine, 0), kFirstLine);
}

void InlineFeatures::undressFrom(size_t i) {
    for (; i < items_.size(); ++i) {
        IFCItem& it = items_[i];
        if (!it.plain) continue;
        IFCItem back = *it.plain;
        if (back.srcStart != it.srcStart || back.srcEnd != it.srcEnd) {
            // The rest of a run that was cut: its own part of the text.
            back.text = it.text;
            back.srcStart = it.srcStart;
            back.srcEnd = it.srcEnd;
            back.generated = 0;
            back.text = sourceText(back, styleVal(back.node, Prop::TextTransform));
            back.leadW = back.joinW = 0;
            back.width = measure(back.text, back) + back.trailW;
            back.canBreakBefore = it.canBreakBefore;
            back.canBreakAfter = it.canBreakAfter;
        }
        it = std::move(back);
    }
}

// The items that hold the first letter and the punctuation belonging to it,
// each cut so that it holds nothing else.
std::vector<size_t> InlineFeatures::letterItems() {
    std::vector<size_t> at;
    size_t cutAt = std::string::npos;   // where the last of them ends
    bool have = false;
    for (size_t k = 0; k < items_.size(); ++k) {
        const IFCItem& it = items_[k];
        if (it.edge != 0 || it.isFloat || it.dropped) continue;
        if (!isText(it) || !it.family) break;
        if (it.text.empty()) continue;
        size_t p = 0;
        bool stop = false;
        while (p < it.text.size()) {
            size_t next = p;
            const uint32_t cp = nextCodePoint(it.text, next);
            if (cp <= ' ') { stop = true; break; }
            const bool punct = isPunctuation(cp);
            if (!have) {
                have = !punct;
            } else if (!isCombiningMark(cp) && !(punct && !isDashOrOpen(cp))) {
                stop = true;
                break;
            }
            p = next;
        }
        if (p > 0) {
            at.push_back(k);
            cutAt = p;
        }
        if (stop) break;
    }
    if (!have || at.empty()) return {};
    const size_t last = at.back();
    if (cutAt < items_[last].text.size()) {
        const float w = measure(items_[last].text.substr(0, cutAt), items_[last]);
        cutTextItem(items_, last, cutAt, w, boxes_, pending_);
        items_[last].canBreakAfter = false;
        IFCItem& rest = items_[last + 1];
        rest.canBreakBefore = false;
        rest.width = measure(rest.text, rest);
    }
    return at;
}

void InlineFeatures::applyLetter(const InlineCtx& blockCtx, const InlineRunEnv& env,
                                 float& cursorY, bool rtl) {
    const std::vector<size_t> at = letterItems();
    if (at.empty()) return;
    const css::ComputedStyle& style = *letter_->partStyle(kFirstLetter);

    const std::string& flt = styleVal(style, "float");
    const bool floated = flt == "left" || flt == "right";
    float lines = 0, sink = 0, size = 0;
    if (!floated && parseInitialLetter(styleVal(style, "initial-letter"), lines, sink)) {
        const css::ComputedStyle& base = letter_->computedStyle();
        const css::ComputedStyle& own = items_[at[0]].owner->computedStyle();
        size = initialLetterSize(lines, partValue(kFirstLetter, style, base, own, "font-family"),
                                 partValue(kFirstLetter, style, base, own, "font-weight"), block_,
                                 fontSize_, blockCtx.strut.lineHeight, metrics_);
        if (size <= 0) sink = 0;
    }

    const InlineCtx* ctx = nullptr;
    for (size_t k : at) {
        IFCItem& it = items_[k];
        const InlineCtx& c = partCtx(it.owner, letter_, kFirstLetter, size);
        if (!ctx) ctx = &c;
        restyle(it, c, kFirstLetter);
        it.breakMode = 0;
        it.inner = false;
    }

    if (floated || size > 0) {
        if (size > 0 && lines > sink) cursorY += (lines - sink) * blockCtx.strut.lineHeight;
        dropLetter(at, style, sink, blockCtx, *ctx, env, cursorY, floated ? flt == "left" : !rtl);
        return;
    }

    const LayoutBox::PartBox edges = partEdges(style, kFirstLetter, available_, ctx->fontSize);
    IFCItem& leftmost = items_[rtl ? at.back() : at.front()];
    leftmost.leadW = leftOf(edges);
    leftmost.width += leftmost.leadW;
    IFCItem& rightmost = items_[rtl ? at.front() : at.back()];
    rightmost.trailW = rightOf(edges);
    rightmost.width += rightmost.trailW;

    const std::string& va = styleVal(style, "vertical-align");
    float shift = 0;
    if (va == "super") shift = blockCtx.fontSize / 3.0f + 1.0f;
    else if (va == "sub") shift = -(blockCtx.fontSize / 5.0f + 1.0f);
    else if (!va.empty() && (std::isdigit(static_cast<unsigned char>(va[0])) || va[0] == '-' ||
                             va[0] == '.' || va[0] == 'c'))
        shift = resolveLength(va, ctx->strut.lineHeight, ctx->fontSize);
    for (size_t k : at) items_[k].shift += shift;
}

// A floated letter, or (`drop` > 0) an initial letter sunk that many lines:
// taken off the lines, which keep clear of its margin box.
void InlineFeatures::dropLetter(const std::vector<size_t>& at, const css::ComputedStyle& style,
                                float drop, const InlineCtx& blockCtx, const InlineCtx& c,
                                const InlineRunEnv& env, float cursorY, bool isLeft) {
    LayoutBox::PartBox box = partEdges(style, kFirstLetter, available_, c.fontSize);
    float textW = 0;
    for (size_t k : at) textW += items_[k].width;
    const float total = leftOf(box) + textW + rightOf(box);
    std::pair<float, float> band{0.0f, available_};
    if (env.band) band = env.band(cursorY, blockCtx.strut.lineHeight);
    const float left = isLeft ? band.first : band.second - total;

    const float above = box.margin.top + box.border.top + box.padding.top;
    const float below = box.padding.bottom + box.border.bottom + box.margin.bottom;
    float baseline;
    letterFloat_ = {left, cursorY, total, 0};
    if (drop > 0) {
        const float lh = blockCtx.strut.lineHeight;
        baseline = cursorY + (drop - 1.0f) * lh + blockCtx.strut.above;
        const float cap = metrics_.capHeight(*c.family, c.fontSize, *c.weight);
        box.contentRect = {left + leftOf(box), baseline - cap, textW, cap};
        letterFloat_.height = drop * lh + box.margin.bottom;
    } else {
        box.contentRect = {left + leftOf(box), cursorY + above, textW, c.strut.lineHeight};
        baseline = box.contentRect.y + c.strut.above;
        letterFloat_.height = above + c.strut.lineHeight + below;
    }

    float x = box.contentRect.x;
    for (size_t n = 0; n < at.size(); ++n) {
        IFCItem& it = items_[rtl_ ? at[at.size() - 1 - n] : at[n]];
        LetterRun r{it.node, it.owner, {}};
        r.run.x = x;
        r.run.y = baseline - it.baseline;
        r.run.width = it.width;
        r.run.height = it.height;
        r.run.text = it.text;
        r.run.srcStart = it.srcStart;
        r.run.srcEnd = it.srcEnd;
        r.run.part = kFirstLetter;
        r.run.fontSize = it.fontSize;
        letterRuns_.push_back(std::move(r));
        x += it.width;
        it.dropped = it.taken = true;
        it.width = 0;
        // The line it is off is as high as the rest of it.
        it.above = blockCtx.strut.above;
        it.below = blockCtx.strut.below;
        it.baseline = blockCtx.strut.ascent;
        it.height = blockCtx.strut.ascent + blockCtx.strut.descent;
    }
    block_->box.partBoxes.push_back(box);

    letterLeft_ = isLeft;
    if (env.addFloat) env.addFloat(letterFloat_, isLeft);
    else ownFloat_ = true;
}

std::pair<float, float> InlineFeatures::clearOfLetter(std::pair<float, float> band, float y) const {
    if (!ownFloat_ || y >= letterFloat_.y + letterFloat_.height - 0.01f) return band;
    if (letterLeft_) band.first = std::max(band.first, letterFloat_.x + letterFloat_.width);
    else band.second = std::min(band.second, letterFloat_.x);
    if (band.second < band.first) band.second = band.first;
    return band;
}

// ---------------------------------------------------------------------------
// Hanging punctuation
// ---------------------------------------------------------------------------

void InlineFeatures::readHanging() {
    const std::string& v = styleVal(block_, Prop::HangingPunctuation);
    if (v.empty() || v == "none") return;
    hangFirst_ = v.find("first") != std::string::npos;
    hangLast_ = v.find("last") != std::string::npos;
    hangForce_ = v.find("force-end") != std::string::npos;
    hangAllow_ = v.find("allow-end") != std::string::npos;
    hanging_ = hangFirst_ || hangLast_ || hangForce_ || hangAllow_;
    if (!hangFirst_) return;
    for (const auto& it : items_) {
        if (it.taken) return;
        if (it.edge != 0 || it.isFloat || it.dropped) continue;
        if (!isText(it) || !it.family || it.part == kFirstLetter || it.text.empty()) return;
        size_t p = 0;
        if (isHangingOpen(nextCodePoint(it.text, p))) startHang_ = measure(it.text.substr(0, p), it);
        return;
    }
}

// The advance of the mark `it` ends with, when it may hang: a stop or comma,
// and at the end of the last line (`atEnd`) a closing quote or bracket.
float InlineFeatures::hangWidth(const IFCItem& it, bool atEnd) const {
    if (!isText(it) || !it.family || it.text.empty() || it.generated) return 0;
    size_t at = 0;
    const uint32_t cp = codePointBefore(it.text, it.text.size(), at);
    if (((hangForce_ || hangAllow_) && isHangingStop(cp)) ||
        (atEnd && hangLast_ && isHangingClose(cp)))
        return measure(it.text.substr(at), it);
    return 0;
}

float InlineFeatures::endRoom(size_t i) {
    if (!hanging_ && !spaced_) return 0;
    size_t n = i + 1;
    while (n < items_.size() && (items_[n].edge != 0 || items_[n].dropped)) ++n;
    const bool atEnd = n == items_.size();
    if (!atEnd && !items_[n].forceBreak && !isSpaceItem(items_[n]) && !breaksBetweenItems(i, n))
        return 0;
    const float hung = hangWidth(items_[i], atEnd);
    return hung > 0 ? hung : endHalf(items_[i], items_[i].text);
}

float InlineFeatures::hangLine(bool first, bool last, size_t start, size_t end, float available,
                               float& totalWidth) {
    if (!hanging_ && !spaced_) return 0;
    const float startW = first ? startHang_ : 0.0f;
    float endW = 0;
    for (size_t k = end; k > start; --k) {
        const IFCItem& it = items_[k - 1];
        if (it.edge != 0 || it.dropped || it.isFloat || it.forceBreak || (it.width == 0 && it.text.empty()))
            continue;
        const float hung = hangWidth(it, last);
        size_t at = 0;
        const bool stop = hung > 0 && isHangingStop(codePointBefore(it.text, it.text.size(), at));
        const bool always = hung > 0 ? !stop || hangForce_ : trim_.end;
        if (always || totalWidth - startW > available + kFitSlack) endW = hung > 0 ? hung : endHalf(it, it.text);
        break;
    }
    totalWidth = std::max(0.0f, totalWidth - startW - endW);
    return rtl_ ? endW : startW;
}

// ---------------------------------------------------------------------------
// Records
// ---------------------------------------------------------------------------

void InlineFeatures::placedFirstLine(float x, float baseline, float width) {
    if (!line_) return;
    LayoutBox::PartBox b;
    b.part = kFirstLine;
    b.contentRect = {x, baseline - lineStrut_.ascent, width,
                     lineStrut_.ascent + lineStrut_.descent};
    block_->box.partBoxes.push_back(b);
}

void InlineFeatures::placedPart(const IFCItem& item, const PlacedTextRun& run) {
    if (item.part != kFirstLetter) return;
    for (auto& b : block_->box.partBoxes) {
        if (b.part != kFirstLetter) continue;
        const float right = std::max(b.contentRect.x + b.contentRect.width, run.x + run.width);
        b.contentRect.x = std::min(b.contentRect.x, run.x);
        b.contentRect.width = right - b.contentRect.x;
        return;
    }
    LayoutBox::PartBox b = partEdges(*letter_->partStyle(kFirstLetter), kFirstLetter, available_,
                                     item.fontSize);
    b.contentRect = {run.x, run.y, run.width, run.height};
    block_->box.partBoxes.push_back(b);
}

void InlineFeatures::finish(
    const std::function<void(const LayoutNode*, float&, float&)>& originOf, float& cursorY) {
    for (size_t k = letterRuns_.size(); k-- > 0;) {
        LetterRun& r = letterRuns_[k];
        float ox = 0, oy = 0;
        originOf(r.owner, ox, oy);
        r.run.x -= ox;
        r.run.y -= oy;
        LayoutBox& box = r.node->box;
        const Rect at{r.run.x, r.run.y, r.run.width, r.run.height};
        if (box.textRuns.empty()) {
            box.contentRect = at;
        } else {
            const Rect cr = box.contentRect;
            const float left = std::min(cr.x, at.x), top = std::min(cr.y, at.y);
            box.contentRect = {left, top, std::max(cr.x + cr.width, at.x + at.width) - left,
                               std::max(cr.y + cr.height, at.y + at.height) - top};
        }
        box.textRuns.insert(box.textRuns.begin(), std::move(r.run));
    }
    letterRuns_.clear();
    if (!ownFloat_) return;
    if (nodeEstablishesBFC(block_)) {
        cursorY = std::max(cursorY, letterFloat_.y + letterFloat_.height);
    } else {
        LayoutBox::EscapedFloat f;
        f.x = letterFloat_.x;
        f.y = letterFloat_.y;
        f.width = letterFloat_.width;
        f.height = letterFloat_.height;
        f.isLeft = letterLeft_;
        block_->box.escapedFloats.push_back(f);
    }
}

} // namespace htmlayout::layout::ifc
