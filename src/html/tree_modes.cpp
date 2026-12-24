// The insertion modes other than "in body": the document's outline, tables,
// templates and framesets (13.2.6.4).

#include "html/tree_builder.h"

#include <algorithm>
#include <cctype>

namespace htmlayout::html {

using Kind = Token::Kind;
using State = Tokenizer::State;

namespace {

bool sameIgnoringCase(std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](unsigned char x, unsigned char y) {
               return std::tolower(x) == std::tolower(y);
           });
}

Quirks quirksOf(const Token& t) {
    static constexpr std::string_view kPrefixes[] = {
        "+//Silmaril//dtd html Pro v0r11 19970101//",
        "-//AS//DTD HTML 3.0 asWedit + extensions//",
        "-//AdvaSoft Ltd//DTD HTML 3.0 asWedit + extensions//",
        "-//IETF//DTD HTML 2.0 Level 1//",
        "-//IETF//DTD HTML 2.0 Level 2//",
        "-//IETF//DTD HTML 2.0 Strict Level 1//",
        "-//IETF//DTD HTML 2.0 Strict Level 2//",
        "-//IETF//DTD HTML 2.0 Strict//",
        "-//IETF//DTD HTML 2.0//",
        "-//IETF//DTD HTML 2.1E//",
        "-//IETF//DTD HTML 3.0//",
        "-//IETF//DTD HTML 3.2 Final//",
        "-//IETF//DTD HTML 3.2//",
        "-//IETF//DTD HTML 3//",
        "-//IETF//DTD HTML Level 0//",
        "-//IETF//DTD HTML Level 1//",
        "-//IETF//DTD HTML Level 2//",
        "-//IETF//DTD HTML Level 3//",
        "-//IETF//DTD HTML Strict Level 0//",
        "-//IETF//DTD HTML Strict Level 1//",
        "-//IETF//DTD HTML Strict Level 2//",
        "-//IETF//DTD HTML Strict Level 3//",
        "-//IETF//DTD HTML Strict//",
        "-//IETF//DTD HTML//",
        "-//Metrius//DTD Metrius Presentational//",
        "-//Microsoft//DTD Internet Explorer 2.0 HTML Strict//",
        "-//Microsoft//DTD Internet Explorer 2.0 HTML//",
        "-//Microsoft//DTD Internet Explorer 2.0 Tables//",
        "-//Microsoft//DTD Internet Explorer 3.0 HTML Strict//",
        "-//Microsoft//DTD Internet Explorer 3.0 HTML//",
        "-//Microsoft//DTD Internet Explorer 3.0 Tables//",
        "-//Netscape Comm. Corp.//DTD HTML//",
        "-//Netscape Comm. Corp.//DTD Strict HTML//",
        "-//O'Reilly and Associates//DTD HTML 2.0//",
        "-//O'Reilly and Associates//DTD HTML Extended 1.0//",
        "-//O'Reilly and Associates//DTD HTML Extended Relaxed 1.0//",
        "-//SQ//DTD HTML 2.0 HoTMetaL + extensions//",
        "-//SoftQuad Software//DTD HoTMetaL PRO 6.0::19990601::extensions to HTML 4.0//",
        "-//SoftQuad//DTD HoTMetaL PRO 4.0::19971010::extensions to HTML 4.0//",
        "-//Spyglass//DTD HTML 2.0 Extended//",
        "-//Sun Microsystems Corp.//DTD HotJava HTML//",
        "-//Sun Microsystems Corp.//DTD HotJava Strict HTML//",
        "-//W3C//DTD HTML 3 1995-03-24//",
        "-//W3C//DTD HTML 3.2 Draft//",
        "-//W3C//DTD HTML 3.2 Final//",
        "-//W3C//DTD HTML 3.2//",
        "-//W3C//DTD HTML 3.2S Draft//",
        "-//W3C//DTD HTML 4.0 Frameset//",
        "-//W3C//DTD HTML 4.0 Transitional//",
        "-//W3C//DTD HTML Experimental 19960712//",
        "-//W3C//DTD HTML Experimental 970421//",
        "-//W3C//DTD W3 HTML//",
        "-//W3O//DTD W3 HTML 3.0//",
        "-//WebTechs//DTD Mozilla HTML 2.0//",
        "-//WebTechs//DTD Mozilla HTML//",
    };
    const auto publicStarts = [&](std::string_view prefix) {
        return t.hasPublicId && sameIgnoringCase(std::string_view(t.publicId).substr(0, prefix.size()), prefix);
    };
    if (t.forceQuirks || t.name != "html") return Quirks::Yes;
    if (t.hasPublicId && (sameIgnoringCase(t.publicId, "-//W3O//DTD W3 HTML Strict 3.0//EN//") ||
                          sameIgnoringCase(t.publicId, "-/W3C/DTD HTML 4.0 Transitional/EN") ||
                          sameIgnoringCase(t.publicId, "HTML")))
        return Quirks::Yes;
    if (sameIgnoringCase(t.systemId, "http://www.ibm.com/data/dtd/v11/ibmxhtml1-transitional.dtd"))
        return Quirks::Yes;
    if (std::any_of(std::begin(kPrefixes), std::end(kPrefixes), publicStarts)) return Quirks::Yes;
    if (publicStarts("-//W3C//DTD HTML 4.01 Frameset//") || publicStarts("-//W3C//DTD HTML 4.01 Transitional//"))
        return t.systemId.empty() ? Quirks::Yes : Quirks::Limited;
    if (publicStarts("-//W3C//DTD XHTML 1.0 Frameset//") || publicStarts("-//W3C//DTD XHTML 1.0 Transitional//"))
        return Quirks::Limited;
    return Quirks::No;
}

// Tags "before head" and its neighbours take as the start of the content;
// their other end tags are ignored.
bool isOutlineEnd(Tag tag) { return tag == Tag::Body || tag == Tag::Html || tag == Tag::Br; }

}  // namespace

bool TreeBuilder::html(Mode mode, Token& t) {
    switch (mode) {
        case Mode::Initial: return initial(t);
        case Mode::BeforeHtml: return beforeHtml(t);
        case Mode::BeforeHead: return beforeHead(t);
        case Mode::InHead: return inHead(t);
        case Mode::InHeadNoscript: return inHeadNoscript(t);
        case Mode::AfterHead: return afterHead(t);
        case Mode::InBody: return inBody(t);
        case Mode::Text: return text(t);
        case Mode::InTable: return inTable(t);
        case Mode::InTableText: return inTableText(t);
        case Mode::InCaption: return inCaption(t);
        case Mode::InColumnGroup: return inColumnGroup(t);
        case Mode::InTableBody: return inTableBody(t);
        case Mode::InRow: return inRow(t);
        case Mode::InCell: return inCell(t);
        case Mode::InTemplate: return inTemplate(t);
        case Mode::AfterBody: return afterBody(t);
        case Mode::InFrameset: return inFrameset(t);
        case Mode::AfterFrameset: return afterFrameset(t);
        case Mode::AfterAfterBody: return afterAfterBody(t);
        case Mode::AfterAfterFrameset: return afterAfterFrameset(t);
    }
    return false;
}

// --- Up to the body ---

bool TreeBuilder::initial(Token& t) {
    switch (t.kind) {
        case Kind::Whitespace: return false;
        case Kind::Comment: case Kind::Instruction: insertData(t, {document_, nullptr}); return false;
        case Kind::Doctype: {
            Node* n = create(NodeType::Doctype);
            n->name = t.name;
            n->publicId = t.publicId;
            n->systemId = t.systemId;
            link(n, {document_, nullptr});
            tree_.quirks = quirksOf(t);
            mode_ = Mode::BeforeHtml;
            return false;
        }
        default:
            tree_.quirks = Quirks::Yes;
            return switchTo(Mode::BeforeHtml);
    }
}

bool TreeBuilder::beforeHtml(Token& t) {
    const auto open = [&](Token& from) {
        Node* n = createElement(from, Ns::Html);
        link(n, {document_, nullptr});
        stack_.push_back(n);
        mode_ = Mode::BeforeHead;
    };
    switch (t.kind) {
        case Kind::Doctype: case Kind::Whitespace: return false;
        case Kind::Comment: case Kind::Instruction: insertData(t, {document_, nullptr}); return false;
        case Kind::StartTag:
            if (t.tag == Tag::Html) {
                open(t);
                return false;
            }
            break;
        case Kind::EndTag:
            if (t.tag != Tag::Head && !isOutlineEnd(t.tag)) return false;
            break;
        default: break;
    }
    Token implied;
    implied.tag = Tag::Html;
    implied.name = "html";
    open(implied);
    return true;
}

bool TreeBuilder::beforeHead(Token& t) {
    switch (t.kind) {
        case Kind::Doctype: case Kind::Whitespace: return false;
        case Kind::Comment: case Kind::Instruction: insertData(t, place()); return false;
        case Kind::StartTag:
            if (t.tag == Tag::Html) return inBody(t);
            if (t.tag == Tag::Head) {
                head_ = insertHtml(t);
                mode_ = Mode::InHead;
                return false;
            }
            break;
        case Kind::EndTag:
            if (t.tag != Tag::Head && !isOutlineEnd(t.tag)) return false;
            break;
        default: break;
    }
    head_ = insertHtml(Tag::Head);
    return switchTo(Mode::InHead);
}

bool TreeBuilder::inHead(Token& t) {
    switch (t.kind) {
        case Kind::Whitespace: insertText(t.text); return false;
        case Kind::Comment: case Kind::Instruction: insertData(t, place()); return false;
        case Kind::Doctype: return false;
        case Kind::StartTag:
            switch (t.tag) {
                case Tag::Html: return inBody(t);
                case Tag::Base: case Tag::Basefont: case Tag::Bgsound: case Tag::Link: case Tag::Meta:
                    insertVoid(t);
                    return false;
                case Tag::Title: rawText(t, State::Rcdata); return false;
                case Tag::Noscript:
                    if (!scripting_) {
                        insertHtml(t);
                        mode_ = Mode::InHeadNoscript;
                        return false;
                    }
                    [[fallthrough]];
                case Tag::Noframes: case Tag::Style: rawText(t, State::Rawtext); return false;
                case Tag::Script: rawText(t, State::ScriptData); return false;
                case Tag::Template:
                    formatting_.push_back(nullptr);
                    framesetOk_ = false;
                    mode_ = Mode::InTemplate;
                    templateModes_.push_back(Mode::InTemplate);
                    insertHtml(t);
                    return false;
                case Tag::Head: return false;
                default: break;
            }
            break;
        case Kind::EndTag:
            if (t.tag == Tag::Template) {
                if (!onStack(Tag::Template)) return false;
                popUntil(Tag::Template);
                clearFormattingToMarker();
                templateModes_.pop_back();
                resetMode();
                return false;
            }
            if (t.tag == Tag::Head) {
                pop();
                mode_ = Mode::AfterHead;
                return false;
            }
            if (!isOutlineEnd(t.tag)) return false;
            break;
        default: break;
    }
    pop();
    return switchTo(Mode::AfterHead);
}

bool TreeBuilder::inHeadNoscript(Token& t) {
    switch (t.kind) {
        case Kind::Doctype: return false;
        case Kind::Whitespace: case Kind::Comment: case Kind::Instruction: return inHead(t);
        case Kind::StartTag:
            switch (t.tag) {
                case Tag::Html: return inBody(t);
                case Tag::Basefont: case Tag::Bgsound: case Tag::Link: case Tag::Meta: case Tag::Noframes:
                case Tag::Style:
                    return inHead(t);
                case Tag::Head: case Tag::Noscript: return false;
                default: break;
            }
            break;
        case Kind::EndTag:
            if (t.tag == Tag::Noscript) {
                pop();
                mode_ = Mode::InHead;
                return false;
            }
            if (t.tag != Tag::Br) return false;
            break;
        default: break;
    }
    pop();
    return switchTo(Mode::InHead);
}

bool TreeBuilder::afterHead(Token& t) {
    switch (t.kind) {
        case Kind::Whitespace: insertText(t.text); return false;
        case Kind::Comment: case Kind::Instruction: insertData(t, place()); return false;
        case Kind::Doctype: return false;
        case Kind::StartTag:
            switch (t.tag) {
                case Tag::Html: return inBody(t);
                case Tag::Body:
                    insertHtml(t);
                    framesetOk_ = false;
                    mode_ = Mode::InBody;
                    return false;
                case Tag::Frameset:
                    insertHtml(t);
                    mode_ = Mode::InFrameset;
                    return false;
                case Tag::Base: case Tag::Basefont: case Tag::Bgsound: case Tag::Link: case Tag::Meta:
                case Tag::Noframes: case Tag::Script: case Tag::Style: case Tag::Template: case Tag::Title: {
                    // Back into the head it came after.
                    stack_.push_back(head_);
                    const bool again = inHead(t);
                    const int i = indexOf(head_);
                    if (i >= 0) stack_.erase(stack_.begin() + i);
                    return again;
                }
                case Tag::Head: return false;
                default: break;
            }
            break;
        case Kind::EndTag:
            if (t.tag == Tag::Template) return inHead(t);
            if (!isOutlineEnd(t.tag)) return false;
            break;
        default: break;
    }
    insertHtml(Tag::Body);
    framesetOk_ = true;
    return switchTo(Mode::InBody);
}

bool TreeBuilder::text(Token& t) {
    if (t.isCharacters()) {
        insertText(t.text);
        return false;
    }
    pop();
    mode_ = originalMode_;
    return t.kind == Kind::End;
}

// --- Tables ---

bool TreeBuilder::foster(Token& t) {
    fostering_ = true;
    const bool again = inBody(t);
    fostering_ = false;
    return again;
}

bool TreeBuilder::inTable(Token& t) {
    const auto toTable = [&] { popTo({Tag::Table, Tag::Template, Tag::Html}); };
    if (t.isCharacters()) {
        const Node& n = *current();
        if (!(n.is(Tag::Table) || n.is(Tag::Tbody) || n.is(Tag::Template) || n.is(Tag::Tfoot) || n.is(Tag::Thead) ||
              n.is(Tag::Tr)))
            return foster(t);
        tableText_.clear();
        originalMode_ = mode_;
        return switchTo(Mode::InTableText);
    }
    switch (t.kind) {
        case Kind::Comment: case Kind::Instruction: insertData(t, place()); return false;
        case Kind::Doctype: return false;
        case Kind::End: return inBody(t);
        case Kind::StartTag:
            switch (t.tag) {
                case Tag::Caption:
                    toTable();
                    formatting_.push_back(nullptr);
                    insertHtml(t);
                    mode_ = Mode::InCaption;
                    return false;
                case Tag::Colgroup:
                    toTable();
                    insertHtml(t);
                    mode_ = Mode::InColumnGroup;
                    return false;
                case Tag::Col:
                    toTable();
                    insertHtml(Tag::Colgroup);
                    return switchTo(Mode::InColumnGroup);
                case Tag::Tbody: case Tag::Tfoot: case Tag::Thead:
                    toTable();
                    insertHtml(t);
                    mode_ = Mode::InTableBody;
                    return false;
                case Tag::Td: case Tag::Th: case Tag::Tr:
                    toTable();
                    insertHtml(Tag::Tbody);
                    return switchTo(Mode::InTableBody);
                case Tag::Table:
                    if (!inScope(Tag::Table, Scope::Table)) return false;
                    popUntil(Tag::Table);
                    resetMode();
                    return true;
                case Tag::Style: case Tag::Script: case Tag::Template: return inHead(t);
                case Tag::Input: {
                    const auto type = std::find_if(t.attrs.begin(), t.attrs.end(),
                                                   [](const Attribute& a) { return a.name == "type"; });
                    if (type == t.attrs.end() || !sameIgnoringCase(type->value, "hidden")) break;
                    insertVoid(t);
                    return false;
                }
                case Tag::Form: {
                    const bool nests = inTemplateContents();
                    if (form_ && !nests) return false;
                    Node* n = insertHtml(t);
                    if (!nests) form_ = n;
                    pop();
                    return false;
                }
                default: break;
            }
            break;
        case Kind::EndTag:
            switch (t.tag) {
                case Tag::Table:
                    if (!inScope(Tag::Table, Scope::Table)) return false;
                    popUntil(Tag::Table);
                    resetMode();
                    return false;
                case Tag::Body: case Tag::Caption: case Tag::Col: case Tag::Colgroup: case Tag::Html:
                case Tag::Tbody: case Tag::Td: case Tag::Tfoot: case Tag::Th: case Tag::Thead: case Tag::Tr:
                    return false;
                case Tag::Template: return inHead(t);
                default: break;
            }
            break;
        default: break;
    }
    return foster(t);
}

bool TreeBuilder::inTableText(Token& t) {
    if (t.kind == Kind::Nul) return false;
    if (t.isCharacters()) {
        tableText_ += t.text;
        return false;
    }
    if (!tableText_.empty()) {
        if (std::all_of(tableText_.begin(), tableText_.end(),
                        [](unsigned char c) { return c != '\v' && std::isspace(c); })) {
            insertText(tableText_);
        } else {
            Token characters;
            characters.kind = Kind::Chars;
            characters.text = tableText_;
            foster(characters);
        }
    }
    return switchTo(originalMode_);
}

bool TreeBuilder::closeCaption() {
    if (!inScope(Tag::Caption, Scope::Table)) return false;
    impliedEnds();
    popUntil(Tag::Caption);
    clearFormattingToMarker();
    mode_ = Mode::InTable;
    return true;
}

bool TreeBuilder::inCaption(Token& t) {
    if (t.kind == Kind::EndTag) {
        switch (t.tag) {
            case Tag::Caption: closeCaption(); return false;
            case Tag::Table: return closeCaption();
            case Tag::Body: case Tag::Col: case Tag::Colgroup: case Tag::Html: case Tag::Tbody: case Tag::Td:
            case Tag::Tfoot: case Tag::Th: case Tag::Thead: case Tag::Tr:
                return false;
            default: break;
        }
    } else if (t.kind == Kind::StartTag) {
        switch (t.tag) {
            case Tag::Caption: case Tag::Col: case Tag::Colgroup: case Tag::Tbody: case Tag::Td: case Tag::Tfoot:
            case Tag::Th: case Tag::Thead: case Tag::Tr:
                return closeCaption();
            default: break;
        }
    }
    return inBody(t);
}

bool TreeBuilder::inColumnGroup(Token& t) {
    switch (t.kind) {
        case Kind::Whitespace: insertText(t.text); return false;
        case Kind::Comment: case Kind::Instruction: insertData(t, place()); return false;
        case Kind::Doctype: return false;
        case Kind::End: return inBody(t);
        case Kind::StartTag:
            if (t.tag == Tag::Html) return inBody(t);
            if (t.tag == Tag::Template) return inHead(t);
            if (t.tag == Tag::Col) {
                insertVoid(t);
                return false;
            }
            break;
        case Kind::EndTag:
            if (t.tag == Tag::Col) return false;
            if (t.tag == Tag::Template) return inHead(t);
            break;
        default: break;
    }
    if (!current()->is(Tag::Colgroup)) {
        if (t.kind == Kind::Chars) insertSpaces(t.text);
        return false;
    }
    pop();
    mode_ = Mode::InTable;
    return !t.isEnd(Tag::Colgroup);
}

bool TreeBuilder::leaveTableBody() {
    popTo({Tag::Tbody, Tag::Tfoot, Tag::Thead, Tag::Template, Tag::Html});
    pop();
    return switchTo(Mode::InTable);
}

bool TreeBuilder::inTableBody(Token& t) {
    const auto toBody = [&] { popTo({Tag::Tbody, Tag::Tfoot, Tag::Thead, Tag::Template, Tag::Html}); };
    const auto leave = [&] {
        return inScope({Tag::Tbody, Tag::Thead, Tag::Tfoot}, Scope::Table) && leaveTableBody();
    };
    if (t.kind == Kind::StartTag) {
        switch (t.tag) {
            case Tag::Tr:
                toBody();
                insertHtml(t);
                mode_ = Mode::InRow;
                return false;
            case Tag::Th: case Tag::Td:
                toBody();
                insertHtml(Tag::Tr);
                return switchTo(Mode::InRow);
            case Tag::Caption: case Tag::Col: case Tag::Colgroup: case Tag::Tbody: case Tag::Tfoot:
            case Tag::Thead:
                return leave();
            default: break;
        }
    } else if (t.kind == Kind::EndTag) {
        switch (t.tag) {
            case Tag::Tbody: case Tag::Tfoot: case Tag::Thead:
                if (inScope(t.tag, Scope::Table)) leaveTableBody();
                return false;
            case Tag::Table: return leave();
            case Tag::Body: case Tag::Caption: case Tag::Col: case Tag::Colgroup: case Tag::Html: case Tag::Td:
            case Tag::Th: case Tag::Tr:
                return false;
            default: break;
        }
    }
    return inTable(t);
}

bool TreeBuilder::leaveRow() {
    if (!inScope(Tag::Tr, Scope::Table)) return false;
    popTo({Tag::Tr, Tag::Template, Tag::Html});
    pop();
    return switchTo(Mode::InTableBody);
}

bool TreeBuilder::inRow(Token& t) {
    if (t.kind == Kind::StartTag) {
        switch (t.tag) {
            case Tag::Th: case Tag::Td:
                popTo({Tag::Tr, Tag::Template, Tag::Html});
                insertHtml(t);
                mode_ = Mode::InCell;
                formatting_.push_back(nullptr);
                return false;
            case Tag::Caption: case Tag::Col: case Tag::Colgroup: case Tag::Tbody: case Tag::Tfoot:
            case Tag::Thead: case Tag::Tr:
                return leaveRow();
            default: break;
        }
    } else if (t.kind == Kind::EndTag) {
        switch (t.tag) {
            case Tag::Tr: leaveRow(); return false;
            case Tag::Table: return leaveRow();
            case Tag::Tbody: case Tag::Tfoot: case Tag::Thead:
                return inScope(t.tag, Scope::Table) && leaveRow();
            case Tag::Body: case Tag::Caption: case Tag::Col: case Tag::Colgroup: case Tag::Html: case Tag::Td:
            case Tag::Th:
                return false;
            default: break;
        }
    }
    return inTable(t);
}

void TreeBuilder::closeCell() {
    impliedEnds();
    popTo({Tag::Td, Tag::Th});
    pop();
    clearFormattingToMarker();
    mode_ = Mode::InRow;
}

bool TreeBuilder::inCell(Token& t) {
    if (t.kind == Kind::StartTag) {
        switch (t.tag) {
            case Tag::Caption: case Tag::Col: case Tag::Colgroup: case Tag::Tbody: case Tag::Td: case Tag::Tfoot:
            case Tag::Th: case Tag::Thead: case Tag::Tr:
                if (!inScope({Tag::Td, Tag::Th}, Scope::Table)) return false;
                closeCell();
                return true;
            default: break;
        }
    } else if (t.kind == Kind::EndTag) {
        switch (t.tag) {
            case Tag::Td: case Tag::Th:
                if (!inScope(t.tag, Scope::Table)) return false;
                impliedEnds();
                popUntil(t.tag);
                clearFormattingToMarker();
                mode_ = Mode::InRow;
                return false;
            case Tag::Body: case Tag::Caption: case Tag::Col: case Tag::Colgroup: case Tag::Html: return false;
            case Tag::Table: case Tag::Tbody: case Tag::Tfoot: case Tag::Thead: case Tag::Tr:
                if (!inScope(t.tag, Scope::Table)) return false;
                closeCell();
                return true;
            default: break;
        }
    }
    return inBody(t);
}

// --- Templates ---

bool TreeBuilder::inTemplate(Token& t) {
    const auto become = [&](Mode mode) {
        templateModes_.back() = mode;
        return switchTo(mode);
    };
    switch (t.kind) {
        case Kind::StartTag:
            switch (t.tag) {
                case Tag::Base: case Tag::Basefont: case Tag::Bgsound: case Tag::Link: case Tag::Meta:
                case Tag::Noframes: case Tag::Script: case Tag::Style: case Tag::Template: case Tag::Title:
                    return inHead(t);
                case Tag::Caption: case Tag::Colgroup: case Tag::Tbody: case Tag::Tfoot: case Tag::Thead:
                    return become(Mode::InTable);
                case Tag::Col: return become(Mode::InColumnGroup);
                case Tag::Tr: return become(Mode::InTableBody);
                case Tag::Td: case Tag::Th: return become(Mode::InRow);
                default: return become(Mode::InBody);
            }
        case Kind::EndTag: return t.tag == Tag::Template && inHead(t);
        case Kind::End:
            if (!onStack(Tag::Template)) {
                stopped_ = true;
                return false;
            }
            popUntil(Tag::Template);
            clearFormattingToMarker();
            templateModes_.pop_back();
            resetMode();
            return true;
        default: return inBody(t);
    }
}

// --- After the body, and framesets ---

bool TreeBuilder::afterBody(Token& t) {
    switch (t.kind) {
        case Kind::Whitespace: return inBody(t);
        case Kind::Comment: case Kind::Instruction: insertData(t, {stack_[0], nullptr}); return false;
        case Kind::Doctype: return false;
        case Kind::StartTag:
            if (t.tag == Tag::Html) return inBody(t);
            break;
        case Kind::EndTag:
            if (t.tag == Tag::Html) {
                if (!context_) mode_ = Mode::AfterAfterBody;
                return false;
            }
            break;
        case Kind::End: stopped_ = true; return false;
        default: break;
    }
    return switchTo(Mode::InBody);
}

bool TreeBuilder::inFrameset(Token& t) {
    switch (t.kind) {
        case Kind::Whitespace: case Kind::Chars: insertSpaces(t.text); return false;
        case Kind::Comment: case Kind::Instruction: insertData(t, place()); return false;
        case Kind::StartTag:
            if (t.tag == Tag::Html) return inBody(t);
            if (t.tag == Tag::Noframes) return inHead(t);
            if (t.tag == Tag::Frameset) insertHtml(t);
            else if (t.tag == Tag::Frame) insertVoid(t);
            return false;
        case Kind::EndTag:
            if (t.tag != Tag::Frameset || stack_.size() == 1) return false;
            pop();
            if (!context_ && !current()->is(Tag::Frameset)) mode_ = Mode::AfterFrameset;
            return false;
        case Kind::End: stopped_ = true; return false;
        default: return false;
    }
}

bool TreeBuilder::afterFrameset(Token& t) {
    switch (t.kind) {
        case Kind::Whitespace: case Kind::Chars: insertSpaces(t.text); return false;
        case Kind::Comment: case Kind::Instruction: insertData(t, place()); return false;
        case Kind::StartTag:
            if (t.tag == Tag::Html) return inBody(t);
            if (t.tag == Tag::Noframes) return inHead(t);
            return false;
        case Kind::EndTag:
            if (t.tag == Tag::Html) mode_ = Mode::AfterAfterFrameset;
            return false;
        case Kind::End: stopped_ = true; return false;
        default: return false;
    }
}

bool TreeBuilder::afterAfterBody(Token& t) {
    switch (t.kind) {
        case Kind::Comment: case Kind::Instruction: insertData(t, {document_, nullptr}); return false;
        case Kind::Doctype: return false;
        case Kind::Whitespace: return inBody(t);
        case Kind::End: stopped_ = true; return false;
        default: break;
    }
    if (t.isStart(Tag::Html)) return inBody(t);
    return switchTo(Mode::InBody);
}

bool TreeBuilder::afterAfterFrameset(Token& t) {
    switch (t.kind) {
        case Kind::Comment: case Kind::Instruction: insertData(t, {document_, nullptr}); return false;
        case Kind::Whitespace: case Kind::Chars: insertSpaces(t.text); return false;
        case Kind::StartTag:
            if (t.tag == Tag::Html) return inBody(t);
            if (t.tag == Tag::Noframes) return inHead(t);
            return false;
        case Kind::End: stopped_ = true; return false;
        default: return false;
    }
}

}  // namespace htmlayout::html
