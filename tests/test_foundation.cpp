#include "test_foundation.h"
#include "test_helpers.h"
#include "css/tokenizer.h"
#include "css/parser.h"
#include "css/selector.h"
#include "css/properties.h"
#include "layout/box.h"
#include "html/parser.h"

void testFoundation() {
    printf("--- Foundation ---\n");

    const char* html = "<html><body><div class=\"box\">Hello</div></body></html>";
    const htmlayout::html::Tree tree = htmlayout::html::parse(html);
    const htmlayout::html::Node* root = tree.root->firstChild;
    check(root && root->is(htmlayout::html::Tag::Html), "html: parse gives <html>");
    check(root && root->lastChild->is(htmlayout::html::Tag::Body), "html: ... with a <body>");

    check(htmlayout::css::knownProperties().size() > 0, "properties: known properties exist");
    check(htmlayout::css::isInherited("color") == true, "properties: color is inherited");
    check(htmlayout::css::isInherited("margin-top") == false, "properties: margin-top not inherited");

    auto sel = htmlayout::css::parseSelector(".box");
    check(sel.raw == ".box", "selector: parse returns raw text");

    check(sizeof(htmlayout::layout::LayoutBox) > 0, "layout: LayoutBox defined");
    check(sizeof(htmlayout::layout::Rect) > 0, "layout: Rect defined");
}
