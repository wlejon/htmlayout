#pragma once
// HTML's tree construction stage (13.2.6): tokens in, a Tree out.

#include "html/parser.h"
#include "html/tokenizer.h"

#include <string>
#include <string_view>
#include <vector>

namespace htmlayout::html {

inline bool isMathTextPoint(const Node& n) {
    return n.ns == Ns::MathMl &&
           (n.tag == Tag::Mi || n.tag == Tag::Mo || n.tag == Tag::Mn || n.tag == Tag::Ms || n.tag == Tag::Mtext);
}
inline bool isSvgHtmlPoint(const Node& n) {
    return n.ns == Ns::Svg && (n.tag == Tag::ForeignObject || n.tag == Tag::Desc || n.tag == Tag::Title);
}
/// A foreign element that is special and ends a scope.
inline bool isForeignBoundary(const Node& n) {
    return isMathTextPoint(n) || isSvgHtmlPoint(n) || (n.ns == Ns::MathMl && n.tag == Tag::AnnotationXml);
}
inline bool isSpecial(const Node& n) {
    return n.ns == Ns::Html ? (tagKinds(n.tag) & kSpecial) != 0 : isForeignBoundary(n);
}

class TreeBuilder {
public:
    TreeBuilder(std::string_view html, const Options& options);

    Tree document();
    Tree fragment(const FragmentContext& context);

private:
    enum class Mode : uint8_t {
        Initial, BeforeHtml, BeforeHead, InHead, InHeadNoscript, AfterHead, InBody, Text, InTable, InTableText,
        InCaption, InColumnGroup, InTableBody, InRow, InCell, InTemplate, AfterBody, InFrameset, AfterFrameset,
        AfterAfterBody, AfterAfterFrameset,
    };
    struct Place {
        Node* parent;
        Node* before;
    };

    void run();
    // Each handles a token by one mode's rules. True: the mode changed and the
    // token is to be handled again.
    bool dispatch(Token& t);
    bool html(Mode mode, Token& t);
    bool foreign(Token& t);
    bool initial(Token& t);
    bool beforeHtml(Token& t);
    bool beforeHead(Token& t);
    bool inHead(Token& t);
    bool inHeadNoscript(Token& t);
    bool afterHead(Token& t);
    bool inBody(Token& t);
    bool inBodyStart(Token& t);
    bool inBodyEnd(Token& t);
    bool text(Token& t);
    bool inTable(Token& t);
    bool inTableText(Token& t);
    bool inCaption(Token& t);
    bool inColumnGroup(Token& t);
    bool inTableBody(Token& t);
    bool inRow(Token& t);
    bool inCell(Token& t);
    bool inTemplate(Token& t);
    bool afterBody(Token& t);
    bool inFrameset(Token& t);
    bool afterFrameset(Token& t);
    bool afterAfterBody(Token& t);
    bool afterAfterFrameset(Token& t);
    bool foster(Token& t);  // "in table", anything else
    bool switchTo(Mode mode) { mode_ = mode; return true; }

    // Nodes
    Node* create(NodeType type);
    Node* createElement(Token& t, Ns ns);
    Node* copyElement(const Node& from);
    static void unlink(Node* node);
    static void link(Node* node, Place at);
    Place place(Node* overrideTarget = nullptr);
    Node* open(Node* node);  // inserts it and makes it the current node
    Node* insertForeign(Token& t, Ns ns);
    Node* insertHtml(Token& t) { return insertForeign(t, Ns::Html); }
    Node* insertHtml(Tag tag);
    void insertVoid(Token& t);
    void insertText(std::string_view text);
    void insertSpaces(std::string_view text);  // the whitespace in it
    void insertData(const Token& t, Place at);  // a comment or a processing instruction
    static void addMissingAttributes(Node* to, Token& t);
    static void adjustForeignAttributes(Token& t, Ns ns);
    void rawText(Token& t, Tokenizer::State state);

    // The stack of open elements
    Node* current() const { return stack_.back(); }
    Node* adjustedCurrent() const { return context_ && stack_.size() == 1 ? context_ : stack_.back(); }
    void pop() { stack_.pop_back(); }
    void popUntil(Tag tag);          // up to and with it
    void popTo(std::initializer_list<Tag> tags);  // until the current node is one of them
    int indexOf(const Node* node) const;
    bool onStack(Tag tag) const;
    // "Parsing template contents": forms nest there.
    bool inTemplateContents() const { return onStack(Tag::Template) || (context_ && context_->is(Tag::Template)); }
    enum class Scope : uint8_t { Default, ListItem, Button, Table };
    template <class Match> bool inScope(Scope scope, Match&& match) const;
    bool inScope(Tag tag, Scope scope = Scope::Default) const;
    bool inScope(std::initializer_list<Tag> tags, Scope scope) const;
    void impliedEnds(Tag except = Tag::Unknown);
    void closeP();
    void closePInButtonScope() { if (inScope(Tag::P, Scope::Button)) closeP(); }
    void closeCell();
    bool closeCaption();
    bool leaveTableBody();
    bool leaveRow();
    void resetMode();

    // The list of active formatting elements; null is a marker
    void pushFormatting(Node* node);
    void reconstructFormatting();
    void clearFormattingToMarker();
    void removeFormatting(const Node* node);
    int formattingIndex(const Node* node) const;
    bool adoption(Token& t);
    bool anyOtherEnd(Token& t);

    Tree tree_;
    Tokenizer tokens_;
    bool scripting_;
    Node* document_ = nullptr;
    Node* context_ = nullptr;  // fragment parsing
    std::vector<Node*> stack_;
    std::vector<Node*> formatting_;
    std::vector<Mode> templateModes_;
    Mode mode_ = Mode::Initial;
    Mode originalMode_ = Mode::Initial;
    Node* head_ = nullptr;
    Node* form_ = nullptr;
    std::string tableText_;
    bool framesetOk_ = true;
    bool fostering_ = false;
    bool skipNewline_ = false;  // <pre>'s first
    bool stopped_ = false;
};

template <class Match>
bool TreeBuilder::inScope(Scope scope, Match&& match) const {
    for (size_t i = stack_.size(); i-- > 0;) {
        const Node& n = *stack_[i];
        if (match(n)) return true;
        if (n.ns != Ns::Html) {
            if (scope != Scope::Table && isForeignBoundary(n)) return false;
        } else if (scope == Scope::Table) {
            if (n.tag == Tag::Html || n.tag == Tag::Table || n.tag == Tag::Template) return false;
        } else {
            if (tagKinds(n.tag) & kScope) return false;
            if (scope == Scope::ListItem && (n.tag == Tag::Ol || n.tag == Tag::Ul)) return false;
            if (scope == Scope::Button && n.tag == Tag::Button) return false;
        }
    }
    return false;
}

}  // namespace htmlayout::html
