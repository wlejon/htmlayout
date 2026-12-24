// Where a value comes from (Cascade::explain) and what is wrong with a
// declaration (css/check.h).
#include "test_cascade.h"
#include "test_helpers.h"
#include "css/cascade.h"
#include "css/check.h"
#include "css/length.h"
#include "css/parser.h"

using namespace htmlayout::css;

static void testCheck() {
    printf("--- Check: declarations ---\n");
    const auto ok = [](const char* p, const char* v) {
        check(checkDeclaration(p, v) == DeclarationProblem::None, (std::string("fine: ") + p + ": " + v).c_str());
    };
    const auto bad = [](const char* p, const char* v, const char* near) {
        check(checkDeclaration(p, v) == DeclarationProblem::BadValue, (std::string("refused: ") + p + ": " + v).c_str());
        check(nearestDeclaration(p, v) == near, (std::string("near: ") + p + ": " + v).c_str());
    };
    const auto unknown = [](const char* p, const char* near) {
        check(checkDeclaration(p, "1") == DeclarationProblem::UnknownProperty, (std::string("unknown: ") + p).c_str());
        check(nearestDeclaration(p, "1") == near, (std::string("near: ") + p).c_str());
    };
    ok("--anything", "{ at all }"); ok("-webkit-thing", "x"); ok("width", "var(--w)"); ok("width", "calc(1px + 2%)");
    ok("width", "50dvh"); ok("width", "-webkit-fill-available"); ok("margin", "0 auto"); ok("color", "oklch(70% 0.1 200)");
    ok("color", "CanvasText"); ok("color", "RED"); ok("display", "inline flex"); ok("border", "1px solid"); ok("page-break-after", "avoid");
    ok("color", "inherit"); ok("padding", "0"); ok("font-size", "larger"); ok("backdrop-filter", "blur(2px)");
    bad("display", "flexx", "flex"); bad("position", "absolut", "absolute"); bad("color", "#12", ""); bad("color", "bleu", "");
    bad("width", "10", ""); bad("width", "10pxx", ""); bad("padding", "10", ""); bad("text-align", "centre", "center");
    unknown("colour", "color"); unknown("widht", "width"); unknown("backgroud-color", "background-color"); unknown("mode", "");
    check(!supportsDeclaration("display", "flexx") && supportsDeclaration("width", "10dvh"), "@supports answers by the same check");
}

static void testExplain() {
    printf("--- Cascade: explain ---\n");
    Cascade c;
    c.addStylesheet(parse("div { color: black; margin: 1px }"), nullptr, nullptr, Origin::UserAgent);
    Stylesheet s = parse("@layer base { #a { color: gray } }\n"
                         "/* two\n lines */ .x { color: red;\n  color: bleu }\n"
                         "div.x { color: green }\n"
                         "div.x { color: blue }\n"
                         ".x { margin: 2px 3px; margin-inline-start: 9px }\n");
    s.file = "a.css";
    s.firstLine = 10;
    c.addStylesheet(s);
    MockElement e; e.tag = "div"; e.elemId = "a"; e.classes = "x";

    auto style = c.resolve(e);
    check(style["color"] == "blue", "explain: the cascade's own answer");
    auto w = c.explain(e, "color", "", style, nullptr);
    check(w.size() == 6, "explain: every declaration of it");
    if (w.size() == 6) {
        check(w[0].value == "blue" && w[0].selector == "div.x" && w[0].file == "a.css" && w[0].line == 15 && w[0].lost.empty(), "explain: the winner, its file and line");
        check(w[1].value == "green" && w[1].lost == "order" && w[1].line == 14, "explain: lost by order");
        check(w[2].value == "red" && w[2].lost == "specificity" && w[2].line == 12, "explain: lost by specificity");
        check(w[3].value == "gray" && w[3].lost == "layer" && w[3].layer == "base" && w[3].line == 10, "explain: lost by layer");
        check(w[4].value == "black" && w[4].lost == "origin", "explain: lost by origin");
        check(w[5].value == "bleu" && w[5].lost == "invalid" && w[5].line == 13, "explain: a value it cannot take");
    }
    style = c.resolve(e, "color: pink");
    w = c.explain(e, "color", "color: pink", style, nullptr);
    check(w[0].from == ExplainedDeclaration::From::Inline && w[0].line == 0 && w[1].lost == "inline", "explain: the style attribute");

    style = c.resolve(e);
    w = c.explain(e, "margin-right", "", style, nullptr);
    check(!w.empty() && w[0].property == "margin" && w[0].gives == "3px", "explain: a shorthand's part");
    w = c.explain(e, "margin-left", "", style, nullptr);
    check(style["margin-left"] == "9px" && w[0].gives == "9px" && w.size() == 3 && w[1].lost == "logical", "explain: a logical property over the physical");
    check(c.explain(e, "opacity", "", style, nullptr).empty(), "explain: nothing names it");
}

static void testProblems() {
    printf("--- Cascade: problems told of ---\n");
    Cascade c;
    std::string told;
    c.setProblemSink([&](const Stylesheet& s, const std::string& selector, const Declaration& d) {
        told += s.file + ":" + std::to_string(d.line) + " " + selector + " " + d.property + ";";
    });
    c.setImportResolver([](const std::string&, const std::string&, std::string&) { return std::string("i { widht: 1px }"); });
    Stylesheet s = parse("@import 'b.css';\n.a { colour: red }\n@media (min-width: 9in) {\n .b { display: flexx } }\n"
                         ".c { width: 10; width: 10px }\n@keyframes k { to { opactiy: 0 } }");
    s.file = "a.css";
    c.addStylesheet(s);
    check(told == "b.css:1 i widht;a.css:2 .a colour;a.css:4 .b display;a.css:6 @keyframes k opactiy;", "problems: each once, with its line, no fallback");
}

static void testViewportUnits() {
    printf("--- Lengths: small, large, dynamic and logical viewport units ---\n");
    setLengthViewport(800, 600);
    check(resolveSingleLength("50dvh", 0, 16) == 300 && resolveSingleLength("10svw", 0, 16) == 80, "dvh, svw");
    check(resolveSingleLength("10lvmin", 0, 16) == 60 && resolveSingleLength("10vi", 0, 16) == 80, "lvmin, vi");
    check(resolveSingleLength("10vb", 0, 16) == 60 && resolveSingleLength("101.6Q", 0, 16) == 96, "vb, Q");
    setLengthViewport(0, 0);
}

void testExplainAndCheck() {
    testCheck();
    testExplain();
    testProblems();
    testViewportUnits();
}
