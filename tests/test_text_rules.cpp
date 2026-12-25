// What text properties take, where lines may break, where words divide and how
// letters change case.
#include "test_text_rules.h"

#include "css/font_features.h"
#include "css/text_values.h"
#include "layout/hyphenate.h"
#include "layout/justify.h"
#include "layout/line_break.h"
#include "layout/line_edges.h"
#include "layout/text_breaks.h"
#include "layout/text_case.h"
#include "test_helpers.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

using namespace htmlayout;

namespace {

void same(const std::string& got, const std::string& expected, const std::string& what) {
    if (got != expected) printf("  %s: expected \"%s\", got \"%s\"\n", what.c_str(), expected.c_str(), got.c_str());
    check(got == expected, what.c_str());
}

void value(std::string_view property, std::string_view written, const std::string& expected) {
    same(css::textValue(property, written).value_or("(invalid)"), expected,
         std::string(property) + ": " + std::string(written));
}

// The text with a bar wherever a line may break.
std::string breaks(std::string_view text, const layout::LineBreakStyle& style = {}) {
    layout::LineBreaker breaker(style);
    std::string out;
    for (size_t i = 0; i < text.size();) {
        const size_t at = i;
        const uint32_t cp = layout::nextCodePoint(text, i);
        size_t after = i;
        const uint32_t next = i < text.size() ? layout::nextCodePoint(text, after) : 0;
        if (breaker.breaksBefore(cp, next)) out += '|';
        out += text.substr(at, i - at);
    }
    return out;
}

std::string divided(std::string_view word, std::string_view lang) {
    std::vector<uint32_t> points;
    layout::hyphenateWord(word, lang, points);
    std::string out(word);
    for (size_t k = points.size(); k-- > 0;) out.insert(points[k], "-");
    return out;
}

std::string cased(std::string_view text, std::string_view transform, std::string_view lang = {}) {
    return layout::transformText(text, transform, {.lang = std::string(lang)}).text;
}

constexpr const char* kBreakCases[] = {
#include "line_break_cases.inc"
};

// The Unicode test's own cases. Left out: two characters of ASCII, which the
// breaker treats as browsers do, and the aksaras, which it takes for letters.
void unicodeBreaks() {
    int wrong = 0, read = 0;
    for (const char* line : kBreakCases) {
        std::vector<uint32_t> cps;
        std::vector<bool> expected;
        int ascii = 0;
        bool aksara = false;
        for (const char* p = line; *p;) {
            const char mark = *p;
            char* end = nullptr;
            const auto cp = static_cast<uint32_t>(std::strtoul(p + 1, &end, 16));
            if (end == p + 1) break;
            cps.push_back(cp);
            expected.push_back(mark == '/');
            ascii += cp > 0x20 && cp < 0x80;
            aksara = aksara || (cp >= 0x1B00 && cp < 0x1C00) || (cp >= 0xA980 && cp < 0xAA60) ||
                     (cp >= 0x11000 && cp < 0x12000) || cp == 0x25CC;
            p = end;
            while (*p == ' ') ++p;
        }
        if (ascii > 1 || aksara || cps.empty()) continue;
        ++read;
        layout::LineBreaker breaker({.strictness = layout::LineBreakStyle::Strict});
        for (size_t i = 0; i < cps.size(); ++i) {
            const bool breaks = breaker.breaksBefore(cps[i], i + 1 < cps.size() ? cps[i + 1] : 0);
            if (breaks == expected[i]) continue;
            printf("  %s: wrong before U+%04X\n", line, static_cast<unsigned>(cps[i]));
            ++wrong;
            break;
        }
    }
    check(read > 0 && wrong == 0, "the Unicode line breaking cases");
}

// How many gaps a justified line of these pieces of text has.
size_t gaps(const std::vector<std::string>& pieces, const std::string& mode) {
    std::vector<layout::ifc::IFCItem> items(pieces.size());
    for (size_t i = 0; i < pieces.size(); ++i) items[i].text = pieces[i];
    return layout::ifc::planJustify(items, 0, items.size(), layout::ifc::justifyMode(mode)).gaps;
}

void justification() {
    check(gaps({"a", " ", "bc", " ", "d"}, "auto") == 2, "justify: between words");
    check(gaps({"a", " ", "bc"}, "none") == 0, "justify: none");
    check(gaps({"ab", " ", "c"}, "inter-character") == 3, "justify: between characters");
    check(gaps({"日本語"}, "auto") == 2, "justify: between ideographs");
    check(gaps({"日本", "語"}, "auto") == 2, "justify: between ideographs of two pieces");
    check(gaps({"日本語"}, "inter-word") == 0, "justify: words only");
    check(gaps({"אב", " ", "גד"}, "inter-character") == 1, "justify: right to left between words");
}

void cjkFeatures() {
    check(css::cjkSpacing("", "") == 7 && css::cjkSpacing("no-autospace", "space-all") == 0 &&
              css::cjkSpacing("ideograph-alpha", "space-all") == 1,
          "text-autospace and text-spacing-trim as bits");
    check(css::internFontFeatures("", "", "", "", "", 7) == "cjk=7" &&
              css::internFontFeatures("tabular-nums", "", "", "4", "", 4) == "tnum=1,cjk=4,tab=4",
          "the spacing of ideographs goes with the features");
}

// Full-width characters are 16 wide, the others 8. With the feature two stops
// beside each other are 24, and an ideograph and a letter stand 2 apart.
struct SpacingMetrics : layout::TextMetrics {
    float measureWidth(std::string_view text, std::string_view, float, std::string_view) override {
        float w = 0;
        uint32_t before = 0;
        for (size_t i = 0; i < text.size();) {
            const uint32_t cp = layout::nextCodePoint(text, i);
            w += cp >= 0x3000 ? 16.0f : 8.0f;
            if (before && fontFeatures.find("cjk=") != std::string_view::npos) {
                if (before >= 0x4E00 && cp < 0x80) w += 2;
                if ((before == 0x3002 && cp == 0x3002) || (before == 0x300C && cp == 0x300C)) w -= 8;
            }
            before = cp;
        }
        return w;
    }
    float lineHeight(std::string_view, float, std::string_view) override { return 20.0f; }
};

void lineEdges() {
    SpacingMetrics metrics;
    const std::string family = "serif", weight = "normal";
    layout::RunFont font;
    font.family = &family;
    font.weight = &weight;
    font.features = "cjk=7";
    check(layout::spaceBetweenRuns("字", "a", font, metrics) == 2, "an ideograph and a letter of two runs");
    check(layout::spaceBetweenRuns("字 ", "a", font, metrics) == 0, "a space between them");
    check(layout::spaceBetweenRuns("b", "a", font, metrics) == 0, "two letters");
    check(layout::emptyHalfAtEnd("字。", font, metrics) == 8, "the empty half of a full stop");
    check(layout::emptyHalfAtStart("「字", font, metrics) == 8, "the empty half of a bracket");
    check(layout::emptyHalfAtEnd("字", font, metrics) == 0, "an ideograph has none");
    font.features = {};
    check(layout::spaceBetweenRuns("字", "a", font, metrics) == 0 && layout::emptyHalfAtEnd("。", font, metrics) == 0,
          "nothing where it is not asked for");
    layout::TextIndent indent;
    indent.eachLine = true;
    check(indent.indents(true, false) && indent.indents(false, true) && !indent.indents(false, false), "each-line");
    indent.hanging = true;
    check(!indent.indents(true, false) && !indent.indents(false, true) && indent.indents(false, false),
          "hanging each-line");
}

}  // namespace

void testTextRules() {
    printf("--- text rules ---\n");

    value("text-align", "CENTER", "center");
    value("text-align", "start end", "(invalid)");
    value("text-transform", "full-width uppercase", "uppercase full-width");
    value("text-transform", "none uppercase", "(invalid)");
    value("text-indent", "each-line hanging 10px", "10px hanging each-line");
    value("text-indent", "10", "(invalid)");
    value("text-autospace", "insert punctuation ideograph-alpha", "ideograph-alpha punctuation insert");
    value("hyphenate-limit-chars", "5 2 2", "5 2");
    value("hyphenate-limit-chars", "auto auto auto", "auto");
    value("letter-spacing", "0", "0px");
    value("letter-spacing", "20", "(invalid)");
    value("tab-size", "calc(40% + 50px)", "(invalid)");
    value("hyphenate-character", "\"\\1400\"", "\"\xE1\x90\x80\"");
    value("text-combine-upright", "digits", "digits 2");
    value("text-combine-upright", "digits 5", "(invalid)");
    value("white-space", "preserve nowrap", "pre");
    value("white-space", "collapse", "normal");
    value("white-space", "discard-inner preserve", "preserve discard-inner");
    value("white-space", "pre discard-before", "(invalid)");
    value("text-wrap", "balance nowrap", "nowrap balance");
    value("text-wrap", "wrap auto", "wrap");
    value("text-spacing", "no-autospace space-all", "none");
    value("text-spacing", "normal normal", "normal");
    value("text-spacing", "auto normal", "(invalid)");

    same(breaks("well-known"), "well-|known", "a hyphen between letters");
    same(breaks("ABCD-1234"), "ABCD-|1234", "a hyphen inside a number of a word");
    same(breaks("-5"), "-5", "a minus sign");
    same(breaks("a/b.c,d"), "a/b.c,d", "a path");
    same(breaks("a\xE2\x80\x82" "b"), "a\xE2\x80\x82|b", "an en space");
    same(breaks("日本。語"), "日|本。|語", "ideographs and a full stop");
    same(breaks("文“字”文"), "文|“字”|文", "quotation marks between ideographs");
    same(breaks("日本語", {.keepAll = true}), "日本語", "keep-all");
    same(breaks("文…"), "文…", "an ellipsis");
    same(breaks("文…", {.strictness = layout::LineBreakStyle::Loose}), "文|…", "an ellipsis, loose");
    same(breaks("文！", {.strictness = layout::LineBreakStyle::Loose}), "文！", "a centred mark, loose");
    same(breaks("文！", {.strictness = layout::LineBreakStyle::Loose, .cjkLang = true}), "文|！",
         "a centred mark, loose Japanese");
    same(breaks("ァァ"), "ァ|ァ", "small kana");
    same(breaks("ァァ", {.strictness = layout::LineBreakStyle::Strict}), "ァァ", "small kana, strict");
    same(breaks("🇫🇷🇩🇪"), "🇫🇷|🇩🇪", "flags");
    same(breaks("100€"), "100€", "a currency sign");
    unicodeBreaks();
    justification();
    cjkFeatures();
    lineEdges();

    for (const char* word : {"grand-moth-er", "gath-er-ing", "re-spect-able", "par-tic-u-lar", "ex-traor-di-nary",
                             "hy-phen-ation", "present", "ta-ble", "through"}) {
        std::string whole(word);
        std::erase(whole, '-');
        same(divided(whole, "en"), word, "English");
    }
    same(divided("caracol", "es"), "ca-ra-col", "Spanish");
    same(divided("instrucción", "es"), "ins-truc-ción", "Spanish clusters");
    same(divided("pasta", "it"), "pa-sta", "Italian s and a consonant");
    same(divided("occhi", "it"), "oc-chi", "Italian ch");
    same(divided("Kasten", "de"), "Kas-ten", "German");
    same(divided("koulussa", "fi"), "kou-lus-sa", "Finnish");
    same(divided("молоко", "ru"), "мо-ло-ко", "Russian");
    same(divided("caracol", "xx"), "caracol", "a language without rules");

    same(cased("straße", "uppercase"), "STRASSE", "sharp s");
    same(cased("istanbul", "uppercase", "tr"), "İSTANBUL", "Turkish i");
    same(cased("ΟΔΟΣ", "lowercase"), "οδος", "final sigma");
    same(cased("Μάιος", "uppercase", "el"), "ΜΑΪΟΣ", "Greek capitals lose their accents");
    same(cased("foo-bar john's foo_bar", "capitalize"), "Foo-Bar John's Foo_bar", "words");
    same(cased("ijsland", "capitalize", "nl"), "IJsland", "Dutch ij");
    same(cased("a1", "uppercase full-width"), "Ａ１", "full width");
    same(cased("ァ", "full-size-kana"), "ア", "full-size kana");
    const layout::TransformedText ligature = layout::transformText("ﬁa", "uppercase");
    same(ligature.text, "FIA", "a ligature");
    check(ligature.sourceOf(2) == 3 && ligature.sourceOf(3) == 4, "offsets lead back to the source");
}
