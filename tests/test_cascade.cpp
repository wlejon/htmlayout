#include "test_cascade.h"
#include "test_helpers.h"
#include "css/parser.h"
#include "css/cascade.h"
#include "css/check.h"
#include "css/properties.h"
#include "css/ua_stylesheet.h"

using namespace htmlayout::css;

// Helper: look up a style value with fallback to initial value (matches layout behavior).
static const std::string& sv(const ComputedStyle& style, const std::string& prop) {
    auto it = style.find(prop);
    if (it != style.end()) return it->second;
    return initialValueRef(prop);
}

static void testBasicResolve() {
    printf("--- Cascade: basic resolve ---\n");
    Cascade cascade;
    cascade.addStylesheet(parse("div { color: red; font-size: 20px; }"));

    MockElement div; div.tag = "div";
    auto style = cascade.resolve(div);
    check(style["color"] == "red", "cascade: color resolved to red");
    check(style["font-size"] == "20px", "cascade: font-size resolved to 20px");
    check(sv(style, "display") == "inline", "cascade: display gets initial value 'inline'");
    check(cascade.resolve(div, "opacity: 45%")["opacity"] == "0.45", "cascade: a percentage opacity is a number");
}

// The viewer's adjustments (user_style.h): absolute sizes scaled once, a
// relative one against the scaled parent, an inherited one left alone, the
// minimum, spacing, the font put ahead, forced colours unless opted out.
static void testUserStyle() {
    printf("--- Cascade: user style ---\n");
    Cascade cascade;
    cascade.addStylesheet(parse("div { font-size: 20px; line-height: 1.2; color: red; background-color: white; "
                                "box-shadow: 0 0 4px black; } .em { font-size: 0.5em; } .keep { forced-color-adjust: none; }"));
    UserStyle u;
    u.textScale = 1.5f;
    const uint64_t g = cascade.generation();
    cascade.setUserStyle(u);
    check(cascade.generation() != g, "user style: a change is a new generation");

    MockElement root; root.tag = "div";
    auto rs = cascade.resolve(root);
    check(rs["font-size"] == "30px", "user style: 20px scaled to 30px");
    MockElement span; span.tag = "span";
    auto ss = cascade.resolve(span, {}, &rs);
    check(ss["font-size"] == "30px", "user style: inherited once, not scaled again");
    MockElement half; half.tag = "span"; half.classes = "em";
    auto hs = cascade.resolve(half, {}, &rs);
    check(hs["font-size"] == "15px", "user style: 0.5em of the scaled parent");

    u.minFontPx = 18;
    u.lineHeight = 1.5f;
    u.letterSpacingEm = 0.12f;
    u.fontFamily = "Atkinson Hyperlegible";
    cascade.setUserStyle(u);
    hs = cascade.resolve(half, {}, &rs);
    check(hs["font-size"] == "18px", "user style: the minimum");
    rs = cascade.resolve(root);
    check(rs["line-height"] == "1.5", "user style: line height at least 1.5");
    check(rs["letter-spacing"] == "3.6px", "user style: letter spacing 0.12em");
    check(rs["font-family"].rfind("\"Atkinson Hyperlegible\"", 0) == 0, "user style: the font ahead");
    u.paragraphSpacingEm = 2;
    cascade.setUserStyle(u);
    MockElement para; para.tag = "p";
    check(cascade.resolve(para, "margin: 0", &rs)["margin-bottom"] == "60px", "user style: a paragraph's 0 margin raised to 2em");

    UserStyle f;
    f.forcedColors = true;
    cascade.setUserStyle(f);
    rs = cascade.resolve(root);
    check(rs["color"] == f.canvasText && rs["background-color"] == f.canvas, "forced colours: text and canvas");
    check(rs["box-shadow"] == "none", "forced colours: no shadow");
    MockElement keep; keep.tag = "div"; keep.classes = "keep";
    auto ks = cascade.resolve(keep);
    check(ks["color"] == "red", "forced colours: forced-color-adjust: none keeps its own");
    MockElement inner; inner.tag = "div";
    check(cascade.resolve(inner, {}, &ks)["color"] == "red", "forced colours: and its children, as it inherits");
    MockElement link; link.tag = "a";
    check(cascade.resolve(link, {}, &rs)["color"] == f.linkText, "forced colours: links");
    MockElement html; html.tag = "html";
    check(cascade.resolve(html)["background-color"] == f.canvas, "forced colours: the root is the canvas");
    f.canvasRoot = false;
    cascade.setUserStyle(f);
    const auto clear = cascade.resolve(html)["background-color"];
    check(clear != f.canvas, "forced colours: a root drawn over another stays clear");

    UserStyle a;
    a.accent = "#ffcc00";
    Cascade ac;
    ac.addStylesheet(parse(".own { accent-color: red; } .sys { color: AccentColor; background-color: accentcolor; "
                           "border-top-color: AccentColorText; }"));
    ac.setUserStyle(a);
    MockElement box; box.tag = "input";
    check(ac.resolve(box)["accent-color"] == "#ffcc00", "accent: auto takes the viewer's");
    MockElement own; own.tag = "input"; own.classes = "own";
    check(ac.resolve(own)["accent-color"] == "red", "accent: a page's own stays");
    MockElement sys; sys.tag = "div"; sys.classes = "sys";
    auto sy = ac.resolve(sys);
    check(sy["color"] == "#ffcc00" && sy["background-color"] == "#ffcc00", "accent: AccentColor is the viewer's");
    check(sy["border-top-color"] == "#000000", "accent: AccentColorText readable over a light accent");
}

// The user origin (CSS Cascade 5 §6.2): its normal declarations lose to the
// page's, its !important ones beat the page's !important, and it reaches
// into shadow trees like the UA sheet.
static void testUserOrigin() {
    printf("--- Cascade: user origin ---\n");
    Cascade cascade;
    cascade.addStylesheet(parse("div { color: green; outline-width: 9px; }"), nullptr, nullptr, Origin::UserAgent);
    cascade.addStylesheet(parse("div { color: blue; outline-width: 3px !important; letter-spacing: 2px; }"),
                          nullptr, nullptr, Origin::User);
    cascade.addStylesheet(parse("div { color: red !important; outline-width: 0 !important; } .p { letter-spacing: 0; }"));
    MockElement div; div.tag = "div";
    auto s = cascade.resolve(div);
    check(s["color"] == "red", "user origin: the page's declaration beats the user's normal one");
    check(s["outline-width"] == "3px", "user origin: the user's !important beats the page's !important");
    check(s["letter-spacing"] == "2px", "user origin: the user's normal applies where the page says nothing");
    MockElement p; p.tag = "div"; p.classes = "p";
    check(cascade.resolve(p)["letter-spacing"] == "0px", "user origin: a page's normal rule beats it");
    check(cascade.resolve(div, "outline-width: 1px !important")["outline-width"] == "3px",
          "user origin: beats inline !important too");
    int shadowScope = 0;
    MockElement inShadow; inShadow.tag = "div"; inShadow.scopePtr = &shadowScope;
    check(cascade.resolve(inShadow)["outline-width"] == "3px", "user origin: reaches into a shadow tree");
}

static void testSpecificityOrder() {
    printf("--- Cascade: specificity ordering ---\n");
    Cascade cascade;
    cascade.addStylesheet(parse(
        "div { color: red; }\n"
        ".box { color: blue; }\n"
        "#main { color: green; }\n"
    ));
    MockElement e; e.tag = "div"; e.classes = "box"; e.elemId = "main";
    auto style = cascade.resolve(e);
    check(style["color"] == "green", "cascade: #id specificity wins over .class and tag");
}

static void testSourceOrder() {
    printf("--- Cascade: source order ---\n");
    Cascade cascade;
    cascade.addStylesheet(parse(".a { color: red; }\n.a { color: blue; }\n"));
    MockElement e; e.tag = "div"; e.classes = "a";
    check(cascade.resolve(e)["color"] == "blue", "cascade: later source order wins at equal specificity");
}

static void testImportant() {
    printf("--- Cascade: !important ---\n");
    Cascade cascade;
    cascade.addStylesheet(parse(
        "#main { color: green; }\n"
        ".box { color: red !important; }\n"
    ));
    MockElement e; e.tag = "div"; e.classes = "box"; e.elemId = "main";
    check(cascade.resolve(e)["color"] == "red", "cascade: !important beats higher specificity");
}

static void testInlineStyle() {
    printf("--- Cascade: inline style ---\n");
    Cascade cascade;
    cascade.addStylesheet(parse("#main { color: green; font-size: 20px; }"));
    MockElement e; e.tag = "div"; e.elemId = "main";
    auto style = cascade.resolve(e, "color: blue; margin-top: 5px");
    check(style["color"] == "blue", "cascade: inline style overrides #id rule");
    check(style["font-size"] == "20px", "cascade: non-inline property still from stylesheet");
    check(style["margin-top"] == "5px", "cascade: inline-only property applied");
}

static void testInheritance() {
    printf("--- Cascade: inheritance ---\n");
    Cascade cascade;
    cascade.addStylesheet(parse(".parent { color: red; font-size: 18px; margin-top: 10px; "
                                "text-shadow: 0 0 4px blue; box-shadow: 0 0 4px blue; "
                                "mask-image: linear-gradient(black, transparent); }"));

    MockElement parent; parent.tag = "div"; parent.classes = "parent";
    MockElement child; child.tag = "span";
    parent.addChild(&child);

    auto parentStyle = cascade.resolve(parent);
    auto childStyle = cascade.resolve(child, {}, &parentStyle);
    check(childStyle["color"] == "red", "cascade: child inherits color from parent");
    check(childStyle["font-size"] == "18px", "cascade: child inherits font-size from parent");
    check(sv(childStyle, "margin-top") == "0", "cascade: child gets initial margin-top, not inherited");
    check(sv(childStyle, "text-shadow") == "0 0 4px blue", "cascade: child inherits text-shadow");
    check(sv(childStyle, "box-shadow") == "none", "cascade: child gets initial box-shadow, not inherited");
    check(sv(parentStyle, "mask-image") == "linear-gradient(black, transparent)", "cascade: mask-image is kept");
    check(sv(childStyle, "mask-image") == "none", "cascade: child gets initial mask-image, not inherited");

    Cascade prefixed;
    prefixed.addStylesheet(parse(".m { -webkit-mask-image: linear-gradient(red, blue); -webkit-mask-size: 10px 20px; }"));
    MockElement m; m.tag = "div"; m.classes = "m";
    auto ms = prefixed.resolve(m);
    check(sv(ms, "mask-image") == "linear-gradient(red, blue)", "cascade: -webkit-mask-image sets mask-image");
    check(sv(ms, "mask-size") == "10px 20px", "cascade: -webkit-mask-size sets mask-size");

    Cascade shorthand;
    shorthand.addStylesheet(parse(".a { mask: linear-gradient(black, transparent) no-repeat center / 50% 100%; }"
                                  ".b { -webkit-mask: linear-gradient(red, blue); }"
                                  ".c { mask: url(#m); }"));
    MockElement a; a.tag = "div"; a.classes = "a";
    auto as = shorthand.resolve(a);
    check(sv(as, "mask-image") == "linear-gradient(black, transparent)", "cascade: mask shorthand sets mask-image");
    check(sv(as, "mask-repeat") == "no-repeat", "cascade: mask shorthand sets mask-repeat");
    check(sv(as, "mask-size") == "50% 100%", "cascade: mask shorthand sets mask-size after the slash");
    MockElement b; b.tag = "div"; b.classes = "b";
    check(sv(shorthand.resolve(b), "mask-image") == "linear-gradient(red, blue)", "cascade: -webkit-mask sets mask-image");
    MockElement c; c.tag = "rect"; c.classes = "c";
    auto cs = shorthand.resolve(c);
    check(sv(cs, "mask") == "url(#m)", "cascade: mask keeps an SVG reference as written");
    check(sv(cs, "mask-image") == "none", "cascade: an SVG mask reference is no mask-image");

    Cascade scrollInsets;
    scrollInsets.addStylesheet(parse(".s { scroll-padding: 10px 20px; scroll-margin-top: 5px; }"));
    MockElement s; s.tag = "div"; s.classes = "s";
    auto ss = scrollInsets.resolve(s);
    check(sv(ss, "scroll-padding-top") == "10px" && sv(ss, "scroll-padding-left") == "20px",
          "cascade: scroll-padding expands to its sides");
    check(sv(ss, "scroll-margin-top") == "5px" && sv(ss, "scroll-margin-bottom") == "0",
          "cascade: scroll-margin longhand, the rest initial 0");
    MockElement plain; plain.tag = "div";
    check(sv(scrollInsets.resolve(plain), "scroll-padding-bottom") == "auto", "cascade: scroll-padding initial auto");
}

static void testInitialValues() {
    printf("--- Cascade: initial values ---\n");
    Cascade cascade;
    MockElement e; e.tag = "div";
    auto style = cascade.resolve(e);
    check(sv(style, "display") == "inline", "cascade: initial display = inline");
    check(sv(style, "color") == "black", "cascade: initial color = black");
    check(sv(style, "position") == "static", "cascade: initial position = static");
    check(sv(style, "opacity") == "1", "cascade: initial opacity = 1");
    check(sv(style, "font-size") == "16px", "cascade: initial font-size = 16px");
}

static void testMultipleStylesheets() {
    printf("--- Cascade: multiple stylesheets ---\n");
    Cascade cascade;
    cascade.addStylesheet(parse("div { color: red; font-size: 14px; }"));
    cascade.addStylesheet(parse("div { color: blue; }"));
    MockElement e; e.tag = "div";
    auto style = cascade.resolve(e);
    check(style["color"] == "blue", "cascade: later stylesheet wins for color");
    check(style["font-size"] == "14px", "cascade: earlier stylesheet property preserved");
}

static void testShadowDOMScoping() {
    printf("--- Cascade: shadow DOM scoping ---\n");
    int shadowRoot = 42;
    Cascade cascade;
    cascade.addStylesheet(parse("div { color: red; }"));
    cascade.addStylesheet(parse("div { color: blue; }"), &shadowRoot);

    MockElement docElem; docElem.tag = "div";
    check(cascade.resolve(docElem)["color"] == "red", "cascade: doc-scoped element gets doc rules");

    MockElement shadowElem; shadowElem.tag = "div"; shadowElem.scopePtr = &shadowRoot;
    check(cascade.resolve(shadowElem)["color"] == "blue", "cascade: shadow-scoped element gets shadow rules");
}

static void testCommaSelectors() {
    printf("--- Cascade: comma-separated selectors ---\n");
    Cascade cascade;
    cascade.addStylesheet(parse("h1, h2, h3 { font-weight: bold; color: navy; }"));

    MockElement h1; h1.tag = "h1";
    MockElement h2; h2.tag = "h2";
    MockElement h3; h3.tag = "h3";
    MockElement p; p.tag = "p";
    check(cascade.resolve(h1)["font-weight"] == "bold", "cascade: h1 gets bold from h1,h2,h3 rule");
    check(cascade.resolve(h2)["color"] == "navy", "cascade: h2 gets navy from h1,h2,h3 rule");
    check(cascade.resolve(h3)["font-weight"] == "bold", "cascade: h3 gets bold from h1,h2,h3 rule");
    check(sv(cascade.resolve(p), "font-weight") == "normal", "cascade: p doesn't match h1,h2,h3 rule");
}

static void testNoMatch() {
    printf("--- Cascade: no matching rules ---\n");
    Cascade cascade;
    cascade.addStylesheet(parse(".special { color: red; }"));
    MockElement e; e.tag = "div";
    check(sv(cascade.resolve(e), "color") == "black", "cascade: unmatched element gets initial color");
}

static void testInheritanceChain() {
    printf("--- Cascade: multi-level inheritance ---\n");
    Cascade cascade;
    cascade.addStylesheet(parse(
        ".root { color: red; font-family: monospace; }\n"
        ".middle { font-size: 20px; }\n"
    ));
    MockElement root; root.tag = "div"; root.classes = "root";
    MockElement middle; middle.tag = "div"; middle.classes = "middle";
    MockElement leaf; leaf.tag = "span";
    root.addChild(&middle);
    middle.addChild(&leaf);

    auto rootStyle = cascade.resolve(root);
    auto midStyle = cascade.resolve(middle, {}, &rootStyle);
    auto leafStyle = cascade.resolve(leaf, {}, &midStyle);
    check(leafStyle["color"] == "red", "cascade: color inherits through 3 levels");
    check(leafStyle["font-family"] == "monospace", "cascade: font-family inherits through 3 levels");
    check(leafStyle["font-size"] == "20px", "cascade: font-size inherits from middle to leaf");
}

static void testImportantVsInline() {
    printf("--- Cascade: !important vs inline ---\n");
    Cascade cascade;
    cascade.addStylesheet(parse(".forced { color: red !important; }"));
    MockElement e; e.tag = "div"; e.classes = "forced";
    check(cascade.resolve(e, "color: blue")["color"] == "red",
          "cascade: !important author beats normal inline");
}

static void testInheritInitialUnset() {
    printf("--- Cascade: inherit/initial/unset keywords ---\n");
    Cascade cascade;
    cascade.addStylesheet(parse(
        ".parent { color: red; margin-top: 20px; }\n"
        ".child { color: inherit; margin-top: inherit; display: initial; }\n"
    ));

    MockElement parent; parent.tag = "div"; parent.classes = "parent";
    MockElement child; child.tag = "div"; child.classes = "child";
    parent.addChild(&child);

    auto parentStyle = cascade.resolve(parent);
    auto childStyle = cascade.resolve(child, {}, &parentStyle);

    // color: inherit -> gets parent's red (color is normally inherited anyway)
    check(childStyle["color"] == "red", "inherit keyword: color = red from parent");
    // margin-top: inherit -> gets parent's 20px (margin-top is NOT normally inherited)
    check(childStyle["margin-top"] == "20px", "inherit keyword: margin-top forced from parent");
    // display: initial -> resets to "inline"
    check(childStyle["display"] == "inline", "initial keyword: display reset to inline");

    // Test unset: inherited prop -> inherit, non-inherited -> initial
    Cascade cascade2;
    cascade2.addStylesheet(parse(
        ".parent { color: blue; margin-left: 30px; }\n"
        ".child { color: unset; margin-left: unset; }\n"
    ));
    MockElement p2; p2.tag = "div"; p2.classes = "parent";
    MockElement c2; c2.tag = "div"; c2.classes = "child";
    p2.addChild(&c2);

    auto ps2 = cascade2.resolve(p2);
    auto cs2 = cascade2.resolve(c2, {}, &ps2);
    // color is inherited -> unset means inherit -> blue
    check(cs2["color"] == "blue", "unset keyword: inherited color = blue from parent");
    // margin-left is not inherited -> unset means initial -> 0
    check(cs2["margin-left"] == "0", "unset keyword: non-inherited margin-left = 0 (initial)");
}

static void testMediaQueries() {
    printf("--- Cascade: @media query support ---\n");

    auto sheet = parse(
        "div { color: red; }\n"
        "@media (min-width: 768px) { div { color: blue; } }\n"
        "@media (max-width: 400px) { div { font-size: 12px; } }\n"
    );
    check(sheet.mediaBlocks.size() == 2, "@media: parser found 2 media blocks");
    check(sheet.rules.size() == 1, "@media: 1 unconditional rule");

    // Wide viewport: min-width: 768px matches, max-width: 400px doesn't
    MediaContext wide{1024, 768, "screen"};
    Cascade cascadeWide;
    cascadeWide.addStylesheet(sheet, nullptr, &wide);
    MockElement d1; d1.tag = "div";
    auto s1 = cascadeWide.resolve(d1);
    check(s1["color"] == "blue", "@media: min-width:768px matches at 1024px");
    check(sv(s1, "font-size") == "16px", "@media: max-width:400px doesn't match at 1024px");

    // Narrow viewport: max-width: 400px matches, min-width: 768px doesn't
    MediaContext narrow{320, 480, "screen"};
    Cascade cascadeNarrow;
    cascadeNarrow.addStylesheet(sheet, nullptr, &narrow);
    MockElement d2; d2.tag = "div";
    auto s2 = cascadeNarrow.resolve(d2);
    check(s2["color"] == "red", "@media: min-width:768px doesn't match at 320px");
    check(s2["font-size"] == "12px", "@media: max-width:400px matches at 320px");

    // Units: a font-relative one is of the initial 16px
    for (const char* over : {"(min-width: 48rem)", "(min-width: 48em)", "(width >= 48rem)", "(min-width: 8in)", "(min-width: 576pt)"}) {
        check(evaluateMediaQuery(over, {768, 600, "screen"}), (std::string("@media: at 768px ") + over).c_str());
        check(!evaluateMediaQuery(over, {767, 600, "screen"}), (std::string("@media: not at 767px ") + over).c_str());
    }
    check(evaluateMediaQuery("(max-width: 47.99rem)", {360, 600, "screen"}), "@media: a phone is under 47.99rem");

    // Media type matching
    check(evaluateMediaQuery("screen", {1024, 768, "screen"}) == true, "@media: screen matches screen");
    check(evaluateMediaQuery("print", {1024, 768, "screen"}) == false, "@media: print doesn't match screen");
    check(evaluateMediaQuery("all", {1024, 768, "screen"}) == true, "@media: all matches anything");

    // Combined: screen and (min-width: 768px)
    check(evaluateMediaQuery("screen and (min-width: 768px)", {1024, 768, "screen"}) == true,
          "@media: screen and (min-width:768px) matches");
    check(evaluateMediaQuery("screen and (min-width: 768px)", {320, 480, "screen"}) == false,
          "@media: screen and (min-width:768px) doesn't match narrow");

    // Orientation
    check(evaluateMediaQuery("(orientation: landscape)", {1024, 768, "screen"}) == true,
          "@media: landscape matches wide viewport");
    check(evaluateMediaQuery("(orientation: portrait)", {320, 480, "screen"}) == true,
          "@media: portrait matches tall viewport");

    // not prefix
    check(evaluateMediaQuery("not print", {1024, 768, "screen"}) == true,
          "@media: not print matches screen");

    // prefers-color-scheme
    check(evaluateMediaQuery("(prefers-color-scheme: dark)", {1024, 768, "screen", "dark"}) == true,
          "@media: prefers-color-scheme:dark matches dark context");
    check(evaluateMediaQuery("(prefers-color-scheme: dark)", {1024, 768, "screen", "light"}) == false,
          "@media: prefers-color-scheme:dark doesn't match light context");
    check(evaluateMediaQuery("(prefers-color-scheme: light)", {1024, 768, "screen", "light"}) == true,
          "@media: prefers-color-scheme:light matches light context");
    check(evaluateMediaQuery("(prefers-color-scheme: light)", {1024, 768, "screen"}) == true,
          "@media: default context is light");
    check(evaluateMediaQuery("(prefers-color-scheme: DARK)", {1024, 768, "screen", "dark"}) == true,
          "@media: prefers-color-scheme value is case-insensitive");
    check(evaluateMediaQuery("not (prefers-color-scheme: dark)", {1024, 768, "screen", "light"}) == true,
          "@media: not (prefers-color-scheme:dark) matches light");
    check(evaluateMediaQuery("screen and (prefers-color-scheme: dark) and (min-width: 500px)",
                             {1024, 768, "screen", "dark"}) == true,
          "@media: prefers-color-scheme combines with type and width");

    // prefers-reduced-motion
    MediaContext calm{1024, 768, "screen", "light", 1.0f, true};
    check(evaluateMediaQuery("(prefers-reduced-motion: reduce)", calm) == true,
          "@media: prefers-reduced-motion:reduce matches a viewer asking for less");
    check(evaluateMediaQuery("(prefers-reduced-motion: reduce)", {1024, 768, "screen"}) == false,
          "@media: prefers-reduced-motion:reduce does not match by default");
    check(evaluateMediaQuery("(prefers-reduced-motion: no-preference)", {1024, 768, "screen"}) == true,
          "@media: no-preference by default");
    check(evaluateMediaQuery("(prefers-reduced-motion)", calm) == true &&
          evaluateMediaQuery("(prefers-reduced-motion)", {1024, 768, "screen"}) == false,
          "@media: the boolean form is true only when asked for less");

    // prefers-contrast, forced-colors, prefers-reduced-transparency
    MediaContext plain{1024, 768, "screen"};
    MediaContext high = plain;
    high.contrast = "more";
    high.forcedColors = true;
    high.reducedTransparency = true;
    check(evaluateMediaQuery("(prefers-contrast: more)", high) && !evaluateMediaQuery("(prefers-contrast: more)", plain),
          "@media: prefers-contrast: more");
    check(evaluateMediaQuery("(prefers-contrast: no-preference)", plain) && evaluateMediaQuery("(prefers-contrast)", high) &&
          !evaluateMediaQuery("(prefers-contrast)", plain), "@media: prefers-contrast's other forms");
    check(evaluateMediaQuery("(forced-colors: active)", high) && evaluateMediaQuery("(forced-colors: none)", plain) &&
          evaluateMediaQuery("(forced-colors)", high) && !evaluateMediaQuery("(forced-colors)", plain),
          "@media: forced-colors");
    check(evaluateMediaQuery("(prefers-reduced-transparency: reduce)", high) &&
          evaluateMediaQuery("(prefers-reduced-transparency: no-preference)", plain),
          "@media: prefers-reduced-transparency");

    // resolution / device-pixel-ratio against MediaContext::resolution (dppx)
    MediaContext hidpi{1024, 768, "screen", "light", 2.0f};
    MediaContext lodpi{1024, 768, "screen", "light", 1.0f};
    check(evaluateMediaQuery("(resolution: 2dppx)", hidpi) == true,
          "@media: resolution:2dppx matches a 2x context");
    check(evaluateMediaQuery("(resolution: 2dppx)", lodpi) == false,
          "@media: resolution:2dppx does not match a 1x context");
    check(evaluateMediaQuery("(resolution: 2x)", hidpi) == true,
          "@media: the x unit is dppx");
    check(evaluateMediaQuery("(min-resolution: 192dpi)", hidpi) == true,
          "@media: min-resolution in dpi (96dpi = 1dppx)");
    check(evaluateMediaQuery("(min-resolution: 192dpi)", lodpi) == false,
          "@media: min-resolution:192dpi fails at 1x");
    check(evaluateMediaQuery("(max-resolution: 1.5dppx)", lodpi) == true,
          "@media: max-resolution matches below the bound");
    check(evaluateMediaQuery("(max-resolution: 1.5dppx)", hidpi) == false,
          "@media: max-resolution fails above the bound");
    check(evaluateMediaQuery("(-webkit-min-device-pixel-ratio: 2)", hidpi) == true,
          "@media: -webkit-min-device-pixel-ratio matches at 2x");
    check(evaluateMediaQuery("(-webkit-min-device-pixel-ratio: 2)", lodpi) == false,
          "@media: -webkit-min-device-pixel-ratio fails at 1x");
    check(evaluateMediaQuery("(-webkit-device-pixel-ratio: 1)", lodpi) == true,
          "@media: -webkit-device-pixel-ratio exact match");
    check(evaluateMediaQuery("(resolution >= 2dppx)", hidpi) == true,
          "@media: range syntax on resolution");
    check(evaluateMediaQuery("(resolution >= 2dppx)", lodpi) == false,
          "@media: range syntax on resolution fails at 1x");
    check(evaluateMediaQuery("(1dppx < resolution <= 2dppx)", hidpi) == true,
          "@media: chained range on resolution");
    check(evaluateMediaQuery("(resolution: 2dppx)", {1024, 768, "screen"}) == false,
          "@media: default context is 1dppx");
    check(evaluateMediaQuery("(min-resolution: 2dppx), (-webkit-min-device-pixel-ratio: 2)",
                             hidpi) == true,
          "@media: the usual retina query list matches at 2x");

    // Cascade-level: a dark context includes @media (prefers-color-scheme: dark) blocks
    auto schemeSheet = parse(
        "div { color: black; }\n"
        "@media (prefers-color-scheme: dark) { div { color: white; } }\n"
    );
    MediaContext darkCtx{1024, 768, "screen", "dark"};
    Cascade cascadeDark;
    cascadeDark.addStylesheet(schemeSheet, nullptr, &darkCtx);
    MockElement d3; d3.tag = "div";
    auto s3 = cascadeDark.resolve(d3);
    check(s3["color"] == "white", "@media: dark-scheme block applies in dark context");

    MediaContext lightCtx{1024, 768, "screen", "light"};
    Cascade cascadeLight;
    cascadeLight.addStylesheet(schemeSheet, nullptr, &lightCtx);
    MockElement d4; d4.tag = "div";
    auto s4 = cascadeLight.resolve(d4);
    check(s4["color"] == "black", "@media: dark-scheme block skipped in light context");
}

// var() substitution is bounded (128 KiB of output), each byte counted once:
// a 70 KB value reached through var() is within it, a 200 KB one is not.
static void testVarBudget() {
    printf("--- Cascade: var() substitution budget ---\n");
    auto run = [](size_t n) {
        const std::string big = "url(data:" + std::string(n, 'a') + ")";
        Cascade cascade;
        cascade.addStylesheet(parse("html { --bg: " + big + "; }\n"
                                    "div { background-image: var(--bg); }\n"));
        MockElement root; root.tag = "html";
        MockElement div; div.tag = "div";
        root.addChild(&div);
        auto rootStyle = cascade.resolve(root);
        auto divStyle = cascade.resolve(div, {}, &rootStyle);
        return std::make_pair(divStyle["background-image"], big);
    };
    auto [got70, want70] = run(70 * 1024);
    check(got70 == want70, "var(): a 70 KB value substitutes whole");
    auto [got200, want200] = run(200 * 1024);
    check(got200 != want200, "var(): a 200 KB value exceeds the substitution budget");

    // attr() repeated past 128 KB must fail invalid; under 128 KB still succeeds.
    {
        Cascade cascade;
        cascade.addStylesheet(parse("div { --big: attr(data-big) attr(data-big) attr(data-big) attr(data-big); "
                                    "--ok: attr(data-big) attr(data-big); }\n"));
        MockElement div; div.tag = "div";
        div.attrs["data-big"] = std::string(40 * 1024, 'x');
        auto st = cascade.resolve(div);
        check(sv(st, "--big").empty(),
              "attr(): repeated large attribute fails invalid past 128 KB budget");
        check(!sv(st, "--ok").empty() && sv(st, "--ok").size() > 80 * 1024,
              "attr(): repeated attribute under 128 KB still resolves");
    }

    // Un-foldable nested random() must hit the budget and fail invalid.
    {
        std::string expr = "random(1px, 2%, 1em)";
        for (int i = 0; i < 8; ++i) expr = "random(" + expr + ", " + expr + ", 1em)";
        Cascade cascade;
        cascade.addStylesheet(parse("div { --r: " + expr + "; }\n"));
        MockElement div; div.tag = "div";
        auto st = cascade.resolve(div);
        check(sv(st, "--r").empty(),
              "random(): un-foldable nested expansion fails invalid past 128 KB budget");
    }

    // env() repeated past 128 KB must also respect the budget.
    {
        std::string expr;
        for (int i = 0; i < 33000; ++i) expr += "env(safe-area-inset-top)";
        Cascade cascade;
        cascade.addStylesheet(parse("div { --e: " + expr + "; }\n"));
        MockElement div; div.tag = "div";
        auto st = cascade.resolve(div);
        check(sv(st, "--e").empty(),
              "env(): repeated env() fails invalid past 128 KB budget");
    }

    // Deep revert-layer chain must resolve iteratively without stack overflow.
    {
        std::string css = "@layer base { div { --k: ok; } }\n";
        for (int i = 0; i < 5000; ++i) {
            css += "@layer l" + std::to_string(i) + " { div { --k: revert-layer; } }\n";
        }
        Cascade cascade;
        cascade.addStylesheet(parse(css));
        MockElement div; div.tag = "div";
        auto st = cascade.resolve(div);
        check(sv(st, "--k") == "ok", "revert-layer: 5000-layer chain resolves without stack overflow");
    }
}

static void testCustomProperties() {
    printf("--- Cascade: CSS custom properties (var()) ---\n");

    // Basic var() usage
    Cascade cascade;
    cascade.addStylesheet(parse(
        ":root { --main-color: red; --spacing: 10px; }\n"
        "div { color: var(--main-color); margin-top: var(--spacing); }\n"
    ));
    // Simulate :root as the parent
    MockElement root; root.tag = "html";
    MockElement div; div.tag = "div";
    root.addChild(&div);
    // :root won't match "html" via :root pseudo (it matches parent()==null)
    // So set custom props directly via a rule that matches
    Cascade cascade2;
    cascade2.addStylesheet(parse(
        "html { --main-color: red; --spacing: 10px; }\n"
        "div { color: var(--main-color); margin-top: var(--spacing); }\n"
    ));
    auto rootStyle = cascade2.resolve(root);
    auto divStyle = cascade2.resolve(div, {}, &rootStyle);
    check(divStyle["color"] == "red", "var(): basic variable resolution");
    check(divStyle["margin-top"] == "10px", "var(): spacing variable resolution");

    // var() with fallback
    Cascade cascade3;
    cascade3.addStylesheet(parse(
        "div { color: var(--undefined, blue); }\n"
    ));
    MockElement d2; d2.tag = "div";
    auto s2 = cascade3.resolve(d2);
    check(s2["color"] == "blue", "var(): fallback when variable undefined");

    // Custom properties inherit
    Cascade cascade4;
    cascade4.addStylesheet(parse(
        "div { --theme: green; }\n"
        "span { color: var(--theme); }\n"
    ));
    MockElement parent; parent.tag = "div";
    MockElement child; child.tag = "span";
    parent.addChild(&child);
    auto ps = cascade4.resolve(parent);
    auto cs = cascade4.resolve(child, {}, &ps);
    check(cs["color"] == "green", "var(): custom properties inherit to children");

    // Nested var() in fallback
    Cascade cascade5;
    cascade5.addStylesheet(parse(
        "div { --fallback-color: purple; color: var(--missing, var(--fallback-color)); }\n"
    ));
    MockElement d3; d3.tag = "div";
    auto s3 = cascade5.resolve(d3);
    check(s3["color"] == "purple", "var(): nested var() in fallback");

    // Invalid-at-computed-value-time: a unitless number substituted into a
    // length property is not a valid <length>, so the property falls back to
    // its initial value (width → auto), NOT treated as pixels.
    Cascade cascade6;
    cascade6.addStylesheet(parse(
        "div { --unitless: 20; width: var(--unitless); }\n"
    ));
    MockElement d4; d4.tag = "div";
    auto s4 = cascade6.resolve(d4);
    check(sv(s4, "width") == "auto", "var(): IACVT unitless length → width auto");

    // An undefined variable with no fallback is the guaranteed-invalid value:
    // the declaration acts as `unset`, so an inherited property (color) takes
    // the parent's value and a non-inherited one (width) its initial value,
    // not the empty string the reference substituted to.
    Cascade cascadeU;
    cascadeU.addStylesheet(parse(
        "div { color: rgb(1, 2, 3); }\n"
        "span { color: var(--undefined); width: var(--undefined); }\n"
    ));
    MockElement uParent; uParent.tag = "div";
    MockElement uChild; uChild.tag = "span";
    uParent.addChild(&uChild);
    auto ups = cascadeU.resolve(uParent);
    auto ucs = cascadeU.resolve(uChild, {}, &ups);
    check(ucs["color"] == ups["color"], "var(): undefined, no fallback → color inherits");
    check(sv(ucs, "width") == "auto", "var(): undefined, no fallback → width initial");

    // A valid substituted length is kept as-is.
    Cascade cascade7;
    cascade7.addStylesheet(parse(
        "div { --w: 120px; width: var(--w); }\n"
    ));
    MockElement d5; d5.tag = "div";
    auto s5 = cascade7.resolve(d5);
    check(s5["width"] == "120px", "var(): valid length kept");
}

static void testPseudoElements() {
    printf("--- Cascade: pseudo-elements (::before/::after) ---\n");

    Cascade cascade;
    cascade.addStylesheet(parse(
        "div::before { content: \">> \"; color: red; }\n"
        "div::after { content: \" <<\"; color: blue; }\n"
        ".special::before { content: \"* \"; font-weight: bold; }\n"
    ));

    MockElement div; div.tag = "div";
    auto divStyle = cascade.resolve(div);

    // Resolve ::before pseudo-element
    auto beforeStyle = cascade.resolvePseudo(div, "before", divStyle);
    check(!beforeStyle.empty(), "::before: style resolved (not empty)");
    check(beforeStyle["content"] == "\">> \"", "::before: content = '>> '");
    check(beforeStyle["color"] == "red", "::before: color = red");

    // Resolve ::after pseudo-element
    auto afterStyle = cascade.resolvePseudo(div, "after", divStyle);
    check(afterStyle["content"] == "\" <<\"", "::after: content = ' <<'");
    check(afterStyle["color"] == "blue", "::after: color = blue");

    // .special::before
    MockElement special; special.tag = "div"; special.classes = "special";
    auto specialStyle = cascade.resolve(special);
    auto specialBefore = cascade.resolvePseudo(special, "before", specialStyle);
    // Should get .special::before rule, not div::before (specificity)
    check(specialBefore["content"] == "\"* \"", "::before: .special rule wins");
    check(specialBefore["font-weight"] == "bold", "::before: font-weight = bold");

    // Element without ::before rules
    MockElement span; span.tag = "span";
    auto spanStyle = cascade.resolve(span);
    auto spanBefore = cascade.resolvePseudo(span, "before", spanStyle);
    check(spanBefore.empty(), "::before: empty for element without pseudo rules");

    // Inheritance: pseudo-element inherits from originating element
    Cascade cascade2;
    cascade2.addStylesheet(parse(
        "div { color: green; }\n"
        "div::before { content: \"x\"; }\n"
    ));
    MockElement d2; d2.tag = "div";
    auto d2Style = cascade2.resolve(d2);
    auto d2Before = cascade2.resolvePseudo(d2, "before", d2Style);
    check(d2Before["color"] == "green", "::before: inherits color from element");

    // ::placeholder / ::selection — styled-box pseudos (no generated content).
    Cascade cascade3;
    cascade3.addStylesheet(parse(
        "input { color: black; }\n"
        "input::placeholder { color: rgb(200, 50, 50); opacity: 0.5; }\n"
        "input::selection { background-color: gold; color: navy; }\n"
        ".fancy::placeholder { color: teal; }\n"
    ));

    check(cascade3.hasPseudoElementRules("placeholder"),
          "::placeholder: rules bucketed by name");
    check(cascade3.hasPseudoElementRules("selection"),
          "::selection: rules bucketed by name");

    MockElement input; input.tag = "input";
    auto inputStyle = cascade3.resolve(input);
    // The pseudo-element rule must NOT leak onto the element itself.
    check(inputStyle["color"] == "black",
          "::placeholder: rule does not restyle the input element");
    check(inputStyle["background-color"] != "gold",
          "::selection: rule does not restyle the input element");

    auto phStyle = cascade3.resolvePseudo(input, "placeholder", inputStyle);
    check(!phStyle.empty(), "::placeholder: style resolves");
    check(phStyle["color"] == "rgb(200, 50, 50)", "::placeholder: color applies");
    check(phStyle["opacity"] == "0.5", "::placeholder: opacity applies");

    auto selStyle = cascade3.resolvePseudo(input, "selection", inputStyle);
    check(selStyle["background-color"] == "gold", "::selection: background-color applies");
    check(selStyle["color"] == "navy", "::selection: color applies");

    // Compound subject: .fancy::placeholder wins over input::placeholder
    MockElement fancy; fancy.tag = "input"; fancy.classes = "fancy";
    auto fancyStyle = cascade3.resolve(fancy);
    auto fancyPh = cascade3.resolvePseudo(fancy, "placeholder", fancyStyle);
    check(fancyPh["color"] == "teal", "::placeholder: class-scoped rule wins by specificity");

    // Unstyled element resolves empty (consumer falls back to its default paint)
    MockElement plain; plain.tag = "textarea";
    auto plainStyle = cascade3.resolve(plain);
    auto plainSel = cascade3.resolvePseudo(plain, "selection", plainStyle);
    check(plainSel.empty(), "::selection: empty for element without matching rules");

    // Selector parsing: ::placeholder / ::selection compile as pseudo-elements
    auto sel1 = parseSelector("input::placeholder");
    bool foundPh = false;
    for (auto& s : sel1.chain.entries[0].compound.simples)
        if (s.type == SimpleSelectorType::PseudoElement && s.value == "placeholder")
            foundPh = true;
    check(foundPh, "::placeholder: parses as PseudoElement simple selector");
    check(parseSelector("p::selection").chain.entries.size() == 1,
          "::selection: parses as single compound");

    // The four CSS 2.1 pseudo-elements also exist in the one-colon spelling,
    // which Selectors L3 §7 requires accepting. Real sheets still use it — the
    // three.js editor draws its outliner type dots with `.type:after`.
    for (const char* name : {"before", "after", "first-line", "first-letter"}) {
        auto legacy = parseSelector(std::string("p:") + name);
        auto& simples = legacy.chain.entries[0].compound.simples;
        bool found = false;
        for (auto& s : simples)
            if (s.type == SimpleSelectorType::PseudoElement && s.value == name)
                found = true;
        std::string label = std::string(":") + name + ": one colon parses as a pseudo-element";
        check(found, label.c_str());
    }
    // ...and a rule written that way must actually generate content.
    Cascade cascade4;
    cascade4.addStylesheet(parse(".type:after { content: '●'; color: #ddd; }\n"));
    check(cascade4.hasPseudoElementRules("after"),
          ":after: one-colon rule buckets as an ::after rule");
    MockElement dot; dot.tag = "span"; dot.classes = "type";
    auto dotStyle = cascade4.resolve(dot);
    auto dotAfter = cascade4.resolvePseudo(dot, "after", dotStyle);
    check(!dotAfter.empty(), ":after: one-colon rule resolves for a matching element");
    check(dotAfter["color"] == "#ddd", ":after: one-colon rule carries its declarations");
    // Specificity is a pseudo-*element*'s (a type, not a class), regardless of
    // how many colons it was written with.
    check(parseSelector("p:after").specificity == parseSelector("p::after").specificity,
          ":after: one colon and two have the same specificity");
}

static void testUserAgentStylesheet() {
    printf("--- Cascade: user-agent default stylesheet ---\n");

    auto& uaSheet = defaultUserAgentStylesheet();
    check(!uaSheet.rules.empty(), "UA stylesheet has rules");

    Cascade cascade;
    cascade.addStylesheet(uaSheet);

    // h1 should be block + bold + 32px
    MockElement h1; h1.tag = "h1";
    auto h1Style = cascade.resolve(h1);
    check(h1Style["display"] == "block", "UA: h1 display = block");
    check(h1Style["font-weight"] == "bold", "UA: h1 font-weight = bold");
    check(h1Style["font-size"] == "32px", "UA: h1 font-size = 32px");

    // p should be block with margins
    MockElement p; p.tag = "p";
    auto pStyle = cascade.resolve(p);
    check(pStyle["display"] == "block", "UA: p display = block");
    check(pStyle["margin-top"] == "16px", "UA: p margin-top = 16px");

    // span should remain inline (no UA rule)
    MockElement span; span.tag = "span";
    auto spanStyle = cascade.resolve(span);
    check(sv(spanStyle, "display") == "inline", "UA: span display = inline (default)");

    // strong should be bold
    MockElement strong; strong.tag = "strong";
    auto strongStyle = cascade.resolve(strong);
    check(strongStyle["font-weight"] == "bold", "UA: strong font-weight = bold");

    // a link should be blue with underline, and an a that is none as its parent
    struct Anchor : MockElement {
        bool link = true;
        bool isLink() const override { return link; }
    } a;
    a.tag = "a";
    auto aStyle = cascade.resolve(a);
    check(aStyle["color"] == "blue", "UA: a color = blue");
    check(aStyle["text-decoration"] == "underline", "UA: a text-decoration = underline");
    a.link = false;
    aStyle = cascade.resolve(a);
    check(sv(aStyle, "color") == "black" && sv(aStyle, "text-decoration") != "underline" && sv(aStyle, "cursor") == "auto", "UA: an a without href is no link");

    // head should be display:none
    MockElement head; head.tag = "head";
    auto headStyle = cascade.resolve(head);
    check(headStyle["display"] == "none", "UA: head display = none");

    // Author styles override UA
    cascade.addStylesheet(parse("h1 { font-size: 48px; }"));
    auto h1Custom = cascade.resolve(h1);
    check(h1Custom["font-size"] == "48px", "UA: author overrides UA font-size");
    check(h1Custom["font-weight"] == "bold", "UA: UA bold preserved when not overridden");
}

static void testClear() {
    printf("--- Cascade: clear ---\n");
    Cascade cascade;
    cascade.addStylesheet(parse("div { color: red; }"));
    MockElement e; e.tag = "div";
    check(cascade.resolve(e)["color"] == "red", "cascade: before clear, color is red");
    cascade.clear();
    check(sv(cascade.resolve(e), "color") == "black", "cascade: after clear, color is initial");
}

static void testRevertKeyword() {
    printf("--- Cascade: revert keyword ---\n");

    // UA stylesheet sets h1 { display: block; font-weight: bold; font-size: 2em; }
    // Author stylesheet overrides with h1 { display: revert; font-weight: revert; }
    // revert should roll back to the UA value

    Cascade cascade;
    cascade.addStylesheet(defaultUserAgentStylesheet(), nullptr, nullptr, Origin::UserAgent);
    cascade.addStylesheet(parse(
        "h1 { display: flex; font-weight: normal; }\n"
        "h1.reverted { display: revert; font-weight: revert; }\n"
    ));

    // Without revert: author style wins
    MockElement h1; h1.tag = "h1";
    auto style1 = cascade.resolve(h1);
    check(style1["display"] == "flex", "revert: author display=flex without revert");
    check(style1["font-weight"] == "normal", "revert: author font-weight=normal without revert");

    // With revert: falls back to UA values
    MockElement h1r; h1r.tag = "h1"; h1r.classes = "reverted";
    auto style2 = cascade.resolve(h1r);
    check(style2["display"] == "block", "revert: display reverts to UA block");
    check(style2["font-weight"] == "bold", "revert: font-weight reverts to UA bold");

    // revert on a property with no UA value → initial value
    Cascade cascade2;
    cascade2.addStylesheet(defaultUserAgentStylesheet(), nullptr, nullptr, Origin::UserAgent);
    cascade2.addStylesheet(parse("span { color: red; }\nspan.rev { color: revert; }"));

    MockElement span; span.tag = "span"; span.classes = "rev";
    auto style3 = cascade2.resolve(span);
    // UA doesn't set color on span, so revert → initial (black)
    check(style3["color"] == "black", "revert: color reverts to initial when no UA value");
}

static void testAllProperty() {
    printf("--- Cascade: all ---\n");
    const char* page = "b { color: red; cursor: pointer; border: 2px solid; padding: 6px; transition: color 1s; "
                       "direction: rtl; unicode-bidi: embed; --x: 1; display: block; writing-mode: vertical-rl }";
    MockElement parent; parent.tag = "div";
    MockElement b; b.tag = "b"; b.classes = "k"; b.parentElem = &parent;
    const auto resolved = [&](const std::string& author, const std::string& inlined = {}) {
        Cascade c;
        c.addStylesheet(parse(page), nullptr, nullptr, Origin::UserAgent);
        c.addStylesheet(parse("div { color: green; width: 9px } " + author));
        const auto up = c.resolve(parent);
        return c.resolve(b, inlined, &up);
    };
    auto s = resolved("", "all: unset");
    check(s["color"] == "green" && sv(s, "cursor") == "auto" && sv(s, "border-top-style") == "none" && sv(s, "padding-left") == "0" &&
              sv(s, "transition") == "none" && sv(s, "display") == "inline" && sv(s, "width") == "auto", "all: unset");
    check(s["direction"] == "rtl" && s["unicode-bidi"] == "embed" && s["--x"] == "1", "all: leaves direction, unicode-bidi and custom properties");
    s = resolved(".k { all: initial }");
    check(sv(s, "color") == "black" && sv(s, "padding-left") == "0", "all: initial does not inherit");
    s = resolved(".k { all: inherit }");
    check(s["color"] == "green" && s["width"] == "9px" && sv(s, "padding-left") == "0", "all: inherit takes what is not inherited too");
    s = resolved(".k { color: blue; padding: 1px; width: 3px; all: revert }");
    check(s["color"] == "red" && s["padding-left"] == "6px" && sv(s, "width") == "auto", "all: revert goes back to the browser's own");
    s = resolved("b { color: blue } .k { all: revert-rule }");
    check(s["color"] == "blue" && s["padding-left"] == "6px", "all: revert-rule goes back one rule");
    s = resolved(".k { width: 3px; all: unset; display: flex; height: 4px } b { margin-top: 5px }");
    check(sv(s, "width") == "auto" && s["display"] == "flex" && s["height"] == "4px" && sv(s, "margin-top") == "0", "all: in the cascade's order");
    s = resolved(".k { color: blue !important; all: unset }");
    check(s["color"] == "blue", "all: not over an important one");
    s = resolved(".k { color: blue; all: unset !important }", "color: pink");
    check(s["color"] == "green", "all: important over the style attribute");
    s = resolved(".k { all: var(--none, initial) }");
    check(sv(s, "color") == "black", "all: by a var()");
    s = resolved(".k { all: none }");
    check(s["color"] == "red" && checkDeclaration("all", "none") == DeclarationProblem::BadValue &&
              checkDeclaration("all", "unset") == DeclarationProblem::None, "all: takes the wide keywords alone");
    s = resolved(".k { all: unset; margin-inline-start: 7px }");
    check(s["margin-right"] == "7px", "all: the writing mode is taken back too");

    Cascade c;
    c.addStylesheet(parse("b { color: red } b::before { content: 'x'; padding: 3px } .k { all: unset } .k::before { all: unset; content: 'y' }"));
    const auto style = c.resolve(b);
    auto before = c.resolvePseudo(b, "before", style);
    check(before["content"].find('y') != std::string::npos && before["padding-left"] == "0", "all: on a pseudo-element");
    const auto why = c.explain(b, "color", "", style, nullptr);
    check(why.size() == 2 && why[0].property == "all" && why[0].gives == "unset" && why[1].lost == "specificity", "all: explained");

    // Nothing the default sheet sets is left standing.
    std::string left;
    const auto all = expandShorthand("all", "unset");
    for (const auto& rule : defaultUserAgentStylesheet().rules)
        for (const auto& d : rule.declarations)
            for (const auto& e : expandShorthand(d.property, d.value))
                if (e.property != "direction" && e.property != "unicode-bidi" &&
                    std::none_of(all.begin(), all.end(), [&](const ExpandedDecl& a) { return a.property == e.property; }))
                    left += e.property + " ";
    check(left.empty(), ("all: covers the default sheet " + left).c_str());
}

static void testImportResolver() {
    printf("--- Cascade: @import basic resolution ---\n");
    Cascade cascade;
    cascade.setImportResolver([](const std::string& url) -> std::string {
        if (url == "base.css") return "div { color: blue; }";
        return "";
    });
    cascade.addStylesheet(parse("@import \"base.css\";\nspan { color: red; }"));

    MockElement div; div.tag = "div";
    check(cascade.resolve(div)["color"] == "blue", "import: div gets color from imported sheet");

    MockElement span; span.tag = "span";
    check(cascade.resolve(span)["color"] == "red", "import: span gets color from main sheet");
}

static void testImportCaching() {
    printf("--- Cascade: @import caching (each URL resolved once) ---\n");
    int resolveCount = 0;
    Cascade cascade;
    cascade.setImportResolver([&](const std::string& url) -> std::string {
        resolveCount++;
        if (url == "base.css") return "div { color: blue; }";
        return "";
    });
    // Import the same URL from two different stylesheets
    cascade.addStylesheet(parse("@import \"base.css\";"));
    cascade.addStylesheet(parse("@import \"base.css\";"));
    check(resolveCount == 1, "import: resolver called only once for same URL");
}

static void testImportNestedImports() {
    printf("--- Cascade: nested @import ---\n");
    Cascade cascade;
    cascade.setImportResolver([](const std::string& url) -> std::string {
        if (url == "a.css") return "@import \"b.css\";\ndiv { color: green; }";
        if (url == "b.css") return "div { font-size: 18px; }";
        return "";
    });
    cascade.addStylesheet(parse("@import \"a.css\";"));

    MockElement div; div.tag = "div";
    auto style = cascade.resolve(div);
    check(style["color"] == "green", "nested import: color from a.css");
    check(style["font-size"] == "18px", "nested import: font-size from b.css");
}

// A sheet's relative URLs resolve against the sheet: nested @imports go to the
// base-aware resolver with the importing sheet's base, and each @font-face
// rule carries the base of the sheet that declared it.
static void testImportAndFontFaceBase() {
    printf("--- Cascade: @import / @font-face resolve against their sheet ---\n");
    Cascade cascade;
    std::vector<std::pair<std::string, std::string>> asked;  // (base, url)
    cascade.setImportResolver([&](const std::string& url, const std::string& base,
                                  std::string& importedBase) -> std::string {
        asked.push_back({base, url});
        if (base == "/ui" && url == "css/a.css") {
            importedBase = "/ui/css";
            return "@import \"b.css\";\n"
                   "@font-face { font-family: A; src: url(\"../fonts/a.ttf\"); }";
        }
        if (base == "/ui/css" && url == "b.css") {
            importedBase = "/ui/css";
            return "@font-face { font-family: B; font-weight: 700; src: url(b.ttf); }";
        }
        return "";
    });
    Stylesheet sheet = parse("@import \"css/a.css\";\n"
                             "@font-face { font-family: Top; src: url(top.ttf); }");
    sheet.baseUrl = "/ui";
    cascade.addStylesheet(sheet);
    // A sheet with no base (an inline <style>): its rules have none either.
    cascade.addStylesheet(parse("@font-face { font-family: Inline; src: url(i.ttf); }"));

    check(asked.size() == 2 && asked[0].first == "/ui" && asked[1].first == "/ui/css",
          "base-aware import: each @import is resolved against the importing sheet");
    auto& ff = cascade.fontFaces();
    auto baseOf = [&](const char* family) -> std::string {
        for (auto& f : ff) if (f.family == family) return f.baseUrl;
        return "<missing>";
    };
    check(baseOf("A") == "/ui/css", "font-face from an imported sheet carries its base");
    check(baseOf("B") == "/ui/css", "font-face from a nested import carries its base");
    check(baseOf("Top") == "/ui", "font-face from the linked sheet carries its base");
    check(baseOf("Inline").empty(), "font-face from a base-less sheet has none");
    for (auto& f : ff)
        if (f.family == "B") check(f.weight == 700 && f.src == "b.ttf", "font-face B parsed");
}

// `font: inherit` takes every font longhand from the parent.
static void testFontShorthandInherit() {
    printf("--- Cascade: font: inherit ---\n");
    Cascade cascade;
    cascade.addStylesheet(parse("button { font-family: system-ui; font-size: 13.333px; }"),
                          nullptr, nullptr, Origin::UserAgent);
    cascade.addStylesheet(parse(".p { font: 600 20px/30px Inter, sans-serif; }"
                                "button { font: inherit; }"));
    MockElement p; p.tag = "div"; p.classes = "p";
    MockElement b; b.tag = "button"; b.parentElem = &p;
    auto ps = cascade.resolve(p);
    auto bs = cascade.resolve(b, {}, &ps);
    check(bs["font-family"] == ps["font-family"], "font: inherit takes the parent's family");
    check(bs["font-size"] == "20px", "font: inherit takes the parent's size");
    check(bs["font-weight"] == ps["font-weight"], "font: inherit takes the parent's weight");
    check(bs["line-height"] == ps["line-height"], "font: inherit takes the parent's line-height");
}

static void testImportSourceOrder() {
    printf("--- Cascade: @import source order (imported rules come first) ---\n");
    Cascade cascade;
    cascade.setImportResolver([](const std::string& url) -> std::string {
        if (url == "base.css") return "div { color: blue; }";
        return "";
    });
    // Main sheet overrides imported sheet at same specificity
    cascade.addStylesheet(parse("@import \"base.css\";\ndiv { color: red; }"));

    MockElement div; div.tag = "div";
    check(cascade.resolve(div)["color"] == "red", "import source order: main sheet wins over import");
}

static void testImportLayers() {
    printf("--- Cascade: @import layer / layer(name) ---\n");
    MockElement div; div.tag = "div"; div.elemId = "d";
    // A bare `layer` puts the import in an anonymous layer, which loses to
    // unlayered rules even with higher specificity (it was imported unlayered).
    Cascade anon;
    anon.setImportResolver([](const std::string& url) -> std::string {
        return url == "a.css" ? "div#d { color: red; }" : "";
    });
    anon.addStylesheet(parse("@import \"a.css\" layer;\ndiv { color: blue; }"));
    check(anon.resolve(div)["color"] == "blue", "import layer: anonymous layer loses to unlayered");
    check(parse("@import \"a.css\" layer;").imports.at(0).layered, "import layer: parsed as layered");
    check(!parse("@import \"a.css\";").imports.at(0).layered, "plain import: not layered");

    // The imported sheet's own layers nest under the import's: `@layer b`
    // inside layer(a) is a.b, which a later top-level layer outranks and
    // which the import's unlayered rules (layer a proper) beat.
    Cascade nested;
    nested.setImportResolver([](const std::string& url) -> std::string {
        if (url == "a.css") return "@layer b { div#d { color: red; width: 1px; } }\n"
                                   "div { width: 2px; }";
        return "";
    });
    nested.addStylesheet(parse(
        "@layer a, top;\n"
        "@import \"a.css\" layer(a);\n"
        "@layer top { div { color: green; } }"));
    auto s = nested.resolve(div);
    check(s["color"] == "green", "import layer(a): nested @layer b ranks as a.b, below top");
    check(s["width"] == "2px", "import layer(a): rules directly in a beat a.b");
}

static void testAnonymousLayers() {
    printf("--- Cascade: each anonymous @layer is its own layer ---\n");
    MockElement div; div.tag = "div"; div.elemId = "d";
    // Two anonymous layers: the later one outranks the earlier whatever the
    // specificity. (Shared as one layer, the id selector would win.)
    auto color = [&](const char* css) {
        Cascade c;
        c.addStylesheet(parse(css));
        return c.resolve(div)["color"];
    };
    check(color("@layer { div#d { color: red; } }\n@layer { div { color: blue; } }") == "blue",
          "anonymous layers: the later block is a later layer");
    check(color("@layer { div#d { color: red; } }\n@layer x { div { color: blue; } }") == "blue",
          "anonymous layer: ranks by declaration among named layers");
    check(color("@layer x { div#d { color: red; } }\n@layer { div { color: blue; } }") == "blue",
          "anonymous layer after a named one outranks it");
    check(color("@layer { @layer b { div#d { color: red; } } }\n"
                "@layer { @layer b { div { color: blue; } } }") == "blue",
          "anonymous layers: same-named sublayers stay distinct");
    check(color("@layer { div { color: blue; } }\ndiv { color: green; }") == "green",
          "anonymous layer loses to unlayered");

    // Across sheets: each sheet's anonymous layer is its own.
    Cascade two;
    two.addStylesheet(parse("@layer { div#d { color: red; } }"));
    two.addStylesheet(parse("@layer { div { color: blue; } }"));
    check(two.resolve(div)["color"] == "blue", "anonymous layers in two sheets are distinct");

    // Two anonymous import layers.
    Cascade imp;
    imp.setImportResolver([](const std::string& url) -> std::string {
        if (url == "a.css") return "div#d { color: red; }";
        if (url == "b.css") return "div { color: blue; }";
        return "";
    });
    imp.addStylesheet(parse("@import \"a.css\" layer;\n@import \"b.css\" layer;"));
    check(imp.resolve(div)["color"] == "blue", "anonymous import layers are distinct");

    Stylesheet s = parse("@layer { a { color: red; } }\n@layer { b { color: red; } }");
    check(s.layerBlocks.size() == 2 && s.layerBlocks[0].name != s.layerBlocks[1].name,
          "anonymous layers: distinct names in the parsed sheet");
}

static void testImportWithMediaCondition() {
    printf("--- Cascade: @import with media condition ---\n");
    Cascade cascade;
    cascade.setImportResolver([](const std::string& url) -> std::string {
        if (url == "wide.css") return "div { width: 500px; }";
        return "";
    });
    MediaContext narrow{400, 800, "screen"};
    cascade.addStylesheet(parse("@import \"wide.css\" (min-width: 600px);"),
                          nullptr, &narrow);

    MockElement div; div.tag = "div";
    auto style = cascade.resolve(div);
    // Media condition not met (400 < 600), so import should be skipped
    check(style.find("width") == style.end() || style["width"] != "500px",
          "import: media condition filters import when not matched");

    // Now with wide viewport
    Cascade cascade2;
    cascade2.setImportResolver([](const std::string& url) -> std::string {
        if (url == "wide.css") return "div { width: 500px; }";
        return "";
    });
    MediaContext wide{800, 600, "screen"};
    cascade2.addStylesheet(parse("@import \"wide.css\" (min-width: 600px);"),
                           nullptr, &wide);
    auto style2 = cascade2.resolve(div);
    check(style2["width"] == "500px", "import: media condition allows import when matched");
}

static void testImportWithLayer() {
    printf("--- Cascade: @import with layer ---\n");
    Cascade cascade;
    cascade.setImportResolver([](const std::string& url) -> std::string {
        if (url == "base.css") return "div { color: blue; }";
        return "";
    });
    // Import into a layer; unlayered rules should win over layered ones
    cascade.addStylesheet(parse(
        "@layer base;\n"
        "@import \"base.css\" layer(base);\n"
        "div { color: red; }\n"
    ));

    MockElement div; div.tag = "div";
    check(cascade.resolve(div)["color"] == "red",
          "import layer: unlayered rule wins over layered import");
}

static void testTableSpanAttributes() {
    printf("--- Cascade: table span attributes surfaced ---\n");
    Cascade cascade;

    MockElement td; td.tag = "td";
    td.attrs["colspan"] = "3";
    td.attrs["rowspan"] = "2";
    auto tdStyle = cascade.resolve(td);
    check(tdStyle["colspan"] == "3", "cascade: td colspan attribute surfaced");
    check(tdStyle["rowspan"] == "2", "cascade: td rowspan attribute surfaced");

    MockElement th; th.tag = "TH"; // tag match is case-insensitive
    th.attrs["colspan"] = "2";
    auto thStyle = cascade.resolve(th);
    check(thStyle["colspan"] == "2", "cascade: TH colspan surfaced (case-insensitive tag)");

    MockElement col; col.tag = "col";
    col.attrs["span"] = "4";
    auto colStyle = cascade.resolve(col);
    check(colStyle["span"] == "4", "cascade: col span attribute surfaced");

    MockElement div; div.tag = "div";
    div.attrs["colspan"] = "5";
    auto divStyle = cascade.resolve(div);
    check(divStyle.find("colspan") == divStyle.end(),
          "cascade: colspan not surfaced on non-cell elements");

    MockElement bad; bad.tag = "td";
    bad.attrs["colspan"] = "abc";
    auto badStyle = cascade.resolve(bad);
    check(badStyle.find("colspan") == badStyle.end(),
          "cascade: non-numeric colspan ignored");

    MockElement zero; zero.tag = "td";
    zero.attrs["colspan"] = "0";
    auto zeroStyle = cascade.resolve(zero);
    check(zeroStyle.find("colspan") == zeroStyle.end(),
          "cascade: colspan below 1 ignored");
}

static void testOutOfFlowBlockification() {
    printf("--- Cascade: out-of-flow blockification ---\n");
    Cascade cascade;
    cascade.addStylesheet(parse(
        ".abs { position: absolute; }\n"
        ".fixed { position: fixed; }\n"
        ".rel { position: relative; }\n"
        ".sticky { position: sticky; }\n"
        ".fl { float: left; }\n"
        ".fr { float: right; }\n"
        ".fs { float: inline-start; }\n"
        ".fnone { float: none; }\n"
        ".absib { position: absolute; display: inline-block; }\n"
        ".absif { position: absolute; display: inline-flex; }\n"
        ".absit { position: absolute; display: inline-table; }\n"
        ".absig { position: absolute; display: inline-grid; }\n"
        ".absnone { position: absolute; display: none; }\n"
        ".abscontents { position: absolute; display: contents; }\n"
        ".absblock { position: absolute; display: block; }\n"
    ));

    // The bug this guards: an abspos <span> that kept display:inline was laid
    // out by the inline path, where width/height do not apply, so every
    // absolutely-positioned bar fill collapsed to a zero-size box.
    MockElement abs; abs.tag = "span"; abs.classes = "abs";
    check(sv(cascade.resolve(abs), "display") == "block",
          "cascade: position:absolute span blockified to block");
    MockElement fx; fx.tag = "span"; fx.classes = "fixed";
    check(sv(cascade.resolve(fx), "display") == "block",
          "cascade: position:fixed span blockified to block");

    MockElement fl; fl.tag = "span"; fl.classes = "fl";
    check(sv(cascade.resolve(fl), "display") == "block",
          "cascade: float:left span blockified to block");
    MockElement fr; fr.tag = "span"; fr.classes = "fr";
    check(sv(cascade.resolve(fr), "display") == "block",
          "cascade: float:right span blockified to block");
    MockElement fs; fs.tag = "span"; fs.classes = "fs";
    check(sv(cascade.resolve(fs), "display") == "block",
          "cascade: float:inline-start span blockified to block");

    // In-flow positioning schemes and float:none leave display alone.
    MockElement rel; rel.tag = "span"; rel.classes = "rel";
    check(sv(cascade.resolve(rel), "display") == "inline",
          "cascade: position:relative span stays inline");
    MockElement st; st.tag = "span"; st.classes = "sticky";
    check(sv(cascade.resolve(st), "display") == "inline",
          "cascade: position:sticky span stays inline");
    MockElement fn; fn.tag = "span"; fn.classes = "fnone";
    check(sv(cascade.resolve(fn), "display") == "inline",
          "cascade: float:none span stays inline");

    // Every inline-level value maps to its block-level equivalent.
    MockElement aib; aib.tag = "span"; aib.classes = "absib";
    check(sv(cascade.resolve(aib), "display") == "block",
          "cascade: abspos inline-block blockified to block");
    MockElement aif; aif.tag = "span"; aif.classes = "absif";
    check(sv(cascade.resolve(aif), "display") == "flex",
          "cascade: abspos inline-flex blockified to flex");
    MockElement ait; ait.tag = "span"; ait.classes = "absit";
    check(sv(cascade.resolve(ait), "display") == "table",
          "cascade: abspos inline-table blockified to table");
    MockElement aig; aig.tag = "span"; aig.classes = "absig";
    check(sv(cascade.resolve(aig), "display") == "grid",
          "cascade: abspos inline-grid blockified to grid");

    // none/contents are never transformed; block-level values pass through.
    MockElement an; an.tag = "span"; an.classes = "absnone";
    check(sv(cascade.resolve(an), "display") == "none",
          "cascade: abspos display:none not blockified");
    MockElement ac; ac.tag = "span"; ac.classes = "abscontents";
    check(sv(cascade.resolve(ac), "display") == "contents",
          "cascade: abspos display:contents not blockified");
    MockElement ab; ab.tag = "span"; ab.classes = "absblock";
    check(sv(cascade.resolve(ab), "display") == "block",
          "cascade: abspos display:block unchanged");

    // ::before / ::after are blockified the same way, with the originating
    // element as their parent: a positioned `content: ''` rule (a divider
    // line, a badge dot) otherwise kept display:inline and painted nothing.
    Cascade pc;
    pc.addStylesheet(parse(
        ".g::after { content: ''; position: absolute; width: 1px; }\n"
        ".i::after { content: ''; }\n"
        ".fx { display: flex; }\n"
        ".fx::before { content: 'x'; }\n"
    ));
    MockElement pg; pg.tag = "div"; pg.classes = "g";
    check(sv(pc.resolvePseudo(pg, "after", pc.resolve(pg)), "display") == "block",
          "cascade: abspos ::after blockified to block");
    MockElement pi; pi.tag = "div"; pi.classes = "i";
    check(sv(pc.resolvePseudo(pi, "after", pc.resolve(pi)), "display") == "inline",
          "cascade: in-flow ::after stays inline");
    MockElement pf; pf.tag = "div"; pf.classes = "fx";
    check(sv(pc.resolvePseudo(pf, "before", pc.resolve(pf)), "display") == "block",
          "cascade: ::before of a flex container is a flex item, blockified");

    // var() in a pseudo's declarations resolves against the originating
    // element's custom properties and its own, shorthands included.
    Cascade vc;
    vc.addStylesheet(parse(
        ".v { --rule: red; }\n"
        ".v::after { content: ''; --w: 2px; background: var(--rule); width: var(--w); border-left: var(--w) solid var(--rule); }\n"
    ));
    MockElement pv; pv.tag = "div"; pv.classes = "v";
    auto pvs = vc.resolvePseudo(pv, "after", vc.resolve(pv));
    check(sv(pvs, "background-color") == "red", "cascade: ::after background: var() resolved");
    check(sv(pvs, "width") == "2px", "cascade: ::after uses its own custom property");
    check(sv(pvs, "border-left-width") == "2px" && sv(pvs, "border-left-color") == "red",
          "cascade: ::after shorthand with var() substitutes before expanding");

    // A standalone element resolved with a null parentStyle must NOT be
    // treated as the root: nullptr also means "style this detached subtree".
    MockElement plain; plain.tag = "span";
    check(sv(cascade.resolve(plain), "display") == "inline",
          "cascade: null parentStyle alone does not blockify");
}

static void testBlockification() {
    printf("--- Cascade: flex/grid item blockification ---\n");
    Cascade cascade;
    cascade.addStylesheet(parse(
        ".flex { display: flex; }\n"
        ".iflex { display: inline-flex; }\n"
        ".grid { display: grid; }\n"
        ".ib { display: inline-block; }\n"
        ".it { display: inline-table; }\n"
        ".childiflex { display: inline-flex; }\n"
        ".childigrid { display: inline-grid; }\n"
        ".none { display: none; }\n"
        ".contents { display: contents; }\n"
    ));

    MockElement flexParent; flexParent.tag = "div"; flexParent.classes = "flex";
    auto flexStyle = cascade.resolve(flexParent);

    // Default inline (no display declaration) blockifies to block
    MockElement span; span.tag = "span";
    auto s = cascade.resolve(span, {}, &flexStyle);
    check(sv(s, "display") == "block", "cascade: inline flex item blockified to block");

    MockElement ib; ib.tag = "span"; ib.classes = "ib";
    check(sv(cascade.resolve(ib, {}, &flexStyle), "display") == "block",
          "cascade: inline-block flex item blockified to block");

    MockElement it; it.tag = "span"; it.classes = "it";
    check(sv(cascade.resolve(it, {}, &flexStyle), "display") == "table",
          "cascade: inline-table flex item blockified to table");

    MockElement cif; cif.tag = "span"; cif.classes = "childiflex";
    check(sv(cascade.resolve(cif, {}, &flexStyle), "display") == "flex",
          "cascade: inline-flex flex item blockified to flex");
    MockElement cig; cig.tag = "span"; cig.classes = "childigrid";
    check(sv(cascade.resolve(cig, {}, &flexStyle), "display") == "grid",
          "cascade: inline-grid flex item blockified to grid");

    MockElement none; none.tag = "span"; none.classes = "none";
    check(sv(cascade.resolve(none, {}, &flexStyle), "display") == "none",
          "cascade: display:none flex child not blockified");
    MockElement cont; cont.tag = "span"; cont.classes = "contents";
    check(sv(cascade.resolve(cont, {}, &flexStyle), "display") == "contents",
          "cascade: display:contents flex child not blockified");

    MockElement blk; blk.tag = "div";
    check(sv(cascade.resolve(blk, {}, &flexStyle), "display") == "block",
          "cascade: block flex item stays block");

    // Grid and inline-flex containers blockify their items too
    MockElement gridParent; gridParent.tag = "div"; gridParent.classes = "grid";
    auto gridStyle = cascade.resolve(gridParent);
    MockElement gchild; gchild.tag = "span";
    check(sv(cascade.resolve(gchild, {}, &gridStyle), "display") == "block",
          "cascade: inline grid item blockified to block");

    MockElement iflexParent; iflexParent.tag = "div"; iflexParent.classes = "iflex";
    auto iflexStyle = cascade.resolve(iflexParent);
    MockElement ichild; ichild.tag = "span";
    check(sv(cascade.resolve(ichild, {}, &iflexStyle), "display") == "block",
          "cascade: item of inline-flex container blockified to block");

    // Children of a non-flex/grid parent keep inline display
    MockElement blockParent; blockParent.tag = "div";
    auto blockStyle = cascade.resolve(blockParent);
    MockElement bchild; bchild.tag = "span";
    check(sv(cascade.resolve(bchild, {}, &blockStyle), "display") == "inline",
          "cascade: child of block parent stays inline");
}

static void testMonospaceDefaultFontSize() {
    printf("--- Cascade: monospace default font-size quirk ---\n");
    Cascade cascade;
    cascade.addStylesheet(parse(
        "body { font-family: monospace; }\n"
        ".mono14 { font-size: 14px; }\n"
        ".sans { font-family: sans-serif; }\n"
        ".stack { font-family: Menlo, monospace; }\n"));

    MockElement html; html.tag = "html";
    MockElement body; body.tag = "body";
    MockElement pre14; pre14.tag = "pre"; pre14.classes = "mono14";
    MockElement mono; mono.tag = "span";
    MockElement sans; sans.tag = "span"; sans.classes = "sans";
    MockElement stack; stack.tag = "span"; stack.classes = "stack";
    html.addChild(&body);
    body.addChild(&pre14);
    body.addChild(&mono);
    body.addChild(&sans);
    body.addChild(&stack);

    auto htmlStyle = cascade.resolve(html);
    check(sv(htmlStyle, "font-size") == "16px", "cascade: default medium = 16px");
    auto bodyStyle = cascade.resolve(body, {}, &htmlStyle);
    check(sv(bodyStyle, "font-size") == "13px", "cascade: monospace body medium = 13px");
    check(sv(cascade.resolve(pre14, {}, &bodyStyle), "font-size") == "14px",
          "cascade: explicit px overrides the monospace quirk");
    check(sv(cascade.resolve(mono, {}, &bodyStyle), "font-size") == "13px",
          "cascade: monospace child keeps 13px");
    check(sv(cascade.resolve(sans, {}, &bodyStyle), "font-size") == "16px",
          "cascade: sans child of monospace re-expands to 16px (keyword inherits)");
    check(sv(cascade.resolve(stack, {}, &bodyStyle), "font-size") == "16px",
          "cascade: 'Menlo, monospace' stack does not trigger the quirk");
}

static void testInlineLogicalDirection() {
    printf("--- Cascade: inline logical properties resolve per direction ---\n");
    Cascade cascade;
    cascade.addStylesheet(parse(
        ".flow { margin-inline-start: 40px; margin-inline-end: 8px;"
        "        padding-inline-start: 3px; inset-inline-start: 20px;"
        "        border-inline-start-width: 5px; }\n"));

    // ltr: inline-start = left, inline-end = right.
    MockElement ltr; ltr.tag = "div"; ltr.classes = "flow";
    auto sLtr = cascade.resolve(ltr, "direction: ltr");
    check(sv(sLtr, "margin-left") == "40px", "ltr: margin-inline-start -> margin-left");
    check(sv(sLtr, "margin-right") == "8px", "ltr: margin-inline-end -> margin-right");
    check(sv(sLtr, "padding-left") == "3px", "ltr: padding-inline-start -> padding-left");
    check(sv(sLtr, "left") == "20px", "ltr: inset-inline-start -> left");
    check(sv(sLtr, "border-left-width") == "5px", "ltr: border-inline-start-width -> border-left-width");
    check(sv(sLtr, "margin-inline-start") == "0", "ltr: logical key removed after mapping");

    // rtl: inline-start = right, inline-end = left.
    MockElement rtl; rtl.tag = "div"; rtl.classes = "flow";
    auto sRtl = cascade.resolve(rtl, "direction: rtl");
    check(sv(sRtl, "margin-right") == "40px", "rtl: margin-inline-start -> margin-right");
    check(sv(sRtl, "margin-left") == "8px", "rtl: margin-inline-end -> margin-left");
    check(sv(sRtl, "padding-right") == "3px", "rtl: padding-inline-start -> padding-right");
    check(sv(sRtl, "right") == "20px", "rtl: inset-inline-start -> right");
    check(sv(sRtl, "border-right-width") == "5px", "rtl: border-inline-start-width -> border-right-width");

    // Direction inherited from the parent (the `dir` attribute path) also drives
    // the mapping.
    ComputedStyle parentRtl;
    parentRtl["direction"] = "rtl";
    MockElement child; child.tag = "div"; child.classes = "flow";
    auto sInh = cascade.resolve(child, {}, &parentRtl);
    check(sv(sInh, "margin-right") == "40px", "inherited rtl: margin-inline-start -> margin-right");
}

static void testLogicalInFlows() {
    printf("--- Cascade: logical properties in vertical flows ---\n");
    Cascade cascade;
    cascade.addStylesheet(parse(
        ".v { inline-size: 10px; max-block-size: 20px; margin-block: 1px 2px; padding-inline: 3px 4px;"
        "     inset-block-start: 5px; border-inline-start: 6px solid; writing-mode: var(--mode, vertical-rl); }\n"
        ".v::before { content: ''; margin-block-start: 7px; }\n"
        ".o { margin-left: 1px; margin-inline-start: 2px; margin-right: 3px; }\n"
        ".o { margin-inline-end: 4px; margin-right: 5px; }\n"));
    MockElement e; e.tag = "div"; e.classes = "v";

    auto s = cascade.resolve(e);
    check(sv(s, "height") == "10px" && sv(s, "max-width") == "20px", "vertical-rl: sizes");
    check(sv(s, "margin-right") == "1px" && sv(s, "margin-left") == "2px", "vertical-rl: margin-block");
    check(sv(s, "padding-top") == "3px" && sv(s, "padding-bottom") == "4px", "vertical-rl: padding-inline");
    check(sv(s, "right") == "5px" && sv(s, "border-top-width") == "6px", "vertical-rl: inset, border");
    check(sv(cascade.resolvePseudo(e, "before", s), "margin-right") == "7px", "vertical-rl: a pseudo-element inherits the flow");

    s = cascade.resolve(e, "--mode: vertical-lr; direction: rtl");
    check(sv(s, "margin-left") == "1px" && sv(s, "padding-bottom") == "3px", "vertical-lr rtl");
    s = cascade.resolve(e, "--mode: sideways-lr");
    check(sv(s, "margin-left") == "1px" && sv(s, "padding-bottom") == "3px", "sideways-lr runs up");

    MockElement o; o.tag = "div"; o.classes = "o";
    s = cascade.resolve(o);
    check(sv(s, "margin-left") == "2px" && sv(s, "margin-right") == "5px", "the later of a logical and a physical one wins");
}

static void testHoverPseudoTracking() {
    printf("--- Cascade: usesHoverPseudo tracking ---\n");
    {
        Cascade c;
        c.addStylesheet(parse("div { color: red; } .cell { background: #16161c; }"));
        check(!c.usesHoverPseudo(), "no :hover rules -> usesHoverPseudo() false");
    }
    {
        Cascade c;
        c.addStylesheet(parse("a:hover { color: blue; }"));
        check(c.usesHoverPseudo(), ":hover rule -> usesHoverPseudo() true");
    }
    {
        Cascade c;  // :hover on a non-subject compound (ancestor)
        c.addStylesheet(parse(".menu:hover .item { color: blue; }"));
        check(c.usesHoverPseudo(), ":hover on ancestor compound -> true");
    }
    {
        Cascade c;
        c.addStylesheet(parse("li:not(:hover) { opacity: 0.5; }"));
        check(c.usesHoverPseudo(), ":hover nested in :not() -> true");
    }
    {
        Cascade c;
        c.addStylesheet(parse("div:has(:hover) { outline: 1px solid; }"));
        check(c.usesHoverPseudo(), ":hover nested in :has() -> true");
    }
    {
        Cascade c;
        c.addStylesheet(parse("a:hover { color: blue; }"));
        c.clear();
        check(!c.usesHoverPseudo(), "clear() resets usesHoverPseudo()");
    }
}

static void testSiblingQualifierClasses() {
    printf("--- Cascade: classAffectsSiblings / usesSiblingQualifiers ---\n");
    {
        Cascade c;
        c.addStylesheet(parse(".row.on { color: red; } .dark .btn { color: blue; }"));
        check(!c.usesSiblingQualifiers(), "no sibling combinator -> usesSiblingQualifiers() false");
        check(!c.classAffectsSiblings("on") && !c.classAffectsSiblings("dark"), "no class reaches a sibling");
        check(c.classAffectsDescendants("dark"), "an ancestor class still reaches below");
    }
    {
        Cascade c;
        c.addStylesheet(parse(".box.focus + .tag { visibility: visible; } .a ~ .b .c { color: red; } .x .y + .z { color: blue; }"));
        check(c.usesSiblingQualifiers(), "a sibling combinator -> usesSiblingQualifiers() true");
        check(c.classAffectsSiblings("box") && c.classAffectsSiblings("focus"), ".box.focus + .tag: both classes reach the next sibling");
        check(c.classAffectsSiblings("a") && !c.classAffectsSiblings("b"), ".a ~ .b .c: .a does, .b (a descendant combinator leads from it) does not");
        check(c.classAffectsSiblings("y") && !c.classAffectsSiblings("x"), ".x .y + .z: .y does, .x does not");
        check(!c.classAffectsSiblings("tag") && !c.classAffectsSiblings("z"), "a subject class does not");
        c.clear();
        check(!c.usesSiblingQualifiers() && !c.classAffectsSiblings("focus"), "clear() resets them");
    }
}

void testCascade() {
    testInlineLogicalDirection();
    testLogicalInFlows();
    testHoverPseudoTracking();
    testSiblingQualifierClasses();
    testBasicResolve();
    testSpecificityOrder();
    testSourceOrder();
    testImportant();
    testInlineStyle();
    testUserStyle();
    testUserOrigin();
    testInheritance();
    testInitialValues();
    testMultipleStylesheets();
    testShadowDOMScoping();
    testCommaSelectors();
    testNoMatch();
    testInheritanceChain();
    testImportantVsInline();
    testInheritInitialUnset();
    testMediaQueries();
    testCustomProperties();
    testVarBudget();
    testPseudoElements();
    testUserAgentStylesheet();
    testClear();
    testRevertKeyword();
    testAllProperty();
    testImportResolver();
    testImportCaching();
    testImportNestedImports();
    testImportSourceOrder();
    testImportAndFontFaceBase();
    testFontShorthandInherit();
    testImportWithMediaCondition();
    testImportLayers();
    testAnonymousLayers();
    testImportWithLayer();
    testTableSpanAttributes();
    testBlockification();
    testOutOfFlowBlockification();
    testMonospaceDefaultFontSize();
}
