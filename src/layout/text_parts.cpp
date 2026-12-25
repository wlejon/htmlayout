#include "layout/text_parts.h"
#include "css/font_features.h"
#include "layout/formatting_context.h"
#include "layout/style_cache.h"
#include "layout/style_util.h"
#include "layout/text.h"
#include "layout/text_breaks.h"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <vector>

namespace htmlayout::layout {

namespace {

std::atomic<bool> g_partStyles{false};

bool outOfFlow(const LayoutNode* n) {
    const std::string& pos = styleVal(n, Prop::Position);
    if (pos == "absolute" || pos == "fixed") return true;
    const std::string& f = styleVal(n, Prop::Float);
    return f == "left" || f == "right";
}

bool isPlainBlock(const std::string& d) { return d == "block" || d == "list-item"; }

bool holdsParts(const std::string& d) {
    return isPlainBlock(d) || d == "flow-root" || d == "inline-block" || d == "table-cell" ||
           d == "table-caption";
}

// Whether `child` is the first thing in `parent`'s flow.
bool leads(const LayoutNode* child, const LayoutNode* parent) {
    for (const LayoutNode* c : parent->children()) {
        if (c == child) return true;
        if (c->isTextNode()) {
            const auto text = c->textContent();
            if (std::all_of(text.begin(), text.end(), [](char ch) {
                    return std::isspace(static_cast<unsigned char>(ch));
                }))
                continue;
            return false;
        }
        if (styleVal(c, Prop::Display) == "none" || outOfFlow(c)) continue;
        return false;
    }
    return false;
}

} // namespace

void notePartStyles() { g_partStyles.store(true, std::memory_order_relaxed); }
bool partStylesInUse() { return g_partStyles.load(std::memory_order_relaxed); }

const LayoutNode* partOwner(const LayoutNode* block, int part) {
    for (const LayoutNode* n = block; n;) {
        if (n->isTextNode()) return nullptr;
        const std::string& display = styleVal(n, Prop::Display);
        if (holdsParts(display) && n->partStyle(part)) return n;
        if (!isPlainBlock(display) || outOfFlow(n)) return nullptr;
        const LayoutNode* p = n->parent();
        if (!p || !holdsParts(styleVal(p, Prop::Display)) || !leads(n, p)) return nullptr;
        n = p;
    }
    return nullptr;
}

uintptr_t partKeyOf(const LayoutNode* block) {
    const auto letter = reinterpret_cast<uintptr_t>(partOwner(block, kFirstLetter));
    const auto line = reinterpret_cast<uintptr_t>(partOwner(block, kFirstLine));
    return letter * 31u + line;
}

const std::string& partValue(int kind, const css::ComputedStyle& part,
                             const css::ComputedStyle& base,
                             const css::ComputedStyle& el, std::string_view property) {
    const std::string& p = styleVal(part, property);
    if (&el == &base) return p;
    const std::string& b = styleVal(base, property);
    if (kind == kFirstLetter) return p != b ? p : styleVal(el, property);
    const std::string& e = styleVal(el, property);
    return e != b ? e : p;
}

const LayoutNode* partStyleHolder(const LayoutNode* text, int part) {
    for (const LayoutNode* n = text ? text->parent() : nullptr; n; n = n->parent())
        if (n->partStyle(part)) return n;
    return nullptr;
}

bool needsLineFeatures(const LayoutNode* block) {
    if (partStylesInUse() && partKeyOf(block) != 0) return true;
    auto set = [&](Prop p, std::string_view none) {
        const std::string& v = styleVal(block, p);
        return !v.empty() && v != none;
    };
    if (styleVal(block, Prop::Hyphens) == "auto" || set(Prop::HangingPunctuation, "none") ||
        set(Prop::TextEmphasisStyle, "none") || styleVal(block, Prop::LineBreak) == "anywhere")
        return true;
    if (set(Prop::TextAlignLast, "auto") || styleVal(block, Prop::TextAlign).starts_with("justify") ||
        (set(Prop::TextIndent, "0") && styleVal(block, Prop::TextIndent) != "0px"))
        return true;
    for (const LayoutNode* c : block->children()) {
        if (!c->isTextNode()) continue;
        const auto text = c->textContent();
        // A soft hyphen or zero width space, or text written without spaces.
        for (size_t i = 0; i < text.size(); ++i) {
            const auto u = static_cast<unsigned char>(text[i]);
            if (u >= 0xE3 && u <= 0xED) return true;
            if (u == 0xC2 && i + 1 < text.size() && text[i + 1] == '\xAD') return true;
            if (u == 0xE2 && text.substr(i, 3) == "\xE2\x80\x8B") return true;
        }
    }
    return false;
}

bool partRunFont(const LayoutNode* text, const PlacedTextRun& run, RunFont& out) {
    const LayoutNode* holder = partStyleHolder(text, run.part);
    if (!holder) return false;
    const css::ComputedStyle& part = *holder->partStyle(run.part);
    const css::ComputedStyle& base = holder->computedStyle();
    const css::ComputedStyle& el = text->parent()->computedStyle();
    auto value = [&](std::string_view p) -> const std::string& {
        return partValue(run.part, part, base, el, p);
    };
    out.fontSize = run.fontSize;
    out.family = &value("font-family");
    out.weight = &value("font-weight");
    out.features = css::internFontFeatures(css::fontVariantsOf(value),
                                           value("font-feature-settings"), value("font-kerning"),
                                           value("tab-size"), {},
                                           css::cjkSpacing(value("text-autospace"), value("text-spacing-trim")));
    out.letterSpacing = resolveLength(value("letter-spacing"), 0, run.fontSize);
    out.wordSpacing = resolveLength(value("word-spacing"), 0, run.fontSize);
    return true;
}

bool parseInitialLetter(const std::string& v, float& size, float& sink) {
    char* end = nullptr;
    size = std::strtof(v.c_str(), &end);
    if (end == v.c_str() || size < 1.0f) return false;
    while (*end == ' ') ++end;
    const std::string_view rest(end);
    if (rest.empty() || rest == "drop") sink = std::floor(size);
    else if (rest == "raise") sink = 1.0f;
    else sink = std::max(1.0f, std::floor(std::strtof(end, nullptr)));
    return true;
}

float initialLetterSize(float lines, const std::string& family, const std::string& weight,
                        const LayoutNode* block, float blockFontSize, float blockLineHeight,
                        TextMetrics& metrics) {
    const float ratio = metrics.capHeight(family, 100.0f, weight) / 100.0f;
    if (ratio <= 0) return 0.0f;
    return ((lines - 1.0f) * blockLineHeight +
            metrics.capHeight(styleVal(block, Prop::FontFamily), blockFontSize,
                              styleVal(block, Prop::FontWeight))) / ratio;
}

namespace {

// The text of a block's own lines, in order, up to a block-level child.
bool ownText(const LayoutNode* n, std::vector<const LayoutNode*>& out) {
    for (const LayoutNode* c : n->children()) {
        if (c->isTextNode()) {
            const auto t = c->textContent();
            if (std::any_of(t.begin(), t.end(), [](char ch) {
                    return !std::isspace(static_cast<unsigned char>(ch));
                }))
                out.push_back(c);
            continue;
        }
        const std::string& d = styleVal(c, Prop::Display);
        if (d == "none" || outOfFlow(c)) continue;
        if (d != "inline" || !ownText(c, out)) return false;
    }
    return true;
}

std::string collapsed(std::string_view text) {
    std::string out;
    for (char c : text) {
        if (!std::isspace(static_cast<unsigned char>(c))) out += c;
        else if (!out.empty() && out.back() != ' ') out += ' ';
    }
    return out;
}

// The first letter's bytes at the start of `text`, punctuation included.
size_t firstLetterEnd(std::string_view text) {
    bool have = false;
    size_t p = 0;
    while (p < text.size()) {
        size_t next = p;
        const uint32_t cp = nextCodePoint(text, next);
        if (cp <= ' ') break;
        const bool punct = isPunctuation(cp);
        if (!have) have = !punct;
        else if (!isCombiningMark(cp) && !(punct && !isDashOrOpen(cp))) break;
        p = next;
    }
    return have ? p : 0;
}

float textWidth(const std::string& s, const RunFont& f, const std::string& transform,
                TextMetrics& metrics) {
    FontFeatureScope features(metrics, f.features);
    return measureRunWidth(applyTextTransform(s, transform), *f.family, f.fontSize, *f.weight,
                           metrics, f.letterSpacing, f.wordSpacing);
}

} // namespace

float partIntrinsicExtra(const LayoutNode* block, float width, bool wholeText,
                         TextMetrics& metrics) {
    const LayoutNode* letter = partOwner(block, kFirstLetter);
    const LayoutNode* line = partOwner(block, kFirstLine);
    if (!letter && !line) return 0.0f;
    std::vector<const LayoutNode*> texts;
    ownText(block, texts);
    if (texts.empty()) return 0.0f;

    auto sizeOf = [](const std::string& v) {
        const float s = resolveLength(v, 16.0f, 16.0f);
        return s > 0 ? s : 16.0f;
    };
    auto plainFont = [&](const LayoutNode* text) {
        const LayoutNode* el = text->parent();
        RunFont f;
        f.fontSize = sizeOf(styleVal(el, Prop::FontSize));
        f.family = &styleVal(el, Prop::FontFamily);
        f.weight = &styleVal(el, Prop::FontWeight);
        f.features = fontFeaturesOf(el);
        f.letterSpacing = resolveLength(styleVal(el, Prop::LetterSpacing), 0, f.fontSize);
        f.wordSpacing = resolveLength(styleVal(el, Prop::WordSpacing), 0, f.fontSize);
        return f;
    };
    auto value = [&](int part, const LayoutNode* holder, const LayoutNode* text,
                     std::string_view p) -> const std::string& {
        return partValue(part, *holder->partStyle(part), holder->computedStyle(),
                         text->parent()->computedStyle(), p);
    };
    auto partFont = [&](int part, const LayoutNode* holder, const LayoutNode* text, RunFont& f) {
        PlacedTextRun run;
        run.part = static_cast<uint8_t>(part);
        run.fontSize = sizeOf(value(part, holder, text, "font-size"));
        return partRunFont(text, run, f);
    };

    float extra = 0.0f;
    if (line) {
        for (const LayoutNode* t : texts) {
            RunFont f;
            if (!partFont(kFirstLine, line, t, f)) continue;
            std::string s = collapsed(t->textContent());
            if (!wholeText) s = s.substr(0, s.find(' ', 1));
            const float before = textWidth(s, plainFont(t),
                                           styleVal(t->parent(), Prop::TextTransform), metrics);
            const float after =
                textWidth(s, f, value(kFirstLine, line, t, "text-transform"), metrics);
            if (wholeText) {
                extra += after - before;
            } else {
                if (before > 0) extra = width * (after / before - 1.0f);
                break;
            }
        }
        extra = std::max(extra, 0.0f);
    }
    if (letter) {
        const LayoutNode* t = texts.front();
        std::string s = collapsed(t->textContent());
        if (!s.empty() && s.front() == ' ') s.erase(0, 1);
        s.resize(firstLetterEnd(s));
        RunFont f;
        if (s.empty() || !partFont(kFirstLetter, letter, t, f)) return extra;
        const css::ComputedStyle& style = *letter->partStyle(kFirstLetter);
        const std::string& flt = styleVal(style, "float");
        bool apart = flt == "left" || flt == "right";
        float lines = 0, sink = 0;
        if (!apart && parseInitialLetter(styleVal(style, "initial-letter"), lines, sink)) {
            apart = true;
            const RunFont own = plainFont(t);
            f.fontSize = initialLetterSize(
                lines, *f.family, *f.weight, block, sizeOf(styleVal(block, Prop::FontSize)),
                resolveLineHeight(styleVal(block, Prop::LineHeight),
                                  sizeOf(styleVal(block, Prop::FontSize)), *own.family,
                                  *own.weight, metrics),
                metrics);
        }
        float total = textWidth(s, f, value(kFirstLetter, letter, t, "text-transform"), metrics);
        for (std::string_view p : {"margin-left", "margin-right", "padding-left", "padding-right"}) {
            const std::string& v = styleVal(style, p);
            if (v != "auto" && v.find('%') == std::string::npos)
                total += resolveLength(v, 0, f.fontSize);
        }
        if (styleVal(style, "border-left-style") != "none")
            total += resolveLength(styleVal(style, "border-left-width"), 0, f.fontSize);
        if (styleVal(style, "border-right-style") != "none")
            total += resolveLength(styleVal(style, "border-right-width"), 0, f.fontSize);
        if (apart && !wholeText) {
            extra = std::max(extra, total - width);
        } else {
            extra += total - textWidth(s, plainFont(t),
                                       styleVal(t->parent(), Prop::TextTransform), metrics);
        }
    }
    return std::max(extra, -width);
}

} // namespace htmlayout::layout
