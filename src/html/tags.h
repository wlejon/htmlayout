#pragma once
// The element names the parsing algorithm has rules for, and what kind each is.

#include <cstdint>
#include <string_view>

namespace htmlayout::html {

// X(identifier, "name", kinds)
#define HTMLAYOUT_HTML_TAGS(X) \
    X(A, "a", 0) X(Address, "address", kSpecial) X(AnnotationXml, "annotation-xml", 0) \
    X(Applet, "applet", kSpecial | kScope) X(Area, "area", kSpecial) X(Article, "article", kSpecial) \
    X(Aside, "aside", kSpecial) X(B, "b", 0) X(Base, "base", kSpecial) X(Basefont, "basefont", kSpecial) \
    X(Bgsound, "bgsound", kSpecial) X(Big, "big", 0) X(Blockquote, "blockquote", kSpecial) \
    X(Body, "body", kSpecial) X(Br, "br", kSpecial) X(Button, "button", kSpecial) \
    X(Caption, "caption", kSpecial | kScope | kImpliedThorough) X(Center, "center", kSpecial) X(Code, "code", 0) \
    X(Col, "col", kSpecial) X(Colgroup, "colgroup", kSpecial | kImpliedThorough) \
    X(Dd, "dd", kSpecial | kImplied | kImpliedThorough) X(Desc, "desc", 0) X(Details, "details", kSpecial) \
    X(Dialog, "dialog", 0) X(Dir, "dir", kSpecial) X(Div, "div", kSpecial) X(Dl, "dl", kSpecial) \
    X(Dt, "dt", kSpecial | kImplied | kImpliedThorough) X(Em, "em", 0) X(Embed, "embed", kSpecial) \
    X(Fieldset, "fieldset", kSpecial) X(Figcaption, "figcaption", kSpecial) X(Figure, "figure", kSpecial) \
    X(Font, "font", 0) X(Footer, "footer", kSpecial) X(ForeignObject, "foreignobject", 0) \
    X(Form, "form", kSpecial) X(Frame, "frame", kSpecial) X(Frameset, "frameset", kSpecial) \
    X(H1, "h1", kSpecial) X(H2, "h2", kSpecial) X(H3, "h3", kSpecial) X(H4, "h4", kSpecial) \
    X(H5, "h5", kSpecial) X(H6, "h6", kSpecial) X(Head, "head", kSpecial) X(Header, "header", kSpecial) \
    X(Hgroup, "hgroup", kSpecial) X(Hr, "hr", kSpecial) X(Html, "html", kSpecial | kScope) X(I, "i", 0) \
    X(Iframe, "iframe", kSpecial) X(Image, "image", 0) X(Img, "img", kSpecial) X(Input, "input", kSpecial) \
    X(Keygen, "keygen", kSpecial) X(Li, "li", kSpecial | kImplied | kImpliedThorough) X(Link, "link", kSpecial) \
    X(Listing, "listing", kSpecial) X(Main, "main", kSpecial) X(Malignmark, "malignmark", 0) \
    X(Marquee, "marquee", kSpecial | kScope) X(Math, "math", 0) X(Menu, "menu", kSpecial) X(Meta, "meta", kSpecial) \
    X(Mglyph, "mglyph", 0) X(Mi, "mi", 0) X(Mn, "mn", 0) X(Mo, "mo", 0) X(Ms, "ms", 0) X(Mtext, "mtext", 0) \
    X(Nav, "nav", kSpecial) X(Nobr, "nobr", 0) X(Noembed, "noembed", kSpecial) X(Noframes, "noframes", kSpecial) \
    X(Noscript, "noscript", kSpecial) X(Object, "object", kSpecial | kScope) X(Ol, "ol", kSpecial) \
    X(Optgroup, "optgroup", kImplied | kImpliedThorough) X(Option, "option", kImplied | kImpliedThorough) \
    X(P, "p", kSpecial | kImplied | kImpliedThorough) X(Param, "param", kSpecial) \
    X(Plaintext, "plaintext", kSpecial) X(Pre, "pre", kSpecial) X(Rb, "rb", kImplied | kImpliedThorough) \
    X(Rp, "rp", kImplied | kImpliedThorough) X(Rt, "rt", kImplied | kImpliedThorough) \
    X(Rtc, "rtc", kImplied | kImpliedThorough) X(Ruby, "ruby", 0) X(S, "s", 0) X(Script, "script", kSpecial) \
    X(Search, "search", kSpecial) X(Section, "section", kSpecial) X(Select, "select", kSpecial | kScope) \
    X(Small, "small", 0) X(Source, "source", kSpecial) X(Span, "span", 0) X(Strike, "strike", 0) \
    X(Strong, "strong", 0) X(Style, "style", kSpecial) X(Sub, "sub", 0) X(Summary, "summary", kSpecial) \
    X(Sup, "sup", 0) X(Svg, "svg", 0) X(Table, "table", kSpecial | kScope) \
    X(Tbody, "tbody", kSpecial | kImpliedThorough) X(Td, "td", kSpecial | kScope | kImpliedThorough) \
    X(Template, "template", kSpecial | kScope) X(Textarea, "textarea", kSpecial) \
    X(Tfoot, "tfoot", kSpecial | kImpliedThorough) X(Th, "th", kSpecial | kScope | kImpliedThorough) \
    X(Thead, "thead", kSpecial | kImpliedThorough) X(Title, "title", kSpecial) \
    X(Tr, "tr", kSpecial | kImpliedThorough) X(Track, "track", kSpecial) X(Tt, "tt", 0) X(U, "u", 0) \
    X(Ul, "ul", kSpecial) X(Var, "var", 0) X(Wbr, "wbr", kSpecial) X(Xmp, "xmp", kSpecial)

enum class Tag : uint8_t {
    Unknown,
#define X(id, name, kinds) id,
    HTMLAYOUT_HTML_TAGS(X)
#undef X
    Count,
};

// What an HTML element of the name is to the algorithm.
enum TagKind : uint8_t {
    kSpecial = 1,           // the "special" category
    kScope = 2,             // ends "in scope"
    kImplied = 4,           // its end tag may be left out
    kImpliedThorough = 8,   // ... when a template closes
};

/// The tag of a lower-case name; Unknown when the algorithm has no rule for it.
Tag tagOf(std::string_view lowerName);
std::string_view tagName(Tag tag);
uint8_t tagKinds(Tag tag);

/// An SVG element's or attribute's name in its proper case (`foreignobject` is
/// `foreignObject`), or the name itself.
std::string_view svgElementName(std::string_view lowerName);
std::string_view svgAttributeName(std::string_view lowerName);

}  // namespace htmlayout::html
