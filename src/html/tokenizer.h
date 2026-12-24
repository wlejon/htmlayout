#pragma once
// HTML's tokenization stage (13.2.5). Tokens are pulled one at a time, because
// the tree builder changes how what follows is read (<title>, <script>, ...).

#include "html/parser.h"

#include <string>
#include <string_view>
#include <vector>

namespace htmlayout::html {

struct Token {
    // Characters come in runs: only whitespace, none of it leading a Chars run
    // in markup, or one NUL, which every insertion mode treats differently.
    enum class Kind : uint8_t { Whitespace, Chars, Nul, StartTag, EndTag, Comment, Instruction, Doctype, End };

    Kind kind = Kind::End;
    std::string_view text;  // characters; valid until the next token
    std::string name;       // tag, doctype, PI target
    std::string data;       // comment, PI
    Tag tag = Tag::Unknown;
    std::vector<Attribute> attrs;
    bool selfClosing = false;
    uint32_t line = 0;  // start tag: the line it ends on
    bool hasName = false, hasPublicId = false, hasSystemId = false, forceQuirks = false;  // doctype
    std::string publicId, systemId;

    bool isStart(Tag t) const { return kind == Kind::StartTag && tag == t; }
    bool isEnd(Tag t) const { return kind == Kind::EndTag && tag == t; }
    bool isCharacters() const { return kind <= Kind::Nul; }
};

class Tokenizer {
public:
    enum class State : uint8_t { Data, Rcdata, Rawtext, ScriptData, Plaintext, Cdata };

    explicit Tokenizer(std::string_view input);

    void next(Token& token);

    State state = State::Data;
    bool allowCdata = false;   // the current node is foreign: <![CDATA[ opens a section
    std::string lastStartTag;  // what ends RCDATA, RAWTEXT and script data

private:
    bool atEnd() const { return pos_ >= in_.size(); }
    char peek(size_t ahead = 0) const { return pos_ + ahead < in_.size() ? in_[pos_ + ahead] : '\0'; }
    bool startsWith(std::string_view lower) const;  // ASCII case-insensitively
    void skipSpace();

    bool markup(Token& token);        // at '<' in Data; false when it is text (or nothing)
    bool tag(Token& token, bool end);  // at the name; false at the end of input
    bool attributes(Token& token);
    void comment(Token& token);
    void bogusComment(Token& token, std::string_view opening = {});
    bool instruction(Token& token);
    void doctype(Token& token);
    void identifier(std::string& out, bool& has, Token& token, bool& done);
    void dataText(Token& token);
    void rawText(Token& token);
    void cdataText(Token& token);
    bool atEndTag() const;  // "</" lastStartTag and a delimiter
    size_t scriptEnd() const;
    void reference(std::string& out, bool inAttribute);  // at '&'

    std::string normalized_;  // the input, when it had carriage returns
    std::string_view in_;
    size_t pos_ = 0;
    size_t counted_ = 0;  // `line_` is the line of this position
    uint32_t line_ = 1;
    std::string scratch_;
};

}  // namespace htmlayout::html
