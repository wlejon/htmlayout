#include "layout/text_breaks.h"
#include "layout/box.h"
#include "layout/hyphenate.h"
#include "layout/style_cache.h"
#include <algorithm>
#include <cstdlib>

namespace htmlayout::layout {

namespace {

struct Range { uint32_t lo, hi; };

template <size_t N>
bool inRanges(const Range (&t)[N], uint32_t cp) {
    size_t lo = 0, hi = N;
    while (lo < hi) {
        const size_t mid = (lo + hi) / 2;
        if (cp > t[mid].hi) lo = mid + 1;
        else if (cp < t[mid].lo) hi = mid;
        else return true;
    }
    return false;
}

constexpr Range kPunctuation[] = {
    {0x21, 0x23}, {0x25, 0x2A}, {0x2C, 0x2F}, {0x3A, 0x3B}, {0x3F, 0x40}, {0x5B, 0x5D},
    {0x5F, 0x5F}, {0x7B, 0x7B}, {0x7D, 0x7D}, {0xA1, 0xA1}, {0xA7, 0xA7}, {0xAB, 0xAB},
    {0xB6, 0xB7}, {0xBB, 0xBB}, {0xBF, 0xBF}, {0x37E, 0x37E}, {0x387, 0x387},
    {0x55A, 0x55F}, {0x589, 0x58A}, {0x5BE, 0x5BE}, {0x5C0, 0x5C0}, {0x5C3, 0x5C3},
    {0x5C6, 0x5C6}, {0x5F3, 0x5F4}, {0x609, 0x60A}, {0x60C, 0x60D}, {0x61B, 0x61B},
    {0x61D, 0x61F}, {0x66A, 0x66D}, {0x6D4, 0x6D4}, {0x964, 0x965}, {0xE4F, 0xE4F},
    {0xE5A, 0xE5B}, {0x2010, 0x2027}, {0x2030, 0x2043}, {0x2045, 0x2051}, {0x2053, 0x205E},
    {0x207D, 0x207E}, {0x208D, 0x208E}, {0x2308, 0x230B}, {0x2329, 0x232A},
    {0x2768, 0x2775}, {0x27C5, 0x27C6}, {0x27E6, 0x27EF}, {0x2983, 0x2998},
    {0x29D8, 0x29DB}, {0x29FC, 0x29FD}, {0x2E00, 0x2E2E}, {0x2E30, 0x2E4F},
    {0x2E52, 0x2E5D}, {0x3001, 0x3003}, {0x3008, 0x3011}, {0x3014, 0x301F},
    {0x3030, 0x3030}, {0x303D, 0x303D}, {0x30A0, 0x30A0}, {0x30FB, 0x30FB},
    {0xFE10, 0xFE19}, {0xFE30, 0xFE52}, {0xFE54, 0xFE61}, {0xFE63, 0xFE63},
    {0xFE68, 0xFE68}, {0xFE6A, 0xFE6B}, {0xFF01, 0xFF03}, {0xFF05, 0xFF0A},
    {0xFF0C, 0xFF0F}, {0xFF1A, 0xFF1B}, {0xFF1F, 0xFF20}, {0xFF3B, 0xFF3D},
    {0xFF3F, 0xFF3F}, {0xFF5B, 0xFF5B}, {0xFF5D, 0xFF5D}, {0xFF5F, 0xFF65},
};

constexpr Range kMarks[] = {
    {0x300, 0x36F}, {0x483, 0x489}, {0x591, 0x5BD}, {0x5BF, 0x5BF}, {0x5C1, 0x5C2},
    {0x5C4, 0x5C5}, {0x5C7, 0x5C7}, {0x610, 0x61A}, {0x64B, 0x65F}, {0x670, 0x670},
    {0x6D6, 0x6DC}, {0x6DF, 0x6E4}, {0x6E7, 0x6E8}, {0x6EA, 0x6ED}, {0x900, 0x903},
    {0x93A, 0x93C}, {0x93E, 0x94F}, {0x951, 0x957}, {0x962, 0x963}, {0xE31, 0xE31},
    {0xE34, 0xE3A}, {0xE47, 0xE4E}, {0x1AB0, 0x1AFF}, {0x1DC0, 0x1DFF},
    {0x200C, 0x200D}, {0x20D0, 0x20F0}, {0x302A, 0x302F}, {0x3099, 0x309A},
    {0xFE00, 0xFE0F}, {0xFE20, 0xFE2F}, {0x1F3FB, 0x1F3FF}, {0xE0100, 0xE01EF},
};

constexpr Range kIdeographic[] = {
    {0x1100, 0x11FF}, {0x2E80, 0x2FFF}, {0x3001, 0x303F}, {0x3041, 0x33FF},
    {0x3400, 0x4DBF}, {0x4E00, 0x9FFF}, {0xA000, 0xA4CF}, {0xA960, 0xA97F},
    {0xAC00, 0xD7FF}, {0xF900, 0xFAFF}, {0xFE30, 0xFE4F}, {0xFF01, 0xFF9F},
    {0x20000, 0x3FFFD},
};

// Full-width and CJK brackets that open.
bool cjkOpen(uint32_t cp) {
    switch (cp) {
        case 0x3008: case 0x300A: case 0x300C: case 0x300E: case 0x3010: case 0x3014:
        case 0x3016: case 0x3018: case 0x301A: case 0x301D: case 0xFF08: case 0xFF3B:
        case 0xFF5B: case 0xFF5F: case 0xFF62:
            return true;
        default: return false;
    }
}

// Full-width and CJK marks that close a phrase or a bracket.
bool cjkClose(uint32_t cp) {
    switch (cp) {
        case 0x3001: case 0x3002: case 0x3009: case 0x300B: case 0x300D: case 0x300F:
        case 0x3011: case 0x3015: case 0x3017: case 0x3019: case 0x301B: case 0x301E:
        case 0x301F: case 0xFF09: case 0xFF0C: case 0xFF0E: case 0xFF3D: case 0xFF5D:
        case 0xFF60: case 0xFF61: case 0xFF63: case 0xFF64:
            return true;
        default: return false;
    }
}

// Centred and sentence-ending marks: `loose` alone lets a line start with one.
bool cjkCentred(uint32_t cp) {
    switch (cp) {
        case 0x30FB: case 0xFF1A: case 0xFF1B: case 0xFF65: case 0x203C: case 0x2047:
        case 0x2048: case 0x2049: case 0xFF01: case 0xFF1F:
        case 0x3005: case 0x303B: case 0x309D: case 0x309E: case 0x30FD: case 0x30FE:
            return true;
        default: return false;
    }
}

// Small kana and the prolonged sound mark: only `strict` keeps them off the
// start of a line.
bool smallKana(uint32_t cp) {
    switch (cp) {
        case 0x3041: case 0x3043: case 0x3045: case 0x3047: case 0x3049: case 0x3063:
        case 0x3083: case 0x3085: case 0x3087: case 0x308E: case 0x3095: case 0x3096:
        case 0x30A1: case 0x30A3: case 0x30A5: case 0x30A7: case 0x30A9: case 0x30C3:
        case 0x30E3: case 0x30E5: case 0x30E7: case 0x30EE: case 0x30F5: case 0x30F6:
        case 0x30FC: case 0xFF70:
            return true;
        default: return (cp >= 0x31F0 && cp <= 0x31FF) || (cp >= 0xFF67 && cp <= 0xFF6F);
    }
}

bool isHiragana(uint32_t cp) { return cp >= 0x3041 && cp <= 0x309F; }

bool asciiLetter(uint32_t cp) {
    return (cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z');
}

// No line starts with one of these after a character it closes or continues.
bool neverStarts(uint32_t cp, const BreakRules& r) {
    if (isCombiningMark(cp) || cjkClose(cp)) return true;
    if (cjkCentred(cp)) return r.strictness != BreakRules::Loose;
    if (smallKana(cp)) return r.strictness == BreakRules::Strict;
    if (cp == 0x301C || cp == 0x30A0)
        return r.strictness == BreakRules::Strict || !r.cjkLang;
    switch (cp) {
        case ')': case ']': case '}': case '!': case '?': case ',': case '.': case ':':
        case ';': case '/': case '%': case '"': case '\'': case 0xBB: case 0x2019: case 0x201D:
        case 0x203A: case 0x2010: case 0x2013: case 0x2014: case 0x2025: case 0x2026:
        case 0xFF05: case 0xA0: case 0x202F: case 0x2060: case 0xFEFF: case 0x2011:
        case kSoftHyphen: case kZeroWidthSpace:
            return true;
        default: return false;
    }
}

// No line ends with one of these before a character it opens.
bool neverEnds(uint32_t cp) {
    if (cjkOpen(cp)) return true;
    switch (cp) {
        case '(': case '[': case '{': case '"': case '\'': case 0xAB: case 0x2018: case 0x201C:
        case 0x2039: case '$': case 0xA3: case 0xA5: case 0xFF04: case 0xFFE5: case 0xFFE1:
        case 0xA0: case 0x202F: case 0x2060: case 0xFEFF: case 0x2011: case 0x200D:
            return true;
        default: return false;
    }
}

// The soft hyphens and hyphenation points of the word [a, b).
void wordBreaks(std::string_view text, size_t a, size_t b, const BreakRules& r,
                std::vector<uint32_t>& points, std::vector<TextBreak>& out) {
    if (b - a < r.minWord) return;
    hyphenateEnglish(text.substr(a, b - a), points);
    for (uint32_t p : points)
        if (p >= r.minBefore && (b - a) - p >= r.minAfter)
            out.push_back({static_cast<uint32_t>(a + p), true, false});
}

} // namespace

uint32_t nextCodePoint(std::string_view s, size_t& i) {
    const auto c = static_cast<unsigned char>(s[i++]);
    if (c < 0xC0) return c;
    const int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : 1;
    uint32_t cp = c & (0x3Fu >> extra);
    size_t j = i;
    for (int k = 0; k < extra; ++k, ++j) {
        if (j >= s.size() || (static_cast<unsigned char>(s[j]) & 0xC0) != 0x80) return c;
        cp = (cp << 6) | (static_cast<unsigned char>(s[j]) & 0x3Fu);
    }
    i = j;
    return cp;
}

uint32_t codePointBefore(std::string_view s, size_t end, size_t& start) {
    start = end;
    if (end == 0) return 0;
    do { --start; } while (start > 0 && (static_cast<unsigned char>(s[start]) & 0xC0) == 0x80);
    size_t i = start;
    return nextCodePoint(s, i);
}

bool isPunctuation(uint32_t cp) { return inRanges(kPunctuation, cp); }
bool isCombiningMark(uint32_t cp) { return cp >= 0x300 && inRanges(kMarks, cp); }
bool isIdeographic(uint32_t cp) { return cp >= 0x1100 && inRanges(kIdeographic, cp); }

bool isOpeningPunctuation(uint32_t cp) {
    switch (cp) {
        case '(': case '[': case '{': case 0xAB: case 0x2018: case 0x201A: case 0x201B:
        case 0x201C: case 0x201E: case 0x201F: case 0x2039: case 0x2045: case 0x207D: case 0x208D:
        case 0x2308: case 0x230A: case 0x2329: case 0x27E6: case 0x27E8: case 0x27EA:
            return true;
        default: return cjkOpen(cp);
    }
}

bool isDashOrOpen(uint32_t cp) {
    if (cp == '-' || cp == 0x58A || cp == 0x5BE || (cp >= 0x2010 && cp <= 0x2015) ||
        cp == 0x2E3A || cp == 0x2E3B || cp == 0x301C || cp == 0x3030 || cp == 0x30A0 ||
        cp == 0xFE58 || cp == 0xFE63 || cp == 0xFF0D)
        return true;
    // Quotation marks (Pi) may follow a letter; brackets (Ps) may not.
    switch (cp) {
        case 0xAB: case 0x2018: case 0x201B: case 0x201C: case 0x201F: case 0x2039: return false;
        default: return isOpeningPunctuation(cp);
    }
}

bool isHangingStop(uint32_t cp) {
    switch (cp) {
        case ',': case '.': case 0x60C: case 0x6D4: case 0x3001: case 0x3002: case 0xFF0C:
        case 0xFF0E: case 0xFE50: case 0xFE51: case 0xFE52: case 0xFF61: case 0xFF64:
            return true;
        default: return false;
    }
}

bool isHangingOpen(uint32_t cp) {
    return cp == '"' || cp == '\'' || cp == 0xBB || cp == 0x2019 || cp == 0x201D ||
           cp == 0x203A || isOpeningPunctuation(cp);
}

bool isHangingClose(uint32_t cp) {
    switch (cp) {
        case '"': case '\'': case ')': case ']': case '}': case 0xAB: case 0xBB: case 0x2018:
        case 0x2019: case 0x201B: case 0x201C: case 0x201D: case 0x201F: case 0x2039:
        case 0x203A: case 0x2046: case 0x207E: case 0x208E: case 0x2309: case 0x230B:
        case 0x232A: case 0x27E7: case 0x27E9: case 0x27EB:
            return true;
        case 0x3001: case 0x3002: case 0xFF0C: case 0xFF0E: case 0xFF61: case 0xFF64:
            return false;
        default: return cjkClose(cp);
    }
}

bool breaksBetween(uint32_t a, uint32_t b, const BreakRules& r) {
    if (a == kZeroWidthSpace) return true;
    if (!isIdeographic(a) && !isIdeographic(b)) return false;
    if (neverStarts(b, r) || neverEnds(a)) return false;
    // A line-end mark and an opening bracket still part words that are kept whole.
    if (r.keepAll) return cjkClose(a) || cjkCentred(a) || cjkOpen(b);
    return true;
}

bool mayBreakInside(std::string_view text, const BreakRules& r) {
    if (r.autoHyphens && text.size() >= r.minWord) return true;
    return std::any_of(text.begin(), text.end(), [](char c) {
        const auto u = static_cast<unsigned char>(c);
        return u == 0xC2 || u >= 0xE1;
    });
}

void findTextBreaks(std::string_view text, const BreakRules& r, std::vector<TextBreak>& out) {
    out.clear();
    if (text.empty()) return;
    // Words are divided only in running text, never inside an address or a path.
    const bool hyphenate = r.autoHyphens &&
                           text.find_first_of("/@_\\") == std::string_view::npos;
    std::vector<uint32_t> points;

    size_t wordStart = std::string_view::npos; // the run of ASCII letters being read
    bool wordPlain = true;                     // nothing but letters touched it so far
    uint32_t prev = 0;
    size_t i = 0;
    while (i < text.size()) {
        const size_t at = i;
        const uint32_t cp = nextCodePoint(text, i);
        if (hyphenate) {
            if (asciiLetter(cp)) {
                if (wordStart == std::string_view::npos) {
                    wordStart = at;
                    wordPlain = prev < 0x80
                        ? !(prev >= '0' && prev <= '9') && prev != '\'' && prev != '.' && prev != '&'
                        : isPunctuation(prev) && prev != 0x2019;
                }
            } else if (wordStart != std::string_view::npos) {
                const bool joins = (cp >= '0' && cp <= '9') || cp == '\'' || cp == 0x2019 ||
                                   cp == kSoftHyphen || (cp >= 0xC0 && !isPunctuation(cp)) ||
                                   (cp == '.' && i < text.size() &&
                                    asciiLetter(static_cast<unsigned char>(text[i])));
                if (wordPlain && !joins) wordBreaks(text, wordStart, at, r, points, out);
                wordStart = std::string_view::npos;
            }
        }
        if (prev == kSoftHyphen) {
            if (r.softHyphens) out.push_back({static_cast<uint32_t>(at), true, false});
        } else if (at > 0 && (prev >= 0x80 || cp >= 0x80) && breaksBetween(prev, cp, r)) {
            const bool phraseEnd = !r.phrase || cjkClose(prev) || cjkCentred(prev) || cjkOpen(cp) ||
                                   prev == kZeroWidthSpace ||
                                   (isHiragana(prev) && !isHiragana(cp));
            out.push_back({static_cast<uint32_t>(at), false, !phraseEnd});
        }
        prev = cp;
    }
    if (hyphenate && wordStart != std::string_view::npos && wordPlain)
        wordBreaks(text, wordStart, text.size(), r, points, out);
}

std::string contentLanguage(const LayoutNode* node) {
    for (const LayoutNode* n = node; n; n = n->parent()) {
        if (n->isTextNode()) continue;
        std::string_view lang = n->attribute("lang");
        if (lang.empty()) lang = n->attribute("xml:lang");
        if (lang.empty()) continue;
        std::string out(lang.substr(0, lang.find('-')));
        for (char& c : out)
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        return out;
    }
    return {};
}

BreakRules breakRulesOf(const LayoutNode* text) {
    BreakRules r;
    const std::string& lineBreak = styleVal(text, Prop::LineBreak);
    if (lineBreak == "loose") r.strictness = BreakRules::Loose;
    else if (lineBreak == "strict") r.strictness = BreakRules::Strict;

    const std::string& wordBreak = styleVal(text, Prop::WordBreak);
    r.keepAll = wordBreak == "keep-all";
    const std::string& hyphens = styleVal(text, Prop::Hyphens);
    r.softHyphens = hyphens != "none";

    const bool wantsLang = hyphens == "auto" || wordBreak == "auto-phrase" ||
                           lineBreak == "loose" || lineBreak == "normal";
    if (wantsLang) {
        const std::string lang = contentLanguage(text);
        r.cjkLang = lang == "ja" || lang == "zh";
        r.phrase = wordBreak == "auto-phrase" && lang == "ja";
        r.autoHyphens = hyphens == "auto" && lang == "en";
    }
    if (r.autoHyphens) {
        // "auto | <integer>" up to three times: word, before, after. A missing
        // third value is the second, a missing second is auto.
        const std::string& limits = styleVal(text, Prop::HyphenateLimitChars);
        const int autos[3] = {5, 2, 2};
        int v[3] = {-1, -1, -1};
        size_t p = 0;
        int n = 0;
        while (n < 3 && p < limits.size()) {
            while (p < limits.size() && limits[p] == ' ') ++p;
            size_t e = limits.find(' ', p);
            if (e == std::string::npos) e = limits.size();
            if (e == p) break;
            const std::string tok = limits.substr(p, e - p);
            v[n] = tok == "auto" ? autos[n] : std::clamp(std::atoi(tok.c_str()), 1, 200);
            ++n;
            p = e;
        }
        if (v[0] < 0) v[0] = autos[0];
        if (v[1] < 0) v[1] = autos[1];
        if (v[2] < 0) v[2] = v[1];
        r.minWord = static_cast<uint8_t>(v[0]);
        r.minBefore = static_cast<uint8_t>(v[1]);
        r.minAfter = static_cast<uint8_t>(v[2]);
    }
    return r;
}

float widestPiece(const LayoutNode* text, const std::string& word, const BreakRules& rules,
                  const std::function<float(const std::string&)>& measure) {
    std::vector<TextBreak> breaks;
    if (mayBreakInside(word, rules)) findTextBreaks(word, rules, breaks);
    if (breaks.empty()) return measure(word);
    float hyphen = -1.0f, widest = 0.0f;
    size_t from = 0;
    for (const TextBreak& b : breaks) {
        float w = measure(word.substr(from, b.at - from));
        if (b.hyphen) {
            if (hyphen < 0) hyphen = measure(hyphenString(text));
            w += hyphen;
        }
        widest = std::max(widest, w);
        from = b.at;
    }
    return std::max(widest, measure(word.substr(from)));
}

std::string hyphenString(const LayoutNode* text) {
    const std::string& v = styleVal(text, Prop::HyphenateCharacter);
    if (v.empty() || v == "auto") return "-";
    if (v.size() >= 2 && (v.front() == '"' || v.front() == '\'') && v.back() == v.front())
        return v.substr(1, v.size() - 2);
    return v;
}

} // namespace htmlayout::layout
