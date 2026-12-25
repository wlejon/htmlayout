#include "layout/justify.h"

#include "layout/text.h"
#include "layout/text_breaks.h"

#include <algorithm>
#include <string_view>
#include <utility>

namespace htmlayout::layout::ifc {

namespace {

bool isText(const IFCItem& it) { return !it.isElement && !it.forceBreak && !it.isFloat && it.edge == 0; }

bool separatesWords(uint32_t cp) { return cp == ' ' || cp == 0xA0; }

bool isRightToLeft(uint32_t cp) {
    return (cp >= 0x590 && cp <= 0x8FF) || (cp >= 0xFB1D && cp <= 0xFDFF) || (cp >= 0xFE70 && cp <= 0xFEFE) ||
           (cp >= 0x10800 && cp <= 0x10FFF) || (cp >= 0x1E800 && cp <= 0x1EFFF);
}

bool hasRightToLeft(std::string_view text) {
    // None of them starts with a byte below 0xD6.
    if (std::none_of(text.begin(), text.end(), [](char c) { return static_cast<unsigned char>(c) >= 0xD6; }))
        return false;
    for (size_t i = 0; i < text.size();)
        if (isRightToLeft(nextCodePoint(text, i))) return true;
    return false;
}

bool gapBetween(uint32_t a, uint32_t b, JustifyMode mode) {
    if (isCombiningMark(b)) return false;
    if (mode == JustifyMode::Characters) return true;
    if (separatesWords(a)) return !separatesWords(b) || a == 0xA0;
    return mode == JustifyMode::Auto && isIdeographic(a) && isIdeographic(b);
}

uint32_t firstOf(const IFCItem& it) {
    size_t i = 0;
    return nextCodePoint(it.text, i);
}

uint32_t lastOf(const IFCItem& it) {
    size_t start = 0;
    return codePointBefore(it.text, it.text.size(), start);
}

} // namespace

JustifyMode justifyMode(const std::string& v) {
    if (v == "none") return JustifyMode::None;
    if (v == "inter-word") return JustifyMode::Words;
    if (v == "inter-character" || v == "distribute") return JustifyMode::Characters;
    return JustifyMode::Auto;
}

JustifyPlan planJustify(const std::vector<IFCItem>& items, size_t start, size_t end, JustifyMode mode) {
    JustifyPlan plan;
    if (mode == JustifyMode::None || end <= start) return plan;
    plan.items.resize(end - start);

    std::vector<size_t> content;
    bool rtl = false;
    for (size_t i = start; i < end; ++i) {
        const IFCItem& it = items[i];
        if (it.edge != 0 || it.isFloat || it.forceBreak || it.dropped || it.taken) continue;
        if (!it.isElement && it.text.empty()) continue;
        content.push_back(i);
        rtl = rtl || (isText(it) && hasRightToLeft(it.text));
    }
    // Reordered letters would take their gaps to the wrong side: text of a
    // right-to-left script is spread between its words.
    if (rtl && mode != JustifyMode::Words) mode = JustifyMode::Words;

    for (size_t n = 0; n < content.size(); ++n) {
        const IFCItem& it = items[content[n]];
        JustifyPlan::Item& at = plan.items[content[n] - start];
        if (!rtl && isText(it) && it.part != 1 && it.ruby == 0) {
            uint32_t prev = 0;
            for (size_t i = 0; i < it.text.size();) {
                const size_t from = i;
                const uint32_t cp = nextCodePoint(it.text, i);
                if (from > 0 && gapBetween(prev, cp, mode)) at.cuts.push_back(static_cast<uint32_t>(from));
                prev = cp;
            }
        }
        if (n + 1 < content.size()) {
            const IFCItem& next = items[content[n + 1]];
            if (it.ruby != 0 && it.ruby == next.ruby) at.after = false;   // a ruby base stays whole
            else if (isSpaceItem(it)) at.after = true;
            else if (isText(it) && isText(next)) at.after = gapBetween(lastOf(it), firstOf(next), mode);
            else if (isText(it) && separatesWords(lastOf(it))) at.after = true;
            else at.after = mode == JustifyMode::Characters;
        }
        plan.gaps += at.cuts.size() + (at.after ? 1 : 0);
    }
    return plan;
}

std::vector<PlacedTextRun> partRun(const PlacedTextRun& whole, const IFCItem& it, const std::vector<uint32_t>& cuts,
                                   float gap, TextMetrics& metrics) {
    std::vector<PlacedTextRun> out;
    if (cuts.empty() || !it.family) {
        out.push_back(whole);
        return out;
    }
    FontFeatureScope features(metrics, it.features);
    const int shown = static_cast<int>(whole.text.size()) - whole.generated, source = whole.srcEnd - whole.srcStart;
    auto sourceAt = [&](size_t byte) {
        const int b = std::min(static_cast<int>(byte), shown);
        if (shown == source || shown <= 0) return whole.srcStart + b;
        return whole.srcStart + static_cast<int>(static_cast<double>(b) / shown * source + 0.5);
    };
    out.reserve(cuts.size() + 1);
    float x = whole.x;
    for (size_t k = 0; k <= cuts.size(); ++k) {
        const size_t from = k == 0 ? 0 : cuts[k - 1], to = k == cuts.size() ? whole.text.size() : cuts[k];
        PlacedTextRun r;
        r.text = whole.text.substr(from, to - from);
        r.srcStart = sourceAt(from);
        r.srcEnd = k == cuts.size() ? whole.srcEnd : sourceAt(to);
        r.x = x;
        r.y = whole.y;
        r.height = whole.height;
        r.width = measureRunWidth(r.text, *it.family, it.fontSize, *it.weight, metrics, it.ls, it.ws);
        r.part = whole.part;
        r.fontSize = whole.fontSize;
        r.generated = k == cuts.size() ? whole.generated : 0;
        x += r.width + gap;
        out.push_back(std::move(r));
    }
    return out;
}

} // namespace htmlayout::layout::ifc
