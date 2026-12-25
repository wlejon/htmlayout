// The grammar and the features of Media Queries 4 and 5.

#include "test_media_query.h"
#include "test_helpers.h"
#include "css/parser.h"
#include <cstdio>
#include <initializer_list>
#include <string>

using namespace htmlayout::css;

namespace {

void all(const MediaContext& ctx, bool is, std::initializer_list<const char*> queries) {
    for (const char* q : queries)
        check(evaluateMediaQuery(q, ctx) == is, ((is ? "matches: " : "does not match: ") + std::string(q)).c_str());
}

void testGrammar(const MediaContext& c) {
    printf("--- Media queries: grammar ---\n");
    all(c, true, {
        "", "  ", "all", "SCREEN", "only screen", "ONLY screen AND (min-width: 500px)", "not print", "not speech",
        "((min-width: 500px))", "((min-width: 500px) and (max-width: 1200px)) or (min-width: 5000px)",
        "(min-width: 500px) and ((height: 1px) or (width: 1024px))", "(not (width: 1px))", "not (width: 1px)",
        "not ((width: 1px) or (height: 1px))", "screen and (not (width: 1px))", "screen and not (width: 1px)",
        "(width: 1px) or (not (height: 1px))", "print, (min-width: 500px)", "nonsense here, screen",
        "not print and (min-width: 5000px)", "not screen and (min-width: 5000px)", "(min-width:500px)and (min-height:1px)",
        "( min-width : 500px )", "/* wide */ (min-width: 500px)", "(min-width: 500px", "(MIN-WIDTH: 500PX)"});
    all(c, false, {
        "not all", "not screen", "print", "only print", "not only screen", "and", "not", "or (width: 1024px)",
        "(width: 1024px) and (height: 768px) or (color)", "screen or (color)", "screen and (color) or (color)",
        "screen (color)", "(color) (color)", "(color) and", "screen and", "screen and(color)", "only (color)", ",",
        "(min-width: 5000px) and (color)", "not (min-width: 500px)", "(color))"});
}

void testUnknown(const MediaContext& c) {
    printf("--- Media queries: what is not known ---\n");
    all(c, false, {
        "(unheard-of)", "not (unheard-of)", "(unheard-of: 1px)", "not (unheard-of: 1px)", "not screen and (unheard-of)",
        "(unheard-of) and (color)", "not ((unheard-of) or (width: 1px))", "future(1px)", "not future(1px)",
        "(min-width: wide)", "not (min-width: wide)", "(min-width: 500)", "not (min-width: 500)", "(min-width: 50%)",
        "(min-width: 5foo)", "(min-orientation: portrait)", "not (orientation: sideways)", "(min-width)", "(width = )",
        "(hover: fine)", "()", "not ()", "(1px > width < 2px)", "(1px = width = 1px)", "(min-width > 1px)",
        "(orientation = landscape)", "(color: 1.5)", "(grid: 2)"});
    all(c, true, {
        "(unheard-of) or (color)", "future(1px) or (color)", "not ((unheard-of) and (width: 1px))", "(unheard-of), screen"});
}

void testLengths(const MediaContext& c) {
    printf("--- Media queries: lengths ---\n");
    all(c, true, {
        "(min-width: calc(40em + 100px))", "(width: calc(1000px + 24px))", "(width >= calc(2 * 30rem))",
        "(max-width: min(2000px, 80em))", "(calc(10px * 3) < width < max(1px, 100rem))", "(width: 100vw)",
        "(height: 100vh)", "(width: 100dvw)", "(min-width: 0)", "(min-width: -100px)", "(width > -1px)", "(-1px < width)",
        "(min-width: calc(1px - 100px))", "(min-width: +500px)", "(min-width: 5e2px)", "(1024px = width)",
        "(2000px > width >= 1024px)", "(device-width: 1024px)", "(min-device-height: 700px)", "(width)", "(height)",
        "(min-width: calc(500px)"});
    all(c, false, {
        "(max-width: -100px)", "(width < 0)", "(width: -1024px)", "(max-width: calc(40em + 100px))",
        "(min-width: calc(500))", "not (min-width: calc(500))", "(min-width: calc(50% + 1px))", "(max-device-width: 480px)",
        "(min-width: calc(1px + 1))"});
    MediaContext window = c;
    window.deviceWidth = 2560;
    window.deviceHeight = 1440;
    all(window, true, {"(device-width: 2560px)", "(device-aspect-ratio: 16/9)", "(width: 1024px)", "(aspect-ratio: 4/3)"});
}

void testRatios(const MediaContext& c) {
    printf("--- Media queries: ratios and numbers ---\n");
    all(c, true, {
        "(aspect-ratio: 4/3)", "(aspect-ratio: 4 / 3)", "(aspect-ratio: 1024 / 768)", "(min-aspect-ratio: 1/1)",
        "(min-aspect-ratio: 1)", "(max-aspect-ratio: 16/9)", "(1/1 < aspect-ratio < 16/9)", "(aspect-ratio > 1.3)",
        "(aspect-ratio: calc(2 * 2) / calc(9 / 3))", "(aspect-ratio)", "(max-aspect-ratio: 1/0)", "(color)", "(min-color: 8)",
        "(color >= 1)", "(monochrome: 0)", "(color-index: 0)", "(grid: 0)", "(min-resolution: calc(48dpi * 2))",
        "(resolution < infinite)", "(-webkit-transform-3d)"});
    all(c, false, {
        "(aspect-ratio: 16/9)", "(min-aspect-ratio: 16/9)", "(min-aspect-ratio: 1/0)", "(aspect-ratio: -4/3)",
        "not (aspect-ratio: -4/3)", "(aspect-ratio: 4px/3px)", "(monochrome)", "(min-monochrome: 1)", "(color-index)",
        "(grid)", "(resolution: 2)", "(resolution: infinite)"});
}

void testKeywords(const MediaContext& c) {
    printf("--- Media queries: keywords ---\n");
    all(c, true, {
        "(hover)", "(hover: hover)", "(pointer: fine)", "(any-pointer: fine)", "(any-hover: hover)", "(update: fast)",
        "(scripting: enabled)", "(scripting)", "(overflow-block: scroll)", "(overflow-inline)", "(display-mode: browser)",
        "(color-gamut: srgb)", "(dynamic-range: standard)", "(inverted-colors: none)", "(prefers-color-scheme)",
        "(prefers-reduced-data: no-preference)", "(ORIENTATION: Landscape)"});
    all(c, false, {
        "(hover: none)", "(pointer: coarse)", "(any-pointer: coarse)", "(update: none)", "(scripting: none)",
        "(color-gamut: p3)", "(dynamic-range: high)", "(inverted-colors)", "(prefers-reduced-data)",
        "(display-mode: standalone)", "(hover: none) and (pointer: coarse)"});
    MediaContext tablet = c;
    tablet.pointer = "coarse";
    tablet.hover = false;
    tablet.touch = true;
    tablet.colorGamut = "p3";
    tablet.highDynamicRange = true;
    all(tablet, true, {"(hover: none) and (pointer: coarse)", "(any-pointer: coarse)", "(color-gamut: p3)",
                       "(color-gamut: srgb)", "(dynamic-range: high)", "(dynamic-range: standard)"});
    all(tablet, false, {"(hover)", "(pointer: fine)", "(any-pointer: fine)", "(color-gamut: rec2020)"});
    MediaContext laptop = c;
    laptop.touch = true;
    all(laptop, true, {"(any-pointer: coarse)", "(any-pointer: fine)", "(pointer: fine)"});
    MediaContext paper = c;
    paper.mediaType = "print";
    all(paper, true, {"print", "(update: none)", "(overflow-block: paged)", "not screen"});
}

}  // namespace

void testMediaQueries() {
    const MediaContext c{1024, 768, "screen"};
    testGrammar(c);
    testUnknown(c);
    testLengths(c);
    testRatios(c);
    testKeywords(c);
}
