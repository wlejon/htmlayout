#include "layout/text_case.h"

#include "layout/text_breaks.h"

#include <algorithm>
#include <iterator>
#include <utility>

namespace htmlayout::layout {

namespace {

#include "layout/text_case_data.inc"

template <size_t N>
uint32_t moved(const CaseRun (&runs)[N], uint32_t cp) {
    const auto* it = std::upper_bound(std::begin(runs), std::end(runs), cp,
                                      [](uint32_t v, const CaseRun& r) { return v < r.lo; });
    if (it == std::begin(runs)) return cp;
    --it;
    if (cp > it->hi || (cp - it->lo) % it->step != 0) return cp;
    return static_cast<uint32_t>(static_cast<int64_t>(cp) + it->by);
}

const Several* severalOf(uint32_t cp) {
    if (cp < 0xDF) return nullptr;
    const auto* it = std::lower_bound(std::begin(kSeveral), std::end(kSeveral), cp,
                                      [](const Several& s, uint32_t v) { return s.cp < v; });
    return it != std::end(kSeveral) && it->cp == cp ? it : nullptr;
}

uint32_t titleCase(uint32_t cp) {
    const auto* it = std::lower_bound(std::begin(kTitle), std::end(kTitle), cp,
                                      [](const auto& t, uint32_t v) { return t.cp < v; });
    return it != std::end(kTitle) && it->cp == cp ? it->title : upperCase(cp);
}

bool isCased(uint32_t cp) { return upperCase(cp) != cp || lowerCase(cp) != cp || severalOf(cp); }

// Modern Greek capitals lose their accents. `diaeresis` tells whether the
// letter had a dialytika, `accent` whether it had an accent.
uint32_t greekBase(uint32_t cp, bool& diaeresis, bool& accent) {
    accent = true;
    diaeresis = false;
    switch (cp) {
        case 0x386: case 0x3AC: return 0x391;
        case 0x388: case 0x3AD: return 0x395;
        case 0x389: case 0x3AE: return 0x397;
        case 0x38A: case 0x3AF: return 0x399;
        case 0x38C: case 0x3CC: return 0x39F;
        case 0x38E: case 0x3CD: return 0x3A5;
        case 0x38F: case 0x3CE: return 0x3A9;
        case 0x390: diaeresis = true; return 0x399;
        case 0x3B0: diaeresis = true; return 0x3A5;
        default: break;
    }
    if (cp >= 0x1F00 && cp <= 0x1FFC) {
        const uint32_t block = (cp - 0x1F00) >> 4;
        constexpr uint32_t rows[] = {0x391, 0x395, 0x397, 0x399, 0x39F, 0x3A5, 0x3A9, 0, 0x391, 0x397, 0x3A9};
        if (block < 7 || (block >= 8 && block <= 10)) return rows[block];
        if (block == 7) {
            constexpr uint32_t pairs[] = {0x391, 0x395, 0x397, 0x399, 0x39F, 0x3A5, 0x3A9, 0};
            return pairs[(cp & 0xF) >> 1];
        }
        const uint32_t low = cp & 0xF;
        if (block == 0xB && low <= 0xC) return 0x391;
        if (block == 0xC && low >= 2 && low <= 0xC) return low == 8 || low == 9 ? 0x395 : 0x397;
        if (block == 0xD && low <= 0xB) {
            diaeresis = low == 2 || low == 3 || low == 7;
            return 0x399;
        }
        if (block == 0xE && low != 4 && low != 5 && low <= 0xB) {
            diaeresis = low == 2 || low == 3 || low == 7;
            return 0x3A5;
        }
        if (block == 0xF && low >= 2 && low != 5) return low == 8 || low == 9 ? 0x39F : 0x3A9;
    }
    accent = false;
    return 0;
}

uint32_t fullWidth(uint32_t cp, bool preservedSpaces) {
    if (cp >= 0x21 && cp <= 0x7E) return cp + 0xFEE0;
    switch (cp) {
        case 0x20: return preservedSpaces ? 0x3000 : cp;
        case 0xA2: return 0xFFE0;
        case 0xA3: return 0xFFE1;
        case 0xA5: return 0xFFE5;
        case 0xA6: return 0xFFE4;
        case 0xAC: return 0xFFE2;
        case 0xAF: return 0xFFE3;
        case 0x20A9: return 0xFFE6;
        case 0x2985: return 0xFF5F;
        case 0x2986: return 0xFF60;
        case 0xFFA0: return 0x3164;
        case 0xFFE8: return 0x2502;
        case 0xFFED: return 0x25A0;
        case 0xFFEE: return 0x25CB;
        default: break;
    }
    if (cp >= 0xFF61 && cp <= 0xFF9F) {
        constexpr uint16_t kana[] = {
            0x3002, 0x300C, 0x300D, 0x3001, 0x30FB, 0x30F2, 0x30A1, 0x30A3, 0x30A5, 0x30A7, 0x30A9, 0x30E3, 0x30E5,
            0x30E7, 0x30C3, 0x30FC, 0x30A2, 0x30A4, 0x30A6, 0x30A8, 0x30AA, 0x30AB, 0x30AD, 0x30AF, 0x30B1, 0x30B3,
            0x30B5, 0x30B7, 0x30B9, 0x30BB, 0x30BD, 0x30BF, 0x30C1, 0x30C4, 0x30C6, 0x30C8, 0x30CA, 0x30CB, 0x30CC,
            0x30CD, 0x30CE, 0x30CF, 0x30D2, 0x30D5, 0x30D8, 0x30DB, 0x30DE, 0x30DF, 0x30E0, 0x30E1, 0x30E2, 0x30E4,
            0x30E6, 0x30E8, 0x30E9, 0x30EA, 0x30EB, 0x30EC, 0x30ED, 0x30EF, 0x30F3, 0x3099, 0x309A};
        static_assert(std::size(kana) == 0xFF9F - 0xFF61 + 1);
        return kana[cp - 0xFF61];
    }
    if (cp >= 0xFFA1 && cp <= 0xFFBE) return cp - 0xFFA1 + 0x3131;
    if (cp >= 0xFFC2 && cp <= 0xFFC7) return cp - 0xFFC2 + 0x314F;
    if (cp >= 0xFFCA && cp <= 0xFFCF) return cp - 0xFFCA + 0x3155;
    if (cp >= 0xFFD2 && cp <= 0xFFD7) return cp - 0xFFD2 + 0x315B;
    if (cp >= 0xFFDA && cp <= 0xFFDC) return cp - 0xFFDA + 0x3161;
    if (cp >= 0xFFE9 && cp <= 0xFFEC) return cp - 0xFFE9 + 0x2190;
    return cp;
}

uint32_t fullSizeKana(uint32_t cp) {
    switch (cp) {
        case 0x3041: case 0x3043: case 0x3045: case 0x3047: case 0x3049: case 0x3063: case 0x3083: case 0x3085:
        case 0x3087: case 0x308E: case 0x30A1: case 0x30A3: case 0x30A5: case 0x30A7: case 0x30A9: case 0x30C3:
        case 0x30E3: case 0x30E5: case 0x30E7: case 0x30EE:
            return cp + 1;
        case 0x3095: return 0x304B;
        case 0x3096: return 0x3051;
        case 0x30F5: return 0x30AB;
        case 0x30F6: return 0x30B1;
        case 0xFF6F: return 0xFF82;
        case 0x1B132: return 0x3053;
        case 0x1B150: return 0x3090;
        case 0x1B151: return 0x3091;
        case 0x1B152: return 0x3092;
        case 0x1B155: return 0x30B3;
        case 0x1B164: return 0x30F0;
        case 0x1B165: return 0x30F1;
        case 0x1B166: return 0x30F2;
        case 0x1B167: return 0x30F3;
        default: break;
    }
    if (cp >= 0x31F0 && cp <= 0x31FF) {
        constexpr uint16_t kana[] = {0x30AF, 0x30B7, 0x30B9, 0x30C8, 0x30CC, 0x30CF, 0x30D2, 0x30D5,
                                     0x30D8, 0x30DB, 0x30E0, 0x30E9, 0x30EA, 0x30EB, 0x30EC, 0x30ED};
        return kana[cp - 0x31F0];
    }
    if (cp >= 0xFF67 && cp <= 0xFF6B) return cp + 10;
    if (cp >= 0xFF6C && cp <= 0xFF6E) return cp + 40;
    return cp;
}

enum class Case : uint8_t { None, Upper, Lower, Capital };

class Transformer {
public:
    Transformer(std::string_view text, Case to, bool wide, bool kana, const TransformContext& context)
        : text_(text), to_(to), wide_(wide), kana_(kana), context_(context),
          turkic_(context.lang == "tr" || context.lang == "az"), greek_(context.lang == "el"),
          dutch_(context.lang == "nl"), lithuanian_(context.lang == "lt"), armenian_(context.lang == "hy") {}

    TransformedText run() {
        out_.text.reserve(text_.size());
        bool insideWord = context_.insideWord;
        uint32_t prev = 0;
        for (size_t i = 0; i < text_.size();) {
            at_ = i;
            const uint32_t cp = nextCodePoint(text_, i);
            const uint32_t next = peek(i);
            const size_t before = out_.text.size();
            switch (to_) {
                case Case::None: put(cp); break;
                case Case::Upper: upper(cp, prev, next, i); break;
                case Case::Lower: lower(cp, prev, next, i); break;
                case Case::Capital: {
                    const bool letter = isWordCharacter(cp);
                    if (letter && !insideWord && !isCombiningMark(cp)) capital(cp, next, i);
                    else put(cp);
                    insideWord = letter ? !isIdeographic(cp) : insideWord && joinsWord(cp) && isWordCharacter(next);
                    break;
                }
            }
            if (out_.text.size() - before != i - at_) moved_ = true;
            prev = cp;
        }
        out_.source.push_back(static_cast<uint32_t>(text_.size()));
        if (!moved_) out_.source.clear();
        return std::move(out_);
    }

private:
    uint32_t peek(size_t i) const { return i < text_.size() ? nextCodePoint(text_, i) : 0; }

    void put(uint32_t cp) {
        if (wide_) cp = fullWidth(cp, context_.preservedSpaces);
        if (kana_) cp = fullSizeKana(cp);
        const size_t from = out_.text.size();
        // An ill-formed byte stays as it is.
        if (cp >= 0x80 && cp < 0x100 && static_cast<unsigned char>(text_[at_]) == cp &&
            (at_ + 1 >= text_.size() || (static_cast<unsigned char>(text_[at_ + 1]) & 0xC0) != 0x80 || cp < 0xC0))
            out_.text += static_cast<char>(cp);
        else
            appendUtf8(out_.text, cp);
        out_.source.resize(out_.source.size() + (out_.text.size() - from), static_cast<uint32_t>(at_));
        // Inside an unchanged sequence the bytes keep their own places.
        for (size_t k = from + 1; k < out_.text.size(); ++k)
            out_.source[k] = static_cast<uint32_t>(at_ + std::min(k - from, sequence(at_) - 1));
    }

    size_t sequence(size_t i) const {
        size_t end = i;
        nextCodePoint(text_, end);
        return end - i;
    }

    void put(const uint32_t (&list)[3]) {
        for (const uint32_t cp : list)
            if (cp) put(cp);
    }

    void upper(uint32_t cp, uint32_t prev, uint32_t next, size_t& i) {
        if (cp == 'i' && turkic_) return put(0x130);
        // Lithuanian's dot kept above an accent goes with the small letter.
        if (cp == 0x307 && lithuanian_ && (prev == 'i' || prev == 'j' || prev == 0x12F)) return;
        if (greek_) {
            bool diaeresis = false, accent = false;
            const uint32_t base = greekBase(cp, diaeresis, accent);
            if (accent) {
                // The disjunctive eta alone keeps its accent.
                if (base == 0x397 && (cp == 0x3AE || cp == 0x389) && !isWordCharacter(prev) && !isWordCharacter(next))
                    return put(0x389);
                if (diaeresis) return put(base == 0x399 ? 0x3AA : 0x3AB);
                put(base);
                // An iota or upsilon the accent kept apart gets a dialytika.
                if (base != 0x399 && base != 0x3A5 && (next == 0x3B9 || next == 0x3C5) && cp < 0x1F00) {
                    at_ = i;
                    nextCodePoint(text_, i);
                    put(next == 0x3B9 ? 0x3AA : 0x3AB);
                    moved_ = true;
                }
                return;
            }
            if (cp == 0x301 || cp == 0x300 || cp == 0x342 || cp == 0x313 || cp == 0x314) return;
        }
        if (cp == 0x587 && armenian_) {
            put(0x535);
            return put(0x54E);
        }
        if (const Several* s = severalOf(cp)) return put(s->upper);
        put(upperCase(cp));
    }

    void lower(uint32_t cp, uint32_t prev, uint32_t next, size_t& i) {
        if (turkic_) {
            if (cp == 0x130) return put('i');
            if (cp == 'I') {
                if (next != 0x307) return put(0x131);
                put('i');
                nextCodePoint(text_, i);
                moved_ = true;
                return;
            }
        }
        if (cp == 0x130) {
            put('i');
            return put(0x307);
        }
        if (cp == 0x3A3) return put(isCased(prev) && !isCased(next) ? 0x3C2 : 0x3C3);
        put(lowerCase(cp));
    }

    void capital(uint32_t cp, uint32_t next, size_t& i) {
        if (cp == 'i' && turkic_) return put(0x130);
        if (dutch_ && (cp == 'i' || cp == 'I') && (next == 'j' || next == 'J')) {
            put('I');
            at_ = i;
            nextCodePoint(text_, i);
            put('J');
            at_ = i - 2;
            return;
        }
        if (const Several* s = severalOf(cp)) return put(s->title);
        put(titleCase(cp));
    }

    // Marks that part no word when letters stand on both sides.
    static bool joinsWord(uint32_t cp) {
        return cp == '\'' || cp == 0x2019 || cp == '.' || cp == 0xB7 || cp == 0x2018 || cp == 0x2024 || cp == 0xFE52 ||
               cp == 0xFF07 || cp == 0xFF0E || cp == kSoftHyphen || cp == 0x2060 || cp == 0xFEFF;
    }

    std::string_view text_;
    Case to_;
    bool wide_, kana_;
    const TransformContext& context_;
    bool turkic_, greek_, dutch_, lithuanian_, armenian_;
    TransformedText out_;
    size_t at_ = 0;
    bool moved_ = false;
};

}  // namespace

void appendUtf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

uint32_t upperCase(uint32_t cp) {
    if (cp < 0x80) return cp >= 'a' && cp <= 'z' ? cp - 32 : cp;
    return moved(kUpper, cp);
}

uint32_t lowerCase(uint32_t cp) {
    if (cp < 0x80) return cp >= 'A' && cp <= 'Z' ? cp + 32 : cp;
    return moved(kLower, cp);
}

bool isWordCharacter(uint32_t cp) {
    const auto* it = std::upper_bound(std::begin(kWordRuns), std::end(kWordRuns), cp,
                                      [](uint32_t v, const auto& run) { return v < run.lo; });
    return it != std::begin(kWordRuns) && cp <= std::prev(it)->hi;
}

bool endsInsideWord(std::string_view text) {
    size_t start = 0;
    const uint32_t last = codePointBefore(text, text.size(), start);
    return isWordCharacter(last) && !isIdeographic(last);
}

TransformedText transformText(std::string_view text, std::string_view transform, const TransformContext& context) {
    Case to = Case::None;
    bool wide = false, kana = false;
    for (size_t i = 0; i < transform.size();) {
        const size_t end = std::min(transform.find(' ', i), transform.size());
        const std::string_view word = transform.substr(i, end - i);
        if (word == "uppercase") to = Case::Upper;
        else if (word == "lowercase") to = Case::Lower;
        else if (word == "capitalize") to = Case::Capital;
        else if (word == "full-width") wide = true;
        else if (word == "full-size-kana") kana = true;
        i = end + 1;
    }
    if (to == Case::None && !wide && !kana) return {std::string(text), {}};
    return Transformer(text, to, wide, kana, context).run();
}

}  // namespace htmlayout::layout
