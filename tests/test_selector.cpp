#include "test_selector.h"
#include "test_helpers.h"
#include "css/selector.h"

#include <chrono>
#include <string>
#include <vector>

using namespace htmlayout::css;

static void testSimpleTag() {
    printf("--- Selector: simple tag ---\n");
    MockElement div; div.tag = "div";
    MockElement span; span.tag = "span";
    auto sel = parseSelector("div");
    check(sel.matches(div), "div matches div");
    check(!sel.matches(span), "div doesn't match span");
}

static void testSimpleClass() {
    printf("--- Selector: simple class ---\n");
    MockElement e; e.tag = "div"; e.classes = "box highlight";
    MockElement e2; e2.tag = "div"; e2.classes = "other";
    auto sel = parseSelector(".box");
    check(sel.matches(e), ".box matches element with class 'box highlight'");
    check(!sel.matches(e2), ".box doesn't match element with class 'other'");
    auto sel2 = parseSelector(".highlight");
    check(sel2.matches(e), ".highlight matches element with class 'box highlight'");
}

static void testSimpleId() {
    printf("--- Selector: simple id ---\n");
    MockElement e; e.tag = "div"; e.elemId = "main";
    MockElement e2; e2.tag = "div"; e2.elemId = "sidebar";
    auto sel = parseSelector("#main");
    check(sel.matches(e), "#main matches element with id 'main'");
    check(!sel.matches(e2), "#main doesn't match element with id 'sidebar'");
}

static void testUniversal() {
    printf("--- Selector: universal ---\n");
    MockElement div; div.tag = "div";
    MockElement span; span.tag = "span";
    auto sel = parseSelector("*");
    check(sel.matches(div), "* matches div");
    check(sel.matches(span), "* matches span");
}

static void testCompound() {
    printf("--- Selector: compound ---\n");
    MockElement e; e.tag = "div"; e.classes = "box"; e.elemId = "main";
    MockElement e2; e2.tag = "span"; e2.classes = "box"; e2.elemId = "main";
    MockElement e3; e3.tag = "div"; e3.classes = "other"; e3.elemId = "main";
    auto sel = parseSelector("div.box#main");
    check(sel.matches(e), "div.box#main matches matching element");
    check(!sel.matches(e2), "div.box#main doesn't match span");
    check(!sel.matches(e3), "div.box#main doesn't match wrong class");
}

static void testMultipleClasses() {
    printf("--- Selector: multiple classes ---\n");
    MockElement e; e.tag = "div"; e.classes = "a b c";
    MockElement e2; e2.tag = "div"; e2.classes = "a c";
    auto sel = parseSelector(".a.b");
    check(sel.matches(e), ".a.b matches element with 'a b c'");
    check(!sel.matches(e2), ".a.b doesn't match element with 'a c'");
}

static void testAttribute() {
    printf("--- Selector: attribute ---\n");
    MockElement e; e.tag = "a";
    e.attrs["href"] = "https://example.com";
    e.attrs["data-type"] = "link primary";
    e.attrs["lang"] = "en-US";

    auto sel1 = parseSelector("[href]");
    check(sel1.matches(e), "[href] matches element with href");
    MockElement e2; e2.tag = "span";
    check(!sel1.matches(e2), "[href] doesn't match element without href");

    check(parseSelector("[href=\"https://example.com\"]").matches(e), "[href=url] exact match");
    check(parseSelector("[data-type~=\"primary\"]").matches(e), "[data-type~=primary] includes match");
    check(parseSelector("[lang|=\"en\"]").matches(e), "[lang|=en] matches en-US");
    check(parseSelector("[href^=\"https\"]").matches(e), "[href^=https] prefix match");
    check(parseSelector("[href$=\".com\"]").matches(e), "[href$=.com] suffix match");
    check(parseSelector("[href*=\"example\"]").matches(e), "[href*=example] substring match");
}

static void testDescendant() {
    printf("--- Selector: descendant combinator ---\n");
    MockElement div; div.tag = "div"; div.classes = "nav";
    MockElement ul; ul.tag = "ul";
    MockElement li; li.tag = "li"; li.classes = "item";
    div.addChild(&ul);
    ul.addChild(&li);

    check(parseSelector("div li").matches(li), "div li matches descendant");
    check(!parseSelector("div li").matches(ul), "div li doesn't match ul");
    check(parseSelector(".nav .item").matches(li), ".nav .item matches nested descendant");
}

static void testChild() {
    printf("--- Selector: child combinator ---\n");
    MockElement div; div.tag = "div";
    MockElement ul; ul.tag = "ul";
    MockElement li; li.tag = "li";
    div.addChild(&ul);
    ul.addChild(&li);

    check(parseSelector("div > ul").matches(ul), "div > ul matches direct child");
    check(!parseSelector("div > li").matches(li), "div > li doesn't match grandchild");
    check(parseSelector("ul > li").matches(li), "ul > li matches direct child");
}

static void testAdjacentSibling() {
    printf("--- Selector: adjacent sibling ---\n");
    MockElement parent; parent.tag = "div";
    MockElement h1; h1.tag = "h1";
    MockElement p1; p1.tag = "p"; p1.classes = "first";
    MockElement p2; p2.tag = "p"; p2.classes = "second";
    parent.addChild(&h1);
    parent.addChild(&p1);
    parent.addChild(&p2);

    check(parseSelector("h1 + p").matches(p1), "h1 + p matches adjacent p");
    check(!parseSelector("h1 + p").matches(p2), "h1 + p doesn't match non-adjacent p");
}

static void testGeneralSibling() {
    printf("--- Selector: general sibling ---\n");
    MockElement parent; parent.tag = "div";
    MockElement h1; h1.tag = "h1";
    MockElement p1; p1.tag = "p";
    MockElement p2; p2.tag = "p";
    parent.addChild(&h1);
    parent.addChild(&p1);
    parent.addChild(&p2);

    check(parseSelector("h1 ~ p").matches(p1), "h1 ~ p matches first p sibling");
    check(parseSelector("h1 ~ p").matches(p2), "h1 ~ p matches second p sibling");
    check(!parseSelector("h1 ~ p").matches(h1), "h1 ~ p doesn't match h1 itself");
}

static void testPseudoClasses() {
    printf("--- Selector: pseudo-classes ---\n");
    MockElement parent; parent.tag = "ul";
    MockElement li1; li1.tag = "li";
    MockElement li2; li2.tag = "li";
    MockElement li3; li3.tag = "li";
    parent.addChild(&li1);
    parent.addChild(&li2);
    parent.addChild(&li3);

    check(parseSelector(":first-child").matches(li1), ":first-child matches first li");
    check(!parseSelector(":first-child").matches(li2), ":first-child doesn't match second li");
    check(parseSelector(":last-child").matches(li3), ":last-child matches last li");
    check(!parseSelector(":last-child").matches(li1), ":last-child doesn't match first li");

    check(!parseSelector(":nth-child(2)").matches(li1), ":nth-child(2) doesn't match 1st");
    check(parseSelector(":nth-child(2)").matches(li2), ":nth-child(2) matches 2nd");
    check(!parseSelector(":nth-child(2)").matches(li3), ":nth-child(2) doesn't match 3rd");

    check(parseSelector(":nth-child(odd)").matches(li1), ":nth-child(odd) matches 1st");
    check(!parseSelector(":nth-child(odd)").matches(li2), ":nth-child(odd) doesn't match 2nd");
    check(parseSelector(":nth-child(odd)").matches(li3), ":nth-child(odd) matches 3rd");

    check(!parseSelector(":nth-child(even)").matches(li1), ":nth-child(even) doesn't match 1st");
    check(parseSelector(":nth-child(even)").matches(li2), ":nth-child(even) matches 2nd");
}

static void testNot() {
    printf("--- Selector: :not() ---\n");
    MockElement div; div.tag = "div"; div.classes = "box";
    MockElement span; span.tag = "span"; span.classes = "box";

    check(parseSelector("div:not(.hidden)").matches(div), "div:not(.hidden) matches div.box");
    MockElement divHidden; divHidden.tag = "div"; divHidden.classes = "hidden";
    check(!parseSelector("div:not(.hidden)").matches(divHidden), "div:not(.hidden) doesn't match div.hidden");

    check(parseSelector(":not(span)").matches(div), ":not(span) matches div");
    check(!parseSelector(":not(span)").matches(span), ":not(span) doesn't match span");
}

static void testDynamic() {
    printf("--- Selector: dynamic pseudo-classes ---\n");
    MockElement a; a.tag = "a"; a.hovered = true;
    MockElement a2; a2.tag = "a";
    check(parseSelector("a:hover").matches(a), "a:hover matches hovered a");
    check(!parseSelector("a:hover").matches(a2), "a:hover doesn't match non-hovered a");

    MockElement input; input.tag = "input"; input.focused = true;
    check(parseSelector("input:focus").matches(input), "input:focus matches focused input");
}

static void testEmpty() {
    printf("--- Selector: :empty ---\n");
    MockElement empty; empty.tag = "div";
    MockElement notEmpty; notEmpty.tag = "div";
    MockElement child; child.tag = "span";
    notEmpty.addChild(&child);
    check(parseSelector(":empty").matches(empty), ":empty matches childless element");
    check(!parseSelector(":empty").matches(notEmpty), ":empty doesn't match element with children");

    // Text children (even whitespace-only) make an element non-empty
    MockElement textOnly; textOnly.tag = "div"; textOnly.textChildren = true;
    check(!parseSelector(":empty").matches(textOnly), ":empty doesn't match element with text");
}

static void testCommaList() {
    printf("--- Selector: comma-separated list ---\n");
    auto selectors = parseSelectorList("h1, h2, .title");
    check(selectors.size() == 3, "3 selectors from comma list");
    MockElement h1; h1.tag = "h1";
    MockElement h2; h2.tag = "h2";
    MockElement div; div.tag = "div"; div.classes = "title";
    MockElement span; span.tag = "span";
    check(selectors[0].matches(h1), "h1 selector matches h1");
    check(selectors[1].matches(h2), "h2 selector matches h2");
    check(selectors[2].matches(div), ".title selector matches div.title");
    check(!selectors[0].matches(span), "h1 selector doesn't match span");
}

static void testSpecificity() {
    printf("--- Selector: specificity ---\n");
    check(calculateSpecificity("*") == 0x000000, "* specificity = 0,0,0");
    check(calculateSpecificity("div") == 0x000001, "div specificity = 0,0,1");
    check(calculateSpecificity(".box") == 0x000100, ".box specificity = 0,1,0");
    check(calculateSpecificity("#main") == 0x010000, "#main specificity = 1,0,0");
    check(calculateSpecificity("div.box") == 0x000101, "div.box specificity = 0,1,1");
    check(calculateSpecificity("#main.box div") == 0x010101, "#main.box div = 1,1,1");
    check(calculateSpecificity(".a.b") == 0x000200, ".a.b specificity = 0,2,0");
    check(calculateSpecificity("div > .box") == 0x000101, "div > .box = 0,1,1");
    check(calculateSpecificity("div") < calculateSpecificity(".box"), "tag < class specificity");
    check(calculateSpecificity(".box") < calculateSpecificity("#main"), "class < id specificity");
}

static void testComplexChain() {
    printf("--- Selector: complex chains ---\n");
    MockElement body; body.tag = "body";
    MockElement div; div.tag = "div"; div.classes = "container";
    MockElement ul; ul.tag = "ul"; ul.classes = "nav";
    MockElement li; li.tag = "li"; li.classes = "item";
    MockElement a; a.tag = "a"; a.classes = "link";
    body.addChild(&div);
    div.addChild(&ul);
    ul.addChild(&li);
    li.addChild(&a);

    check(parseSelector("body .container .item a").matches(a), "descendant chain matches");
    check(parseSelector("body > div > ul > li > a").matches(a), "child chain matches");
    check(!parseSelector("body > div > ul > li > span").matches(a), "wrong tag doesn't match");
    check(parseSelector(".container .link").matches(a), "class chain across depth");
    check(!parseSelector("body > .link").matches(a), "non-direct child doesn't match");
}

static void testOnlyChild() {
    printf("--- Selector: :only-child ---\n");
    MockElement parent1; parent1.tag = "div";
    MockElement only; only.tag = "span";
    parent1.addChild(&only);
    MockElement parent2; parent2.tag = "div";
    MockElement c1; c1.tag = "span";
    MockElement c2; c2.tag = "span";
    parent2.addChild(&c1);
    parent2.addChild(&c2);
    check(parseSelector(":only-child").matches(only), ":only-child matches sole child");
    check(!parseSelector(":only-child").matches(c1), ":only-child doesn't match when siblings exist");
}

static void testFirstOfType() {
    printf("--- Selector: :first-of-type / :last-of-type ---\n");
    MockElement parent; parent.tag = "div";
    MockElement span1; span1.tag = "span";
    MockElement p1; p1.tag = "p";
    MockElement span2; span2.tag = "span";
    parent.addChild(&span1);
    parent.addChild(&p1);
    parent.addChild(&span2);

    check(parseSelector("span:first-of-type").matches(span1), "span:first-of-type matches first span");
    check(!parseSelector("span:first-of-type").matches(span2), "span:first-of-type doesn't match second span");
    check(!parseSelector("span:last-of-type").matches(span1), "span:last-of-type doesn't match first span");
    check(parseSelector("span:last-of-type").matches(span2), "span:last-of-type matches last span");
}

static void testIsWhereHas() {
    printf("--- Selector: :is()/:where()/:has() ---\n");

    // :is() - matches if any argument matches
    MockElement div; div.tag = "div"; div.classes = "box";
    MockElement span; span.tag = "span";
    MockElement p; p.tag = "p";

    auto isSel = parseSelector(":is(div, span)");
    check(isSel.matches(div), ":is(div, span) matches div");
    check(isSel.matches(span), ":is(div, span) matches span");
    check(!isSel.matches(p), ":is(div, span) doesn't match p");

    // :is() with class
    auto isClass = parseSelector(":is(.box, .active)");
    check(isClass.matches(div), ":is(.box, .active) matches .box");
    check(!isClass.matches(span), ":is(.box, .active) doesn't match plain span");

    // :where() - same matching as :is() but zero specificity
    auto whereSel = parseSelector(":where(div, span)");
    check(whereSel.matches(div), ":where(div, span) matches div");
    check(!whereSel.matches(p), ":where(div, span) doesn't match p");

    // :where() specificity is 0
    check(calculateSpecificity(":where(.box, #id)") == 0, ":where() has zero specificity");
    // :is() specificity = most specific argument
    // :is(div, .box) -> max(0,0,1  vs  0,1,0) = 0,1,0
    check(calculateSpecificity(":is(div, .box)") == (0 << 16 | 1 << 8 | 0),
          ":is() specificity = most specific argument");

    // :has() - matches if any descendant matches
    MockElement parent; parent.tag = "div";
    MockElement child; child.tag = "span"; child.classes = "highlight";
    parent.addChild(&child);

    auto hasSel = parseSelector(":has(.highlight)");
    check(hasSel.matches(parent), ":has(.highlight) matches parent with .highlight child");
    check(!hasSel.matches(span), ":has(.highlight) doesn't match element without children");

    // :has() with nested descendants
    MockElement grandparent; grandparent.tag = "section";
    MockElement mid; mid.tag = "div";
    MockElement deep; deep.tag = "em";
    grandparent.addChild(&mid);
    mid.addChild(&deep);

    auto hasDeep = parseSelector(":has(em)");
    check(hasDeep.matches(grandparent), ":has(em) matches with deep descendant");
    check(hasDeep.matches(mid), ":has(em) matches direct parent too");

    // :has(> X) — direct child only
    auto hasChild = parseSelector(":has(> em)");
    check(hasChild.matches(mid), ":has(> em) matches direct parent");
    check(!hasChild.matches(grandparent), ":has(> em) doesn't match grandparent");

    // :has(+ X) / :has(~ X) — sibling forms anchored at the scope element
    MockElement host; host.tag = "div";
    MockElement s1; s1.tag = "div"; s1.classes = "a";
    MockElement s2; s2.tag = "div"; s2.classes = "b";
    MockElement s3; s3.tag = "div"; s3.classes = "c";
    host.addChild(&s1); host.addChild(&s2); host.addChild(&s3);

    auto hasAdj = parseSelector(":has(+ .b)");
    check(hasAdj.matches(s1), ":has(+ .b) matches element right before .b");
    check(!hasAdj.matches(s2), ":has(+ .b) doesn't match .b itself");
    check(!hasAdj.matches(s3), ":has(+ .b) doesn't match element after .b");

    auto hasGen = parseSelector(":has(~ .c)");
    check(hasGen.matches(s1), ":has(~ .c) matches earlier sibling");
    check(hasGen.matches(s2), ":has(~ .c) matches immediately-preceding sibling");
    check(!hasGen.matches(s3), ":has(~ .c) doesn't match .c itself");

    // :has(> X Y) — complex selector anchored by child combinator
    auto hasComplex = parseSelector(":has(> div em)");
    check(hasComplex.matches(grandparent), ":has(> div em) matches grandparent");
    check(!hasComplex.matches(mid), ":has(> div em) doesn't match mid (em is its direct child)");

    // :has() specificity = most specific argument
    check(calculateSpecificity(":has(#x, .y)") == (1u << 16),
          ":has() specificity = most specific argument");

    // Nested :is()/:not()/:where()/:has() specificity
    check(calculateSpecificity(":is(:where(#id))") == 0,
          ":is(:where(#id)) has zero specificity");
    check(calculateSpecificity(":where(:is(#id))") == 0,
          ":where(:is(#id)) has zero specificity");
    check(calculateSpecificity(":not(:is(#id, .cls))") == (1u << 16),
          ":not(:is(#id, .cls)) has ID specificity (1,0,0)");
    check(calculateSpecificity(":is(:has(#x), .a)") == (1u << 16),
          ":is(:has(#x), .a) has ID specificity (1,0,0)");

    // Case-insensitive pseudo-classes and pseudo-elements
    MockElement hovered; hovered.tag = "div"; hovered.hovered = true;
    check(parseSelector(":HOVER").matches(hovered), ":HOVER matches hovered element");
    check(parseSelector(":Not(.box)").matches(span), ":Not(.box) matches span");
    check(!parseSelector(":Not(.box)").matches(div), ":Not(.box) does not match .box");
    check(parseSelector(":First-Child").matches(s1), ":First-Child matches first child");
    check(!parseSelector(":First-Child").matches(s2), ":First-Child does not match second child");
    auto beforeSel = parseSelector("div:BEFORE");
    check(!beforeSel.chain.entries.empty() &&
          beforeSel.chain.entries[0].compound.simples.back().type == SimpleSelectorType::PseudoElement &&
          beforeSel.chain.entries[0].compound.simples.back().value == "before",
          ":BEFORE parses as lowercase PseudoElement 'before'");
    auto afterSel = parseSelector("div::AFTER");
    check(!afterSel.chain.entries.empty() &&
          afterSel.chain.entries[0].compound.simples.back().type == SimpleSelectorType::PseudoElement &&
          afterSel.chain.entries[0].compound.simples.back().value == "after",
          "::AFTER parses as lowercase PseudoElement 'after'");
}

// :scope is the root element unless the ElementRef names another scoping
// root, which is how a DOM answers el.querySelectorAll(':scope > x').
struct ScopedMock : MockElement {
    const ElementRef* scopingRoot = nullptr;
    bool isScopingRoot() const override {
        return scopingRoot ? scopingRoot == this : MockElement::isScopingRoot();
    }
};

static void testScope() {
    printf("--- Selector: :scope ---\n");
    ScopedMock root; root.tag = "html";
    ScopedMock box; box.tag = "div";
    ScopedMock p; p.tag = "p";
    root.addChild(&box);
    box.addChild(&p);
    auto child = parseSelector(":scope > div");
    auto self = parseSelector(":scope");
    check(self.matches(root), ":scope is the root element by default");
    check(!self.matches(box), ":scope is not a non-root element by default");
    check(child.matches(box), ":scope > div matches the root's child by default");

    for (ScopedMock* m : {&root, &box, &p}) m->scopingRoot = &box;
    auto scopedChild = parseSelector(":scope > p");
    check(self.matches(box), ":scope names the consumer's scoping root");
    check(!self.matches(root), ":scope no longer matches the root once another root is named");
    check(scopedChild.matches(p), ":scope > p matches the scoping root's child");
    check(!child.matches(box), ":scope > div no longer matches under the root");
    check(parseSelector(":root").matches(root), ":root is unaffected by the scoping root");
}

static void testInvalidSelectorsAndEscapes() {
    printf("--- Selector: invalid selectors & CSS escapes ---\n");
    MockElement html; html.tag = "html";
    MockElement div; div.tag = "div"; div.classes = "w-1/2 box"; div.elemId = "a:b";
    html.addChild(&div);

    const char* bad[] = {
        "0.13-25",
        "",
        "   ",
        "div >",
        "> div",
        "div +",
        "div ~",
        ".123",
        "#0",
        ".",
        "#",
        "[",
        "[]",
        "[attr=]",
        "[attr==val]",
        "[attr=\"broken\n\"]",
        ":gibberish",
        "::gibberish",
        ":has(:has(a))",
        ":nth-child(n- 1 2)",
        ":nth-child(+ 1n)",
        "div::before > a",
        "::before:first-child",
        "none|a",
        "div]",
        "div)",
        "div, ",
        ", div",
        "div, , span",
        "div, 0.13-25",
        ":not()",
        ":not(0.13-25)",
        ":has()",
        ":has(> )",
        ":nth-child()",
        ":nth-child(foo)",
        ".box*",
        "*div",
    };
    for (const char* s : bad) {
        auto sel = parseSelector(s);
        check(sel.chain.entries.empty(),
              (std::string("parseSelector rejects '") + s + "'").c_str());
        check(!sel.matches(html) && !sel.matches(div),
              (std::string("invalid selector '") + s + "' matches nothing").c_str());
        std::vector<Selector> list;
        check(!parseSelectorListChecked(s, list),
              (std::string("parseSelectorListChecked rejects '") + s + "'").c_str());
    }

    // Forgiving :is() drops invalid items instead of matching empty compounds.
    auto forgivingEmpty = parseSelector(":is(0.13-25)");
    check(!forgivingEmpty.matches(html) && !forgivingEmpty.matches(div),
          ":is(0.13-25) matches nothing");
    auto forgivingMixed = parseSelector(":is(0.13-25, .box)");
    check(forgivingMixed.matches(div) && !forgivingMixed.matches(html),
          ":is(0.13-25, .box) still matches .box only");

    // Escaped class and id identifiers parse and match.
    std::vector<Selector> escaped;
    check(parseSelectorListChecked(".w-1\\/2", escaped) && escaped.size() == 1 &&
          escaped[0].matches(div),
          ".w-1\\/2 escaped class matches w-1/2");
    std::vector<Selector> escapedId;
    check(parseSelectorListChecked("#a\\:b", escapedId) && escapedId.size() == 1 &&
          escapedId[0].matches(div),
          "#a\\:b escaped id matches a:b");

    // Empty CompoundSelector directly passed to matchCompound must not vacuous-match.
    CompoundSelector emptyCompound;
    check(!matchCompound(emptyCompound, html), "empty CompoundSelector matches nothing");
}

// Descendant and general-sibling combinators retry earlier candidates when the
// rest of the chain fails, without going exponential on deep trees.
static void testBacktracking() {
    printf("--- Selector: combinator backtracking ---\n");
    // .a > .b .c on .a > .b > .b > .c: the nearest .b is not a child of .a, the
    // outer one is, so the match has to retry past the first .b.
    MockElement a; a.tag = "div"; a.classes = "a";
    MockElement b1; b1.tag = "div"; b1.classes = "b";
    MockElement b2; b2.tag = "div"; b2.classes = "b";
    MockElement c; c.tag = "div"; c.classes = "c";
    a.addChild(&b1); b1.addChild(&b2); b2.addChild(&c);
    check(parseSelector(".a > .b .c").matches(c), ".a > .b .c retries to the outer .b");
    check(!parseSelector(".x > .b .c").matches(c), ".x > .b .c fails with no .x parent");

    // h1 ~ p.x + p: the nearest earlier p is not .x; a later retry is not
    // allowed to skip past '+', so this must not match.
    MockElement parent; parent.tag = "div";
    MockElement h1; h1.tag = "h1";
    MockElement px; px.tag = "p"; px.classes = "x";
    MockElement py; py.tag = "p";
    MockElement pz; pz.tag = "p";
    parent.addChild(&h1); parent.addChild(&px); parent.addChild(&py); parent.addChild(&pz);
    check(parseSelector("h1 ~ p.x + p").matches(py), "h1 ~ p.x + p matches the p after p.x");
    check(!parseSelector("h1 ~ p.x + p").matches(pz), "h1 ~ p.x + p refuses a p two after p.x");
    check(parseSelector("h1 ~ p ~ p").matches(pz), "h1 ~ p ~ p retries across siblings");

    // .none div div ... div against 200 nested divs: plain backtracking tries
    // C(200, 12) ancestor combinations; a bounded matcher answers at once.
    std::vector<MockElement> chain(200);
    for (size_t i = 0; i < chain.size(); ++i) {
        chain[i].tag = "div";
        if (i > 0) chain[i - 1].addChild(&chain[i]);
    }
    std::string sel = ".none";
    for (int i = 0; i < 12; ++i) sel += " div";
    auto start = std::chrono::steady_clock::now();
    check(!parseSelector(sel).matches(chain.back()), "deep failing descendant chain does not match");
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start).count();
    check(ms < 2000, "deep failing descendant chain answers without exponential backtracking");
    std::string ok = "div";
    for (int i = 0; i < 12; ++i) ok += " div";
    check(parseSelector(ok).matches(chain.back()), "deep matching descendant chain matches");
}

static void testCanonicalText() {
    printf("--- Selector: canonical text ---\n");
    const struct { const char* in; const char* out; } cases[] = {
        {"DIV.a:before", "DIV.a::before"},
        {"*.a>b", ".a > b"},
        {"a , b", "a, b"},
        {":Nth-Child( EVEN )", ":nth-child(2n)"},
        {":nth-child(+n + 3 of .a,.b)", ":nth-child(n+3 of .a, .b)"},
        {"[foo=bar i]", "[foo=\"bar\" i]"},
        {".\\31 a", ".\\31 a"},
        {"a/**/.b", "a.b"},
        {"a:not([b", "a:not([b])"},
        {":is(.a,:nope)", ":is(.a, :nope)"},
    };
    for (const auto& c : cases) {
        std::string out;
        const bool ok = canonicalSelectorList(c.in, out);
        check(ok && out == c.out, (std::string(c.in) + " -> " + c.out + " [got " + out + "]").c_str());
    }
    std::string nested;
    check(canonicalSelectorList("> .a, .b, .c &", nested, nullptr, true, true) && nested == "& > .a, & .b, .c &",
          "nested list gets the & it stands for");
}

static void testNthOfAndNamespaces() {
    printf("--- Selector: :nth-child(of), namespaces ---\n");
    MockElement parent; parent.tag = "ul";
    std::vector<MockElement> items(5);
    for (size_t i = 0; i < items.size(); ++i) {
        items[i].tag = "li";
        if (i % 2 == 0) items[i].classes = "x";
        parent.addChild(&items[i]);
    }
    const auto second = parseSelector(":nth-child(2 of .x)");
    check(second.matches(items[2]) && !second.matches(items[1]), ":nth-child(2 of .x) is the second .x");
    check(parseSelector(":nth-last-child(1 of .x)").matches(items[4]), ":nth-last-child(1 of .x) is the last .x");
    check(calculateSpecificity(":nth-child(1 of #a, .b)") == 0x010100, ":nth-child(of) weighs its most specific argument");

    SelectorNamespaces ns;
    ns.prefixes = {{"h", "http://www.w3.org/1999/xhtml"}, {"s", "http://www.w3.org/2000/svg"}};
    const auto html = parseSelectorList("h|li", &ns), svg = parseSelectorList("s|li", &ns);
    check(html.size() == 1 && html[0].matches(items[0]), "h|li matches in its namespace");
    check(svg.size() == 1 && !svg[0].matches(items[0]), "s|li does not match an HTML li");
    ns.hasDefault = true;
    ns.defaultUri = "http://www.w3.org/2000/svg";
    const auto plain = parseSelectorList(".x", &ns), any = parseSelectorList("*|*.x", &ns);
    check(plain.size() == 1 && !plain[0].matches(items[0]), ".x is of the default namespace");
    check(any.size() == 1 && any[0].matches(items[0]), "*|*.x is of any");
}

void testSelector() {
    testInvalidSelectorsAndEscapes();
    testCanonicalText();
    testNthOfAndNamespaces();
    testScope();
    testSimpleTag();
    testSimpleClass();
    testSimpleId();
    testUniversal();
    testCompound();
    testMultipleClasses();
    testAttribute();
    testDescendant();
    testChild();
    testAdjacentSibling();
    testGeneralSibling();
    testPseudoClasses();
    testNot();
    testDynamic();
    testEmpty();
    testCommaList();
    testSpecificity();
    testComplexChain();
    testOnlyChild();
    testFirstOfType();
    testIsWhereHas();
    testBacktracking();
}
