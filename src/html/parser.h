#pragma once
// HTML in, a tree out: the parsing algorithm of the HTML standard (13.2),
// error recovery included, so any markup gives the tree a browser gives it.
//
// The tree is plain nodes the Tree owns; the host walks it to make its own.
// Parsing never fails and does not report parse errors. Not done here: the
// input is UTF-8 already, and a template's shadowrootmode and `for` are left
// as attributes for the host to act on.

#include "html/tags.h"

#include <cstdint>
#include <deque>
#include <string>
#include <string_view>
#include <vector>

namespace htmlayout::html {

enum class Ns : uint8_t { Html, Svg, MathMl };
enum class NodeType : uint8_t { Document, Fragment, Doctype, Element, Text, Comment, ProcessingInstruction };
enum class Quirks : uint8_t { No, Limited, Yes };

struct Attribute {
    std::string name;  // as the DOM has it: `viewBox` and `xlink:href` on foreign elements
    std::string value;
    bool namespaced = false;  // xlink:*, xml:*, xmlns, xmlns:xlink on a foreign element
};

struct Node {
    NodeType type = NodeType::Element;
    Ns ns = Ns::Html;
    Tag tag = Tag::Unknown;        // an element the parser has rules for
    std::string name;              // element: its name (`foreignObject`); doctype: its name; PI: its target
    std::string text;              // text, comment, PI: the data
    std::vector<Attribute> attrs;  // in source order, the first of a name
    uint32_t line = 0;             // element: the source line its start tag ends on, from 1; 0 for one the markup implies
    std::string publicId, systemId;  // doctype

    Node* parent = nullptr;
    Node* firstChild = nullptr;
    Node* lastChild = nullptr;
    Node* prev = nullptr;
    Node* next = nullptr;
    Node* content = nullptr;  // a template's contents, a Fragment: it has no children

    bool is(Tag t) const { return tag == t && ns == Ns::Html && type == NodeType::Element; }
    /// An attribute's value, or null.
    const std::string* attr(std::string_view attrName) const;
};

struct Tree {
    /// parse(): the Document (doctype, comments, <html>).
    /// parseFragment(): a Fragment holding what was parsed.
    Node* root = nullptr;
    Quirks quirks = Quirks::No;

    Tree() = default;
    Tree(Tree&&) = default;
    Tree& operator=(Tree&&) = default;
    Tree(const Tree&) = delete;
    Tree& operator=(const Tree&) = delete;

    std::deque<Node> nodes;  // owns every node
};

struct Options {
    /// Whether scripts run: <noscript> is then text nothing shows.
    bool scripting = true;
};

/// The element markup is set into (element.innerHTML).
struct FragmentContext {
    std::string_view name = "div";
    Ns ns = Ns::Html;
    std::string_view encoding;  // a MathML annotation-xml's `encoding`
    bool insideForm = false;    // it is a form or has one above it
    Quirks quirks = Quirks::No;
};

Tree parse(std::string_view html, const Options& options = {});
Tree parseFragment(std::string_view html, const FragmentContext& context, const Options& options = {});

}  // namespace htmlayout::html
