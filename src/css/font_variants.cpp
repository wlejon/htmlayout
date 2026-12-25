#include "css/font_variants.h"

#include "css/font_design.h"
#include "css/font_rules.h"

#include <cstddef>
#include <cstdio>

namespace htmlayout::css {

namespace {

enum Longhand { Ligatures, Caps, EastAsian, Position, Alternates, Numeric, kLonghands };

constexpr const char* kNames[kLonghands] = {"font-variant-ligatures",  "font-variant-caps",
                                            "font-variant-east-asian", "font-variant-position",
                                            "font-variant-alternates", "font-variant-numeric"};

struct Word {
    std::string_view text;
    Longhand of;
    int group;                  // a value has at most one word of each
    std::string_view features;  // "tag=1", several with a space between
};

constexpr Word kWords[] = {
    {"common-ligatures", Ligatures, 0, "liga=1 clig=1"},
    {"no-common-ligatures", Ligatures, 0, "liga=0 clig=0"},
    {"discretionary-ligatures", Ligatures, 1, "dlig=1"},
    {"no-discretionary-ligatures", Ligatures, 1, "dlig=0"},
    {"historical-ligatures", Ligatures, 2, "hlig=1"},
    {"no-historical-ligatures", Ligatures, 2, "hlig=0"},
    {"contextual", Ligatures, 3, "calt=1"},
    {"no-contextual", Ligatures, 3, "calt=0"},
    {"small-caps", Caps, 0, "smcp=1"},
    {"all-small-caps", Caps, 0, "c2sc=1 smcp=1"},
    {"petite-caps", Caps, 0, "pcap=1"},
    {"all-petite-caps", Caps, 0, "c2pc=1 pcap=1"},
    {"unicase", Caps, 0, "unic=1"},
    {"titling-caps", Caps, 0, "titl=1"},
    {"jis78", EastAsian, 0, "jp78=1"},
    {"jis83", EastAsian, 0, "jp83=1"},
    {"jis90", EastAsian, 0, "jp90=1"},
    {"jis04", EastAsian, 0, "jp04=1"},
    {"simplified", EastAsian, 0, "smpl=1"},
    {"traditional", EastAsian, 0, "trad=1"},
    {"full-width", EastAsian, 1, "fwid=1"},
    {"proportional-width", EastAsian, 1, "pwid=1"},
    {"ruby", EastAsian, 2, "ruby=1"},
    {"sub", Position, 0, "subs=1"},
    {"super", Position, 0, "sups=1"},
    {"historical-forms", Alternates, 0, "hist=1"},
    // Their features are css/font_features.cpp's; here for the shorthand.
    {"lining-nums", Numeric, 0, {}},
    {"oldstyle-nums", Numeric, 0, {}},
    {"proportional-nums", Numeric, 1, {}},
    {"tabular-nums", Numeric, 1, {}},
    {"diagonal-fractions", Numeric, 2, {}},
    {"stacked-fractions", Numeric, 2, {}},
    {"ordinal", Numeric, 3, {}},
    {"slashed-zero", Numeric, 4, {}},
};

// stylistic(a), styleset(a, b), ...: a group for each.
constexpr std::string_view kFunctions[] = {"stylistic(", "styleset(", "character-variant(",
                                           "swash(",     "ornaments(", "annotation("};

bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return out;
}

// The words of a value; a function is one with all that is in its parentheses.
std::vector<std::string> wordsOf(std::string_view value) {
    std::vector<std::string> out;
    std::string word;
    int depth = 0;
    for (char c : value) {
        if (isSpace(c) && depth == 0) {
            if (!word.empty()) out.push_back(std::move(word));
            word.clear();
            continue;
        }
        if (c == '(') ++depth;
        else if (c == ')') --depth;
        word += c;
    }
    if (!word.empty()) out.push_back(std::move(word));
    for (std::string& w : out)
        if (w.find('(') == std::string::npos) w = lower(w);
    return out;
}

// The longhand a word is one of and its group there, among those already seen.
class Reader {
public:
    // Null, with `ok` false, for a word of none or one of a group there was.
    const Word* read(const std::string& word, Longhand& of, bool& ok) {
        ok = true;
        for (const Word& w : kWords) {
            if (w.text != word) continue;
            of = w.of;
            ok = take(w.of, w.group);
            return &w;
        }
        if (word.ends_with(')')) {
            int group = 1;
            for (const std::string_view f : kFunctions) {
                if (lower(word).starts_with(f) && word.size() > f.size() + 1) {
                    of = Alternates;
                    ok = take(Alternates, group);
                    return nullptr;
                }
                ++group;
            }
        }
        ok = false;
        return nullptr;
    }

private:
    bool take(Longhand of, int group) {
        bool& had = seen_[of][group];
        const bool first = !had;
        had = true;
        return first;
    }
    bool seen_[kLonghands][8] = {};
};

bool initialValue(std::string_view v) { return v.empty() || v == "normal"; }

// The words of a longhand's value; false for one that is not valid.
bool readLonghand(Longhand longhand, std::string_view value, std::vector<const Word*>& out) {
    const std::vector<std::string> words = wordsOf(value);
    if (words.empty()) return false;
    if (words.size() == 1 && (words[0] == "normal" || (longhand == Ligatures && words[0] == "none"))) return true;
    Reader reader;
    for (const std::string& word : words) {
        Longhand of = kLonghands;
        bool ok = false;
        const Word* w = reader.read(word, of, ok);
        if (!ok || of != longhand) return false;
        if (w) out.push_back(w);
    }
    return true;
}

void addFeatures(std::string_view list, std::map<std::string, uint32_t>& features) {
    for (; list.size() >= 6; list.remove_prefix(list.size() > 7 ? 7 : list.size()))
        features[std::string(list.substr(0, 4))] = static_cast<uint32_t>(list[5] - '0');
}

}  // namespace

bool FontVariants::initial() const {
    if (slanted()) return false;
    for (const std::string_view v : {numeric, ligatures, caps, eastAsian, position, alternates})
        if (!initialValue(v)) return false;
    for (const std::string_view v : {synthesisWeight, synthesisStyle, synthesisSmallCaps})
        if (!v.empty() && v != "auto") return false;
    return (stretch.empty() || stretch == "normal" || stretch == "100%") && opticalSizing != "none" && initialValue(variations) &&
           initialValue(palette) && (sizeAdjust.empty() || sizeAdjust == "none");
}

std::string FontVariants::key() const {
    std::string out(numeric);
    for (const std::string_view v : {ligatures, caps, eastAsian, position, alternates}) {
        out += '\x1e';
        if (!initialValue(v)) out += v;
    }
    for (const std::string_view v : {synthesisWeight, synthesisStyle, synthesisSmallCaps}) out += v == "none" ? '1' : '0';
    out += opticalSizing == "none" ? '1' : '0';
    out += slanted() ? '1' : '0';
    out += stretch;
    out += '\x1e';
    if (!initialValue(variations)) out += variations;
    out += '\x1e';
    if (!initialValue(palette)) out += palette;
    out += '\x1e';
    if (sizeAdjust != "none") out += sizeAdjust;
    return out;
}

void addVariantFeatures(const FontVariants& variants, std::map<std::string, uint32_t>& features) {
    const std::pair<Longhand, std::string_view> values[] = {{Ligatures, variants.ligatures},
                                                            {Caps, variants.caps},
                                                            {EastAsian, variants.eastAsian},
                                                            {Position, variants.position},
                                                            {Alternates, variants.alternates}};
    for (const auto& [longhand, value] : values) {
        if (initialValue(value)) continue;
        if (longhand == Ligatures && lower(value) == "none") {
            addFeatures("liga=0 clig=0 dlig=0 hlig=0 calt=0", features);
            continue;
        }
        std::vector<const Word*> words;
        if (!readLonghand(longhand, value, words)) continue;
        for (const Word* w : words) addFeatures(w->features, features);
    }
}

std::string variantEntries(const FontVariants& variants) {
    std::string out;
    const auto add = [&out](const std::string& entry) { out += (out.empty() ? "" : ",") + entry; };
    if (variants.slanted()) add("ita=1");
    if (variants.synthesisSmallCaps != "none") {
        const std::string caps = lower(variants.caps);
        if (caps == "small-caps" || caps == "petite-caps") add("cap=1");
        else if (caps == "all-small-caps" || caps == "all-petite-caps") add("cap=2");
        else if (caps == "unicase") add("cap=3");
    }
    const int off = (variants.synthesisWeight == "none" ? 1 : 0) | (variants.synthesisStyle == "none" ? 2 : 0);
    if (off) add("syn=" + std::to_string(off));
    if (const auto stretch = fontStretchOf(variants.stretch); stretch && *stretch != 100) {
        char text[32];
        std::snprintf(text, sizeof text, "wid=%g", static_cast<double>(*stretch));
        add(text);
    }
    if (variants.opticalSizing == "none") add("opt=0");
    if (FontAxes axes; !initialValue(variants.variations) && parseFontVariations(variants.variations, axes) && !axes.empty())
        add("var=" + fontAxesText(axes));
    if (!initialValue(variants.alternates))
        if (const std::string names = alternateNames(variants.alternates); !names.empty()) add("alt=" + names);
    if (!variants.sizeAdjust.empty())
        if (const auto adjust = parseFontSizeAdjust(variants.sizeAdjust); adjust && adjust->value != FontSizeAdjust::kNone)
            add("adj=" + fontSizeAdjustText(*adjust));
    if (!initialValue(variants.palette) && isFontPalette(variants.palette)) add("pal=" + std::string(variants.palette));
    return out;
}

bool isFontVariantValue(std::string_view property, std::string_view value) {
    if (property.starts_with("font-synthesis-")) {
        const std::string v = lower(value);
        return v == "auto" || v == "none";
    }
    std::vector<const Word*> words;
    for (int k = 0; k < kLonghands; ++k)
        if (property == kNames[k]) return readLonghand(static_cast<Longhand>(k), value, words);
    return false;
}

std::vector<std::pair<std::string, std::string>> expandFontVariant(std::string_view value) {
    const std::vector<std::string> words = wordsOf(value);
    std::string values[kLonghands];
    if (words.empty()) return {};
    const bool alone = words.size() == 1;
    if (alone && words[0] == "none") {
        values[Ligatures] = "none";
    } else if (!(alone && words[0] == "normal")) {
        Reader reader;
        for (const std::string& word : words) {
            Longhand of = kLonghands;
            bool ok = false;
            reader.read(word, of, ok);
            if (!ok) return {};
            std::string& v = values[of];
            if (!v.empty()) v += ' ';
            v += word;
        }
    }
    std::vector<std::pair<std::string, std::string>> out;
    for (int k = 0; k < kLonghands; ++k) out.emplace_back(kNames[k], values[k].empty() ? "normal" : values[k]);
    return out;
}

std::vector<std::pair<std::string, std::string>> expandFontSynthesis(std::string_view value) {
    const std::vector<std::string> words = wordsOf(value);
    constexpr std::string_view kKinds[] = {"weight", "style", "small-caps", "position"};
    bool on[4] = {};
    if (words.empty()) return {};
    if (words.size() > 1 || words[0] != "none") {
        for (const std::string& word : words) {
            bool found = false;
            for (size_t k = 0; k < 4; ++k) {
                if (word != kKinds[k]) continue;
                if (on[k]) return {};
                on[k] = found = true;
            }
            if (!found) return {};
        }
    }
    std::vector<std::pair<std::string, std::string>> out;
    for (size_t k = 0; k < 3; ++k) out.emplace_back("font-synthesis-" + std::string(kKinds[k]), on[k] ? "auto" : "none");
    return out;
}

}  // namespace htmlayout::css
