// The tree builder's machinery: nodes, the stack of open elements, the active
// formatting elements, foreign content. The insertion modes are in
// tree_modes.cpp and tree_body.cpp.

#include "html/tree_builder.h"

#include <algorithm>
#include <cctype>
#include <iterator>

namespace htmlayout::html {

namespace {

// Elements nested deeper than this become siblings, as in browsers, so that
// whoever walks the tree can recurse.
constexpr size_t kMaxDepth = 512;

bool isSpace(char c) { return c == ' ' || c == '\n' || c == '\t' || c == '\f' || c == '\r'; }

std::string lowered(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

bool isHtmlPoint(const Node& n) {
    if (isSvgHtmlPoint(n)) return true;
    if (n.ns != Ns::MathMl || n.tag != Tag::AnnotationXml) return false;
    const std::string* encoding = n.attr("encoding");
    if (!encoding) return false;
    const std::string e = lowered(*encoding);
    return e == "text/html" || e == "application/xhtml+xml";
}

bool sameElement(const Node& a, const Node& b) {
    if (a.ns != b.ns || a.name != b.name || a.attrs.size() != b.attrs.size()) return false;
    return std::all_of(a.attrs.begin(), a.attrs.end(), [&](const Attribute& x) {
        const std::string* y = b.attr(x.name);
        return y && *y == x.value;
    });
}

}  // namespace

const std::string* Node::attr(std::string_view attrName) const {
    for (const Attribute& a : attrs)
        if (a.name == attrName) return &a.value;
    return nullptr;
}

Tree parse(std::string_view html, const Options& options) { return TreeBuilder(html, options).document(); }

Tree parseFragment(std::string_view html, const FragmentContext& context, const Options& options) {
    return TreeBuilder(html, options).fragment(context);
}

TreeBuilder::TreeBuilder(std::string_view html, const Options& options)
    : tokens_(html), scripting_(options.scripting) {}

Tree TreeBuilder::document() {
    document_ = tree_.root = create(NodeType::Document);
    run();
    return std::move(tree_);
}

Tree TreeBuilder::fragment(const FragmentContext& context) {
    tree_.quirks = context.quirks;
    Node ctx;
    const std::string name = lowered(context.name);
    ctx.ns = context.ns;
    ctx.tag = tagOf(name);
    ctx.name = name;
    if (!context.encoding.empty()) ctx.attrs.push_back({"encoding", std::string(context.encoding)});
    context_ = &ctx;

    using State = Tokenizer::State;
    if (ctx.ns == Ns::Html) {
        switch (ctx.tag) {
            case Tag::Title: case Tag::Textarea: tokens_.state = State::Rcdata; break;
            case Tag::Style: case Tag::Xmp: case Tag::Iframe: case Tag::Noembed: case Tag::Noframes:
                tokens_.state = State::Rawtext; break;
            case Tag::Script: tokens_.state = State::ScriptData; break;
            case Tag::Noscript: if (scripting_) tokens_.state = State::Rawtext; break;
            case Tag::Plaintext: tokens_.state = State::Plaintext; break;
            default: break;
        }
    }

    // The <html> everything is parsed into is the fragment handed back.
    Node* root = document_ = tree_.root = create(NodeType::Element);
    root->tag = Tag::Html;
    root->name = "html";
    stack_.push_back(root);
    if (ctx.is(Tag::Template)) templateModes_.push_back(Mode::InTemplate);
    resetMode();
    // Only whether there is a form matters: no end tag can name this one.
    if (context.insideForm) form_ = &ctx;
    run();

    root->type = NodeType::Fragment;
    root->tag = Tag::Unknown;
    root->name.clear();
    root->attrs.clear();
    context_ = nullptr;
    return std::move(tree_);
}

void TreeBuilder::run() {
    Token t;
    while (!stopped_) {
        tokens_.allowCdata = !stack_.empty() && adjustedCurrent()->ns != Ns::Html;
        tokens_.next(t);
        if (skipNewline_) {
            skipNewline_ = false;
            if (t.isCharacters() && t.text.front() == '\n') {
                t.text.remove_prefix(1);
                if (t.text.empty()) continue;
            }
        }
        while (!stopped_ && dispatch(t)) {}
    }
}

bool TreeBuilder::dispatch(Token& t) {
    if (stack_.empty() || t.kind == Token::Kind::End) return html(mode_, t);
    const Node& at = *adjustedCurrent();
    if (at.ns == Ns::Html) return html(mode_, t);
    const bool start = t.kind == Token::Kind::StartTag;
    if (isMathTextPoint(at) &&
        (t.isCharacters() || (start && t.tag != Tag::Mglyph && t.tag != Tag::Malignmark)))
        return html(mode_, t);
    if (at.ns == Ns::MathMl && at.tag == Tag::AnnotationXml && t.isStart(Tag::Svg)) return html(mode_, t);
    if (isHtmlPoint(at) && (start || t.isCharacters())) return html(mode_, t);
    return foreign(t);
}

// --- Nodes ---

Node* TreeBuilder::create(NodeType type) {
    Node& n = tree_.nodes.emplace_back();
    n.type = type;
    return &n;
}

Node* TreeBuilder::createElement(Token& t, Ns ns) {
    Node* n = create(NodeType::Element);
    n->ns = ns;
    n->tag = t.tag;
    n->name = ns == Ns::Svg ? std::string(svgElementName(t.name)) : t.name;
    n->attrs = std::move(t.attrs);
    n->line = t.line;
    t.attrs.clear();
    if (n->is(Tag::Template)) n->content = create(NodeType::Fragment);
    return n;
}

Node* TreeBuilder::copyElement(const Node& from) {
    Node* n = create(NodeType::Element);
    n->ns = from.ns;
    n->tag = from.tag;
    n->name = from.name;
    n->attrs = from.attrs;
    return n;
}

void TreeBuilder::unlink(Node* n) {
    if (!n->parent) return;
    (n->prev ? n->prev->next : n->parent->firstChild) = n->next;
    (n->next ? n->next->prev : n->parent->lastChild) = n->prev;
    n->parent = n->prev = n->next = nullptr;
}

void TreeBuilder::link(Node* n, Place at) {
    n->parent = at.parent;
    n->next = at.before;
    n->prev = at.before ? at.before->prev : at.parent->lastChild;
    (n->prev ? n->prev->next : at.parent->firstChild) = n;
    (n->next ? n->next->prev : at.parent->lastChild) = n;
}

// The appropriate place for inserting a node.
TreeBuilder::Place TreeBuilder::place(Node* overrideTarget) {
    Node* target = overrideTarget ? overrideTarget : current();
    if (fostering_ && (target->is(Tag::Table) || target->is(Tag::Tbody) || target->is(Tag::Tfoot) ||
                       target->is(Tag::Thead) || target->is(Tag::Tr))) {
        size_t i = stack_.size();
        while (i > 0 && !stack_[i - 1]->is(Tag::Template) && !stack_[i - 1]->is(Tag::Table)) --i;
        if (i == 0) return {stack_[0], nullptr};
        Node* found = stack_[i - 1];
        if (found->is(Tag::Template)) target = found;
        else if (found->parent) return {found->parent, found};
        else target = stack_[i - 2];
    }
    if (target->content) return {target->content, nullptr};
    return {target, nullptr};
}

Node* TreeBuilder::insertForeign(Token& t, Ns ns) {
    return open(createElement(t, ns));
}

Node* TreeBuilder::open(Node* n) {
    Place at = place();
    if (stack_.size() > kMaxDepth && !at.before && at.parent == current() && at.parent->parent)
        at.parent = at.parent->parent;
    link(n, at);
    stack_.push_back(n);
    return n;
}

Node* TreeBuilder::insertHtml(Tag tag) {
    Token t;
    t.kind = Token::Kind::StartTag;
    t.tag = tag;
    t.name = tagName(tag);
    return insertHtml(t);
}

void TreeBuilder::insertVoid(Token& t) {
    insertHtml(t);
    pop();
}

void TreeBuilder::insertText(std::string_view text) {
    if (text.empty()) return;
    const Place at = place();
    Node* before = at.before ? at.before->prev : at.parent->lastChild;
    if (!before || before->type != NodeType::Text) link(before = create(NodeType::Text), at);
    before->text += text;
}

void TreeBuilder::insertSpaces(std::string_view text) {
    std::string spaces;
    std::copy_if(text.begin(), text.end(), std::back_inserter(spaces), isSpace);
    insertText(spaces);
}

void TreeBuilder::insertData(const Token& t, Place at) {
    const bool comment = t.kind == Token::Kind::Comment;
    Node* n = create(comment ? NodeType::Comment : NodeType::ProcessingInstruction);
    if (!comment) n->name = t.name;
    n->text = t.data;
    link(n, at);
}

void TreeBuilder::addMissingAttributes(Node* to, Token& t) {
    for (Attribute& a : t.attrs)
        if (!to->attr(a.name)) to->attrs.push_back(std::move(a));
    t.attrs.clear();
}

void TreeBuilder::adjustForeignAttributes(Token& t, Ns ns) {
    static constexpr std::string_view kNamespaced[] = {
        "xlink:actuate", "xlink:arcrole", "xlink:href", "xlink:role", "xlink:show", "xlink:title",
        "xlink:type",    "xml:lang",      "xml:space",  "xmlns",      "xmlns:xlink",
    };
    for (Attribute& a : t.attrs) {
        if (ns == Ns::Svg) a.name = std::string(svgAttributeName(a.name));
        else if (ns == Ns::MathMl && a.name == "definitionurl") a.name = "definitionURL";
        a.namespaced = std::find(std::begin(kNamespaced), std::end(kNamespaced), a.name) != std::end(kNamespaced);
    }
}

// An element whose content is text up to its end tag.
void TreeBuilder::rawText(Token& t, Tokenizer::State state) {
    insertHtml(t);
    tokens_.state = state;
    originalMode_ = mode_;
    mode_ = Mode::Text;
}

// --- The stack of open elements ---

void TreeBuilder::popUntil(Tag tag) {
    while (stack_.size() > 1) {
        const bool found = current()->is(tag);
        pop();
        if (found) return;
    }
}

void TreeBuilder::popTo(std::initializer_list<Tag> tags) {
    while (stack_.size() > 1 &&
           std::none_of(tags.begin(), tags.end(), [&](Tag tag) { return current()->is(tag); }))
        pop();
}

int TreeBuilder::indexOf(const Node* node) const {
    for (size_t i = stack_.size(); i-- > 0;)
        if (stack_[i] == node) return static_cast<int>(i);
    return -1;
}

bool TreeBuilder::onStack(Tag tag) const {
    return std::any_of(stack_.begin(), stack_.end(), [&](const Node* n) { return n->is(tag); });
}

bool TreeBuilder::inScope(Tag tag, Scope scope) const {
    return inScope(scope, [tag](const Node& n) { return n.is(tag); });
}

bool TreeBuilder::inScope(std::initializer_list<Tag> tags, Scope scope) const {
    return inScope(scope, [&](const Node& n) {
        return std::any_of(tags.begin(), tags.end(), [&](Tag tag) { return n.is(tag); });
    });
}

void TreeBuilder::impliedEnds(Tag except) {
    while (current()->ns == Ns::Html && (tagKinds(current()->tag) & kImplied) && current()->tag != except) pop();
}

void TreeBuilder::closeP() {
    impliedEnds(Tag::P);
    popUntil(Tag::P);
}

void TreeBuilder::resetMode() {
    for (size_t i = stack_.size(); i-- > 0;) {
        const bool last = i == 0;
        const Node& n = last && context_ ? *context_ : *stack_[i];
        if (n.ns == Ns::Html) {
            switch (n.tag) {
                case Tag::Td: case Tag::Th:
                    if (!last) { mode_ = Mode::InCell; return; }
                    break;
                case Tag::Tr: mode_ = Mode::InRow; return;
                case Tag::Tbody: case Tag::Thead: case Tag::Tfoot: mode_ = Mode::InTableBody; return;
                case Tag::Caption: mode_ = Mode::InCaption; return;
                case Tag::Colgroup: mode_ = Mode::InColumnGroup; return;
                case Tag::Table: mode_ = Mode::InTable; return;
                case Tag::Template: mode_ = templateModes_.back(); return;
                case Tag::Head:
                    if (!last) { mode_ = Mode::InHead; return; }
                    break;
                case Tag::Body: mode_ = Mode::InBody; return;
                case Tag::Frameset: mode_ = Mode::InFrameset; return;
                case Tag::Html: mode_ = head_ ? Mode::AfterHead : Mode::BeforeHead; return;
                default: break;
            }
        }
    }
    mode_ = Mode::InBody;
}

// --- The active formatting elements ---

int TreeBuilder::formattingIndex(const Node* node) const {
    for (size_t i = formatting_.size(); i-- > 0;)
        if (formatting_[i] == node) return static_cast<int>(i);
    return -1;
}

void TreeBuilder::removeFormatting(const Node* node) {
    const int i = formattingIndex(node);
    if (i >= 0) formatting_.erase(formatting_.begin() + i);
}

void TreeBuilder::pushFormatting(Node* node) {
    // At most three alike since the last marker.
    int alike = 0;
    size_t earliest = 0;
    for (size_t i = formatting_.size(); i-- > 0 && formatting_[i];) {
        if (sameElement(*formatting_[i], *node)) {
            ++alike;
            earliest = i;
        }
    }
    if (alike >= 3) formatting_.erase(formatting_.begin() + static_cast<std::ptrdiff_t>(earliest));
    formatting_.push_back(node);
}

void TreeBuilder::reconstructFormatting() {
    size_t i = formatting_.size();
    while (i > 0 && formatting_[i - 1] && indexOf(formatting_[i - 1]) < 0) --i;
    for (; i < formatting_.size(); ++i) {
        formatting_[i] = open(copyElement(*formatting_[i]));
    }
}

void TreeBuilder::clearFormattingToMarker() {
    while (!formatting_.empty()) {
        const bool marker = !formatting_.back();
        formatting_.pop_back();
        if (marker) return;
    }
}

// The adoption agency algorithm: the end tag of a formatting element, which
// may not be the innermost open one.
bool TreeBuilder::adoption(Token& t) {
    const auto at = [](int i) { return static_cast<std::ptrdiff_t>(i); };
    if (current()->is(t.tag) && formattingIndex(current()) < 0) {
        pop();
        return false;
    }
    for (int outer = 0; outer < 8; ++outer) {
        Node* element = nullptr;
        for (size_t i = formatting_.size(); i-- > 0 && formatting_[i];) {
            if (formatting_[i]->is(t.tag)) {
                element = formatting_[i];
                break;
            }
        }
        if (!element) return anyOtherEnd(t);
        const int elementAt = indexOf(element);
        if (elementAt < 0) {
            removeFormatting(element);
            return false;
        }
        if (!inScope(Scope::Default, [&](const Node& n) { return &n == element; })) return false;

        int blockAt = elementAt + 1;
        while (blockAt < static_cast<int>(stack_.size()) && !isSpecial(*stack_[blockAt])) ++blockAt;
        if (blockAt == static_cast<int>(stack_.size())) {
            stack_.resize(static_cast<size_t>(elementAt));
            removeFormatting(element);
            return false;
        }
        Node* block = stack_[blockAt];
        Node* ancestor = stack_[elementAt - 1];
        int bookmark = formattingIndex(element);
        Node* last = block;
        bool moved = false;
        for (int inner = 1, i = blockAt - 1; i > elementAt; ++inner, --i) {
            Node* node = stack_[i];
            int listed = formattingIndex(node);
            if (inner > 3 && listed >= 0) {
                formatting_.erase(formatting_.begin() + at(listed));
                if (listed < bookmark) --bookmark;
                listed = -1;
            }
            if (listed < 0) {
                stack_.erase(stack_.begin() + at(i));
                continue;
            }
            Node* copy = copyElement(*node);
            formatting_[listed] = copy;
            stack_[i] = copy;
            if (!moved) {
                bookmark = listed + 1;
                moved = true;
            }
            unlink(last);
            link(last, {copy, nullptr});
            last = copy;
        }
        unlink(last);
        link(last, place(ancestor));

        Node* copy = copyElement(*element);
        while (Node* child = block->firstChild) {
            unlink(child);
            link(child, {copy, nullptr});
        }
        link(copy, {block, nullptr});
        const int listed = formattingIndex(element);
        formatting_.erase(formatting_.begin() + at(listed));
        if (listed < bookmark) --bookmark;
        formatting_.insert(formatting_.begin() + at(bookmark), copy);
        stack_.erase(stack_.begin() + at(indexOf(element)));
        stack_.insert(stack_.begin() + at(indexOf(block) + 1), copy);
    }
    return false;
}

bool TreeBuilder::anyOtherEnd(Token& t) {
    for (size_t i = stack_.size(); i-- > 0;) {
        const Node& n = *stack_[i];
        if (n.ns == Ns::Html && n.name == t.name) {
            if (i == 0) return false;
            stack_.resize(i);
            return false;
        }
        if (isSpecial(n)) return false;
    }
    return false;
}

// --- Foreign content: SVG and MathML ---

bool TreeBuilder::foreign(Token& t) {
    using Kind = Token::Kind;
    switch (t.kind) {
        case Kind::Nul: insertText("\xEF\xBF\xBD"); return false;
        case Kind::Whitespace: insertText(t.text); return false;
        case Kind::Chars:
            insertText(t.text);
            framesetOk_ = false;
            return false;
        case Kind::Comment: case Kind::Instruction: insertData(t, place()); return false;
        case Kind::StartTag: case Kind::EndTag: break;
        default: return false;
    }

    const bool start = t.kind == Kind::StartTag;
    bool breaksOut = false;  // a tag of HTML's: the foreign content was not closed
    switch (t.tag) {
        case Tag::B: case Tag::Big: case Tag::Blockquote: case Tag::Body: case Tag::Center: case Tag::Code:
        case Tag::Dd: case Tag::Div: case Tag::Dl: case Tag::Dt: case Tag::Em: case Tag::Embed: case Tag::H1:
        case Tag::H2: case Tag::H3: case Tag::H4: case Tag::H5: case Tag::H6: case Tag::Head: case Tag::Hr:
        case Tag::I: case Tag::Img: case Tag::Li: case Tag::Listing: case Tag::Menu: case Tag::Meta:
        case Tag::Nobr: case Tag::Ol: case Tag::Pre: case Tag::Ruby: case Tag::S: case Tag::Small:
        case Tag::Span: case Tag::Strong: case Tag::Strike: case Tag::Sub: case Tag::Sup: case Tag::Table:
        case Tag::Tt: case Tag::U: case Tag::Ul: case Tag::Var:
            breaksOut = start;
            break;
        case Tag::Br: case Tag::P: breaksOut = true; break;
        case Tag::Font:
            breaksOut = start && std::any_of(t.attrs.begin(), t.attrs.end(), [](const Attribute& a) {
                return a.name == "color" || a.name == "face" || a.name == "size";
            });
            break;
        default: break;
    }
    if (breaksOut) {
        while (current()->ns != Ns::Html && !isMathTextPoint(*current()) && !isHtmlPoint(*current())) pop();
        return html(mode_, t);
    }

    if (start) {
        const Ns ns = adjustedCurrent()->ns;
        adjustForeignAttributes(t, ns);
        insertForeign(t, ns);
        if (t.selfClosing) pop();
        return false;
    }

    for (size_t i = stack_.size() - 1; i > 0; --i) {
        const Node& n = *stack_[i];
        if (n.ns == Ns::Html) {
            if (n.tag == Tag::Template && t.tag != Tag::Template) return false;
            return html(mode_, t);
        }
        if (lowered(n.name) == t.name) {
            stack_.resize(i);
            return false;
        }
    }
    return false;
}

}  // namespace htmlayout::html
