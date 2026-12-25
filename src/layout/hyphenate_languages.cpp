// Hyphenation of the languages whose spelling tells the syllables: the
// consonants between two vowels are shared out by which of them may begin a
// syllable. English has rules of its own (hyphenate.cpp).
#include "layout/hyphenate.h"
#include "layout/text_breaks.h"
#include "layout/text_case.h"

#include <algorithm>
#include <string>
#include <vector>

namespace htmlayout::layout {

namespace {

struct Language {
    std::string_view codes;     // the first subtags it answers to
    std::string_view vowels;
    std::string_view together;  // consonants written as several letters and never parted
    std::string_view onsets;    // groups that begin a syllable, besides any one consonant
    std::string_view backward;  // letters that stay with the syllable before them
    uint8_t minBefore = 2, minAfter = 2;
};

constexpr std::string_view kLiquids =
    "bl br cl cr dr fl fr gl gr kl kr pl pr tr vr phl phr thr chr chl";
constexpr std::string_view kCyrillicVowels = "аеёиоуыэюяіїєўѣ";
constexpr std::string_view kCyrillicOnsets = "бл бр вл вр гл гр дл др кл кр пл пр тр фл фр хл хр ст ск ств стр";

constexpr Language kLanguages[] = {
    {"es gl ast", "aeiouáéíóúüàï", "ch ll rr qu gu", "bl br cl cr dr fl fr gl gr kl kr pl pr tr", ""},
    {"pt", "aeiouáéíóúâêôãõàüò", "ch lh nh qu gu", "bl br cl cr dr fl fr gl gr pl pr tr vr", ""},
    {"ca", "aeiouàèéíïòóúü", "ny qu gu ix", "bl br cl cr dr fl fr gl gr pl pr tr", "", 2, 3},
    {"it", "aeiouàèéìíîòóùú", "ch gh gn gl sc qu",
     "bl br cl cr dr fl fr gr pl pr tr vr chr chl ghr ghl sb sc sch sd sf sg sl sm sn sp sq squ sr st sv sbr scr sdr "
     "sfr sgr spr str spl scl sgh sghi",
     ""},
    {"la", "aeiouyæœāēīōūăĕĭŏŭ", "ch ph th rh qu", kLiquids, ""},
    {"fr oc", "aeiouyàâäéèêëîïôöùûüÿæœ", "ch ph th gn qu gu", kLiquids, "", 2, 3},
    {"ro", "aeiouăâî", "ch gh", kLiquids, ""},
    {"de lb", "aeiouyäöü", "sch ch ck ph th sh qu tz", "", "", 2, 2},
    {"nl af", "aeiouyéèëêïíóöôüáäú", "ch sch ph th qu", "bl br dr fl fr gl gr kl kr pl pr tr vr", "", 2, 2},
    {"sv", "aeiouyåäöé", "ck", "", ""},
    {"da nb nn no", "aeiouyæøåéôòó", "ck sj kj skj", "", ""},
    {"is fo", "aeiouyáéíóúýæöø", "", "", ""},
    {"fi et", "aeiouyäöõüå", "", "", ""},
    {"hu", "aeiouáéíóöőúüű", "cs dz dzs gy ly ny sz ty zs", "", ""},
    {"pl", "aeiouyąęó", "ch cz dz dź dż rz sz", "bl br bł cl cr dl dr dł fl fr gl gr gł kl kr kł pl pr pł tr wr wł zł sł",
     ""},
    {"cs sk", "aeiouyáéíóúýěůäô", "ch", "bl br dl dr fl fr hl hr kl kr pl pr tr vl vr tř př kř dř st sk stř str", ""},
    {"hr bs sl sr", "aeiou", "lj nj dž", "bl br dr fl fr gl gr kl kr pl pr tr hl hr st sk str", ""},
    {"lt lv", "aeiouyąęėįųūāēīō", "ch dz dž", "", ""},
    {"tr az tk", "aeıioöuüâîûə", "", "", "ğ"},
    {"id ms jv su", "aeiou", "ng ny sy kh", "", ""},
    {"eo", "aeiou", "", kLiquids, "ŭ"},
    {"ru be uk bg mk", kCyrillicVowels, "дж дз", kCyrillicOnsets, "йьъ'’"},
    {"el", "αεηιουωάέήίόύώϊϋΐΰ", "μπ ντ γκ τσ τζ", "βλ βρ γλ γρ δρ θλ θρ κλ κρ πλ πρ τρ φλ φρ χλ χρ στ σκ σπ στρ σκλ σπρ",
     ""},
};

bool hasWord(std::string_view list, std::string_view word) {
    for (size_t i = 0; i < list.size();) {
        const size_t end = std::min(list.find(' ', i), list.size());
        if (list.substr(i, end - i) == word) return true;
        i = end + 1;
    }
    return false;
}

const Language* languageOf(std::string_view code) {
    for (const Language& l : kLanguages)
        if (hasWord(l.codes, code)) return &l;
    return nullptr;
}

struct Letter {
    uint32_t at;       // its first byte in the word
    std::string text;  // in lower case
    bool vowel;
};

}  // namespace

bool canHyphenate(std::string_view lang) { return lang == "en" || languageOf(lang) != nullptr; }

void hyphenateWord(std::string_view word, std::string_view lang, std::vector<uint32_t>& points) {
    if (lang == "en") return hyphenateEnglish(word, points);
    points.clear();
    const Language* const l = languageOf(lang);
    if (!l || word.size() > 200) return;

    std::vector<Letter> letters;
    for (size_t i = 0; i < word.size();) {
        const size_t at = i;
        uint32_t cp = nextCodePoint(word, i);
        if (isCombiningMark(cp)) return;  // letters and accents written apart
        cp = cp == 'I' && (lang == "tr" || lang == "az") ? 0x131 : lowerCase(cp);
        Letter letter{static_cast<uint32_t>(at), {}, false};
        appendUtf8(letter.text, cp);
        letter.vowel = l->vowels.find(letter.text) != std::string_view::npos;
        letters.push_back(std::move(letter));
    }
    const size_t n = letters.size();
    if (n < static_cast<size_t>(l->minBefore) + l->minAfter) return;
    const auto joined = [&](size_t a, size_t b) {
        std::string s;
        for (size_t k = a; k < b; ++k) s += letters[k].text;
        return s;
    };
    // y before a vowel is a consonant, the u of qu and gu is no vowel, and the
    // i of a Dutch ij takes the j with it.
    for (size_t i = 0; i < n; ++i) {
        const std::string& t = letters[i].text;
        const bool vowelNext = i + 1 < n && letters[i + 1].vowel;
        if (t == "y" && vowelNext && lang != "fi" && lang != "et") letters[i].vowel = false;
        if (t == "u" && vowelNext && i > 0 && hasWord(l->together, letters[i - 1].text + "u")) letters[i].vowel = false;
        if (t == "y" && (lang == "es" || lang == "gl") && i + 1 == n && i > 0) letters[i].vowel = true;
        if (t == "j" && i > 0 && letters[i - 1].text == "i" && (lang == "nl" || lang == "af")) letters[i].vowel = true;
    }

    size_t vowel = 0;
    while (vowel < n && !letters[vowel].vowel) ++vowel;
    while (vowel < n) {
        size_t from = vowel;
        while (from < n && letters[from].vowel) ++from;
        size_t next = from;
        while (next < n && !letters[next].vowel) ++next;
        if (next >= n) break;
        vowel = next;
        size_t first = from;
        for (size_t k = from; k < next; ++k)
            if (l->backward.find(letters[k].text) != std::string_view::npos) first = k + 1;
        if (first >= next) continue;
        // The longest group at the end of the consonants that begins a syllable.
        size_t cut = next - 1;
        for (size_t k = first; k + 1 < next; ++k) {
            const std::string group = joined(k, next);
            if (hasWord(l->onsets, group) || hasWord(l->together, group)) {
                cut = k;
                break;
            }
        }
        // Consonants written together stay whole.
        bool parts = false;
        for (size_t k = cut > first + 1 ? cut - 2 : first; k < cut && !parts; ++k)
            for (size_t e = cut + 1; e <= std::min(next, cut + 2) && !parts; ++e)
                parts = hasWord(l->together, joined(k, e));
        // Hungarian writes a long sz as ssz, which parts only by respelling it.
        if (lang == "hu" && cut > first && cut + 1 < next && letters[cut - 1].text == letters[cut].text &&
            hasWord(l->together, joined(cut, cut + 2)))
            continue;
        if (parts) continue;
        if (cut >= l->minBefore && n - cut >= l->minAfter) points.push_back(letters[cut].at);
    }
}

}  // namespace htmlayout::layout
