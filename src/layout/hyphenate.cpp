#include "layout/hyphenate.h"
#include <algorithm>
#include <array>
#include <string>
#include <unordered_map>

namespace htmlayout::layout {

namespace {

// Words the rules below divide badly, or should not divide at all.
constexpr std::string_view kExceptions[] = {
    "al-though", "al-ways", "al-most", "al-ready", "al-so", "an-oth-er", "any-one",
    "any-thing", "any-where", "ap-ple", "area", "as-so-ciate", "a-gain", "aisle",
    "beau-ti-ful", "be-cause", "be-ing", "beige", "bi-ol-ogy", "bod-y", "busi-ness",
    "ca-pac-ity", "cer-e-mony", "choco-late", "city", "cit-ies", "cli-ent", "col-our",
    "com-ing", "com-pa-ny", "cou-ple", "cre-ate", "cre-at-ed", "cre-ates", "cre-at-ing",
    "cre-ation", "cre-ative", "cre-ator", "cre-ature", "de-sign", "de-vel-op",
    "de-vel-op-er", "de-vel-op-ment", "dif-fer-ent", "dif-fi-cult", "di-rec-tion",
    "dis-ease", "docu-ment", "does-n't", "do-ing", "dou-ble", "eas-ily", "eco-nom-ic",
    "econ-omy", "edu-ca-tion", "eight", "else-where", "en-gine", "en-gi-neer", "enough",
    "equal", "even", "eve-ning", "ev-ery", "ev-ery-one", "ev-ery-thing", "ev-ery-where",
    "ex-am-ple", "ex-er-cise", "ex-pe-ri-ence", "fa-ther", "fam-ily", "fea-ture",
    "fin-ger", "first", "for-eign", "for-ever", "for-ward", "friend", "gen-er-al",
    "geo-graphy", "go-ing", "gov-ern-ment", "guard-ian", "hap-pen", "heav-en", "heavy",
    "his-to-ry", "hon-est", "house-hold", "how-ev-er", "hy-phen", "hy-phen-ate",
    "hy-phen-ation", "idea", "im-age", "im-por-tant", "in-di-vid-ual", "in-ter-est",
    "in-ter-est-ing", "in-to", "is-land", "is-sue", "its-elf", "jour-ney", "knowl-edge",
    "lan-guage", "lat-er", "li-on", "lis-ten", "lit-er-a-ture", "lit-tle", "ma-chine",
    "man-age", "man-age-ment", "man-ag-er", "many", "mea-sure", "mech-a-nism", "med-i-cine",
    "mem-ber", "mem-o-ry", "min-ute", "mod-el", "mod-ern", "mon-ey", "moth-er", "moun-tain",
    "mu-se-um", "mu-sic", "nat-u-ral", "na-ture", "neigh-bor", "neigh-bour", "nev-er",
    "neu-ron", "no-ble", "noth-ing", "ob-ject", "of-ten", "on-ion", "only", "open",
    "opin-ion", "or-ange", "or-gan", "or-gan-ize", "oth-er", "oth-er-wise", "our-selves",
    "pat-tern", "peo-ple", "per-haps", "per-son", "phi-los-o-phy", "phys-i-cal", "pi-an-o",
    "pic-ture", "pi-o-neer", "plan-et", "po-em", "po-et", "po-et-ry", "pol-i-tics",
    "pos-si-ble", "pow-er", "pow-er-ful", "pres-ent", "prob-a-bly", "prob-lem", "proc-ess",
    "prod-uct", "pro-duce", "pro-gram", "proj-ect", "prop-er", "pub-lic", "qui-et",
    "read-y", "re-al", "re-al-ity", "re-al-ize", "re-al-ly", "rea-son", "reci-pe",
    "rec-og-nize", "rec-ord", "ref-er-ence", "ri-ot", "riv-er", "ruin", "sci-ence",
    "sci-en-tif-ic", "sci-en-tist", "sec-ond", "sep-a-rate", "sev-en", "sev-er-al",
    "shoul-der", "sin-gle", "so-ci-ety", "some-how", "some-one", "some-thing", "some-times",
    "some-where", "spe-cial", "spe-cies", "spec-i-men", "stan-dard", "stu-dent", "study",
    "sud-den", "suf-fi-cient", "sys-tem", "sys-tem-at-ic", "ta-ble", "tech-nol-ogy",
    "tem-per-a-ture", "ther-a-pist", "there-fore", "thor-ough", "thou-sand", "though",
    "through", "through-out", "to-day", "to-geth-er", "to-mor-row", "to-ward", "to-wards",
    "trou-ble", "typ-i-cal", "un-der", "un-der-stand", "uni-form", "un-ion", "unique",
    "unit", "uni-ver-sal", "uni-verse", "uni-ver-si-ty", "un-til", "us-ing", "usu-al",
    "usu-al-ly", "val-ue", "var-i-ous", "vi-o-lence", "vi-o-lent", "vi-o-lin", "vis-it",
    "wa-ter", "weath-er", "wheth-er", "with-in", "with-out", "wom-an", "wom-en", "won-der",
    "writ-ing", "writ-ten", "young", "your-self",
};

const std::unordered_map<std::string, std::vector<uint32_t>>& exceptions() {
    static const auto map = [] {
        std::unordered_map<std::string, std::vector<uint32_t>> m;
        for (std::string_view e : kExceptions) {
            std::string word;
            std::vector<uint32_t> at;
            for (char c : e) {
                if (c == '-') at.push_back(static_cast<uint32_t>(word.size()));
                else if (c != '\'') word += c;
            }
            m.emplace(std::move(word), std::move(at));
        }
        return m;
    }();
    return map;
}

bool starts(std::string_view s, std::string_view p) {
    return s.size() >= p.size() && s.substr(0, p.size()) == p;
}
bool ends(std::string_view s, std::string_view p) {
    return s.size() >= p.size() && s.substr(s.size() - p.size()) == p;
}

bool plainVowel(char c) {
    return c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u';
}

// Whether the letter at i sounds as a vowel: y does except where it leads into
// one (yes, beyond), and the u of "qu" does not.
bool vowelAt(std::string_view w, size_t i) {
    const char c = w[i];
    if (c == 'y') return i > 0 && !(i + 1 < w.size() && plainVowel(w[i + 1]));
    if (c == 'u' && i > 0 && w[i - 1] == 'q') return false;
    return plainVowel(c);
}

bool hasVowel(std::string_view w) {
    for (size_t i = 0; i < w.size(); ++i)
        if (vowelAt(w, i)) return true;
    return false;
}

// Two letters that spell one sound and are never parted.
bool digraph(char a, char b) {
    switch (b) {
        case 'h': return a == 'c' || a == 's' || a == 't' || a == 'p' || a == 'g' || a == 'w' || a == 'r';
        case 'k': return a == 'c';
        case 'u': return a == 'q';
        default: return false;
    }
}

// Whether the consonants can begin an English syllable. A pair led by s is
// parted instead (mas-ter, pros-per), so only s with two more letters counts.
bool canBegin(std::string_view c) {
    if (c.size() == 1) return c[0] != 'x';
    if (c.size() == 2) {
        if (c[0] == 'q') return true;
        if (digraph(c[0], c[1])) return c != "ck" && c != "gh";
        if (c[1] == 'r') return std::string_view("bcdfgpt").find(c[0]) != std::string_view::npos;
        if (c[1] == 'l') return std::string_view("bcfgp").find(c[0]) != std::string_view::npos;
        return false;
    }
    if (c.size() == 3)
        return c == "str" || c == "spr" || c == "spl" || c == "scr" || c == "squ" ||
               c == "thr" || c == "shr" || c == "chr" || c == "phr" || c == "sch";
    return false;
}

constexpr std::string_view kPrefixes[] = {
    "counter", "electro", "inter", "micro", "multi", "photo", "super", "trans", "under",
    "anti", "auto", "fore", "hyper", "over", "post", "semi", "tele", "com", "con", "dis",
    "mis", "non", "out", "per", "pre", "pro", "sub", "de", "en", "ex", "im", "in", "re", "un",
};

// Suffixes that begin a syllable of their own whatever comes before them.
constexpr std::string_view kSuffixes[] = {
    "ability", "ibility", "fulness", "lessness", "ational", "tional", "sional", "tionary",
    "ology", "graphy", "ments", "ment", "ness", "less", "ship", "ward", "wise", "hood",
    "some", "able", "ible", "tion", "sion", "cian", "cial", "tial", "cious", "tious",
    "geous", "gious", "ture", "sure", "ful", "ling", "ing", "ist", "ism", "ize", "ise",
    "ly", "ty",
};

struct Divider {
    std::string_view w;
    std::array<bool, 64> at{};   // at[i]: a division before letter i
    std::array<bool, 64> shut{}; // shut[i]: never here

    size_t size() const { return w.size(); }

    void open(size_t i) {
        if (i > 0 && i < size()) at[i] = true;
    }

    // The divisions between the vowels of [from, to).
    void syllables(size_t from, size_t to) {
        const std::string_view part = w.substr(from, to - from);
        // The end of the previous vowel group, or npos before the first.
        size_t prevEnd = std::string_view::npos;
        size_t i = 0;
        while (i < part.size()) {
            if (!vowelAt(part, i)) { ++i; continue; }
            size_t end = i + 1;
            while (end < part.size() && vowelAt(part, end)) ++end;
            if (silent(part, i, end, to == size())) { i = end; continue; }
            if (prevEnd != std::string_view::npos && i > prevEnd)
                open(from + between(part, prevEnd, i));
            prevEnd = end;
            i = end;
        }
    }

    // A final e, or the e of a final -es or -ed, that is not sounded.
    static bool silent(std::string_view p, size_t i, size_t end, bool atWordEnd) {
        if (p[i] != 'e' || end != i + 1 || i == 0) return false;
        const char before = p[i - 1];
        const bool syllabicL = before == 'l' && i >= 2 && !vowelAt(p, i - 2) && p[i - 2] != 'l';
        if (end == p.size()) return !syllabicL;
        if (!atWordEnd || end + 1 != p.size()) return false;
        if (p[end] == 's')
            return !syllabicL && std::string_view("sxzcgh").find(before) == std::string_view::npos;
        if (p[end] == 'd') return before != 't' && before != 'd' && !syllabicL;
        return false;
    }

    // The place to part the consonants [a, b) that lie between two vowels.
    static size_t between(std::string_view p, size_t a, size_t b) {
        const size_t n = b - a;
        const std::string_view c = p.substr(a, n);
        if (n == 1) return c[0] == 'x' ? b : a;
        if (n == 2) {
            if (c == "ck" || c == "gh") return b;
            return canBegin(c) ? a : a + 1;
        }
        // Three and more: the longest group that can begin the next syllable,
        // leaving something to close the one before.
        for (size_t k = 1; k < n; ++k) {
            const std::string_view head = c.substr(0, k), tail = c.substr(k);
            if (!canBegin(tail)) continue;
            if (digraph(head.back(), tail.front())) continue;
            return a + k;
        }
        return b;
    }

    void run() {
        const size_t n = size();
        size_t from = 0, to = n;

        for (std::string_view p : kPrefixes) {
            if (!starts(w, p)) continue;
            const std::string_view rest = w.substr(p.size());
            if (rest.size() < 4 || !hasVowel(rest)) continue;
            // A short prefix before a vowel or a doubled letter is more often
            // part of the root (ready, coming, innate, connect).
            if (p.size() <= 3 && (vowelAt(w, p.size()) || rest[0] == p.back())) continue;
            if (p.size() == 2 && vowelAt(w, 1) && rest.size() > 1 && !vowelAt(rest, 1) &&
                !canBegin(rest.substr(0, 2)))
                continue;
            // The prefix's last consonant and the root's first spell one sound.
            if (digraph(p.back(), rest[0])) continue;
            from = p.size();
            open(from);
            if (p.size() > 4) syllables(0, from);
            for (size_t i = 1; p.size() <= 4 && i < from; ++i) shut[i] = true;
            break;
        }

        for (std::string_view s : kSuffixes) {
            if (!ends(w, s)) continue;
            const size_t at0 = n - s.size();
            if (at0 < from + 2 || !hasVowel(w.substr(from, at0 - from))) continue;
            size_t cut = at0;
            if (vowelAt(w, at0)) {
                // A doubled consonant before the suffix is parted (run-ning),
                // unless it is the root's own (tell-ing, pass-ing).
                const char a = w[at0 - 1], b = w[at0 - 2];
                if (a == b && !plainVowel(a) && a != 'l' && a != 's' && a != 'z' && a != 'f')
                    cut = at0 - 1;
                // "-tle", "-ble" words with -ing take their consonant along.
                else if (a == 'l' && !vowelAt(w, at0 - 2) && b != 'l' && at0 >= from + 4)
                    cut = at0 - 2;
            } else if (s == "ty" || s == "ly" || s == "ling") {
                // Not a suffix after its own first letter's twin (pretty, belly)
                // or where it would part a digraph.
                if (w[at0 - 1] == s[0]) { to = n; continue; }
                if (!vowelAt(w, at0 - 1) && s == "ty" && w[at0 - 1] != 'l' && w[at0 - 1] != 'r' &&
                    w[at0 - 1] != 'n' && w[at0 - 1] != 'e')
                    continue;
            }
            if (cut <= from + 1) continue;
            to = cut;
            open(cut);
            if (s.size() > 4) syllables(cut, n);
            for (size_t i = cut + 1; s.size() <= 4 && i < n; ++i) shut[i] = true;
            break;
        }

        syllables(from, to);
        for (size_t i = 1; i < n; ++i) {
            if (shut[i]) at[i] = false;
            if (at[i] && digraph(w[i - 1], w[i])) at[i] = false;
        }
        // Every piece needs a vowel to be a syllable.
        size_t start = 0;
        for (size_t i = 1; i < n; ++i) {
            if (!at[i]) continue;
            if (!hasVowel(w.substr(start, i - start)) || !hasVowel(w.substr(i))) at[i] = false;
            else start = i;
        }
    }
};

} // namespace

void hyphenateEnglish(std::string_view word, std::vector<uint32_t>& points) {
    points.clear();
    if (word.size() < 4 || word.size() > 63) return;
    std::string w(word);
    for (char& c : w) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        if (c < 'a' || c > 'z') return;
    }

    const auto& known = exceptions();
    auto it = known.find(w);
    if (it == known.end() && w.back() == 's' && !ends(w, "ss"))
        it = known.find(w.substr(0, w.size() - 1));
    if (it != known.end()) {
        points = it->second;
        return;
    }

    Divider d;
    d.w = w;
    d.run();
    for (size_t i = 1; i < w.size(); ++i)
        if (d.at[i]) points.push_back(static_cast<uint32_t>(i));
}

} // namespace htmlayout::layout
