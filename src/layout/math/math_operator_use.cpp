// Which element is an operator (an <mo>, or what embellishes one), and with
// which properties: the dictionary's entry for its character and form, under
// its own attributes.

#include "layout/math/math_build.h"
#include "layout/math/math_chars.h"

#include <string>

namespace htmlayout::layout::math {

namespace {

bool groups(Tag t) {
    return t == Tag::Mrow || t == Tag::Mstyle || t == Tag::Mphantom || t == Tag::Mpadded || t == Tag::Merror;
}

bool attaches(Tag t) {
    switch (t) {
    case Tag::Msub: case Tag::Msup: case Tag::Msubsup: case Tag::Munder: case Tag::Mover: case Tag::Munderover:
    case Tag::Mmultiscripts:
        return true;
    default:
        return false;
    }
}

// An operator's text with its white space off; empty for one that holds more
// than text.
std::u32string operatorText(const LayoutNode* mo) {
    std::u32string found;
    for (const LayoutNode* child : mo->children()) {
        if (!child->isTextNode()) return {};
        for (const char32_t c : decodeUtf8(child->textContent()))
            if (c != ' ' && c != '\t' && c != '\n' && c != '\r' && c != '\f') found += c;
    }
    return found;
}

}  // namespace

LayoutNode* Builder::coreOperator(LayoutNode* node) {
    const Tag t = tagOf(node);
    if (t == Tag::Mo) return node;
    if (attaches(t) || t == Tag::Mfrac || t == Tag::Semantics || t == Tag::Maction) {
        const Nodes kids = inFlow(node);
        return kids.empty() ? nullptr : coreOperator(kids.front());
    }
    if (!groups(t)) return nullptr;
    LayoutNode* core = nullptr;
    for (LayoutNode* kid : inFlow(node)) {
        if (LayoutNode* c = coreOperator(kid)) {
            if (core) return nullptr;
            core = c;
        } else if (!spaceLike(kid)) {
            return nullptr;
        }
    }
    return core;
}

bool Builder::spaceLike(LayoutNode* node) {
    const Tag t = tagOf(node);
    if (t == Tag::Mtext || t == Tag::Mspace) return true;
    if (t == Tag::Semantics || t == Tag::Maction) {
        const Nodes kids = inFlow(node);
        return kids.empty() || spaceLike(kids.front());
    }
    if (!groups(t)) return false;
    for (LayoutNode* kid : inFlow(node))
        if (!spaceLike(kid)) return false;
    return true;
}

Operator Builder::operatorOf(LayoutNode* node) {
    Operator op;
    op.core = coreOperator(node);
    if (!op.core) return op;
    const std::u32string text = operatorText(op.core);
    // One struck through is the operator it strikes.
    if (text.size() == 1 || (text.size() == 2 && (text[1] == 0x0338 || text[1] == 0x20D2)))
        op.character = text[0] == '-' ? char32_t(0x2212) : text[0];

    Form form = Form::Infix;
    const std::string_view given = op.core->attribute("form");
    if (equalsNoCase(given, "prefix")) {
        form = Form::Prefix;
    } else if (equalsNoCase(given, "postfix")) {
        form = Form::Postfix;
    } else if (!equalsNoCase(given, "infix")) {
        // By the place of the outermost element it is the core of.
        LayoutNode* top = op.core;
        for (LayoutNode* p = top->parent(); p && tagOf(p) != Tag::Other && coreOperator(p) == op.core; p = p->parent())
            top = p;
        if (const LayoutNode* parent = top->parent()) {
            const Nodes row = inFlow(parent);
            if (attaches(tagOf(parent))) {
                if (!row.empty() && row.front() != top) form = Form::Postfix;
            } else if (row.size() > 1) {
                if (row.front() == top) form = Form::Prefix;
                else if (row.back() == top) form = Form::Postfix;
            }
        }
    }
    if (op.character) op.entry = operatorEntry(op.character, form);
    else if (text.size() == 2) op.entry = operatorEntry(text[0], text[1], form);

    OperatorEntry& e = op.entry;
    e.stretchy = flag(op.core->attribute("stretchy"), e.stretchy);
    e.symmetric = flag(op.core->attribute("symmetric"), e.symmetric);
    e.largeop = flag(op.core->attribute("largeop"), e.largeop);
    e.movablelimits = flag(op.core->attribute("movablelimits"), e.movablelimits);
    e.fence = flag(op.core->attribute("fence"), e.fence);
    e.separator = flag(op.core->attribute("separator"), e.separator);
    const float em = fontSizeOf(op.core);
    op.lspace = mathLength(op.core->attribute("lspace"), e.lspace * em, em, e.lspace * em);
    op.rspace = mathLength(op.core->attribute("rspace"), e.rspace * em, em, e.rspace * em);
    return op;
}

}  // namespace htmlayout::layout::math
