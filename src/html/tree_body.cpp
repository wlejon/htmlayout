// The "in body" insertion mode (13.2.6.4.7), which most content is parsed by
// and most other modes fall back on.

#include "html/tree_builder.h"

#include <algorithm>
#include <cctype>

namespace htmlayout::html {

using Kind = Token::Kind;
using State = Tokenizer::State;

namespace {

bool isHeading(const Node& n) { return n.ns == Ns::Html && n.tag >= Tag::H1 && n.tag <= Tag::H6; }

bool isHiddenInput(const Token& t) {
    for (const Attribute& a : t.attrs) {
        if (a.name != "type") continue;
        std::string v = a.value;
        for (char& c : v) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return v == "hidden";
    }
    return false;
}

}  // namespace

bool TreeBuilder::inBody(Token& t) {
    switch (t.kind) {
        case Kind::Nul: case Kind::Doctype: return false;
        case Kind::Whitespace:
            reconstructFormatting();
            insertText(t.text);
            return false;
        case Kind::Chars:
            reconstructFormatting();
            insertText(t.text);
            framesetOk_ = false;
            return false;
        case Kind::Comment: case Kind::Instruction: insertData(t, place()); return false;
        case Kind::StartTag: return inBodyStart(t);
        case Kind::EndTag: return inBodyEnd(t);
        case Kind::End:
            if (!templateModes_.empty()) return inTemplate(t);
            stopped_ = true;
            return false;
    }
    return false;
}

bool TreeBuilder::inBodyStart(Token& t) {
    switch (t.tag) {
        case Tag::Html:
            if (!onStack(Tag::Template)) addMissingAttributes(stack_[0], t);
            return false;

        case Tag::Base: case Tag::Basefont: case Tag::Bgsound: case Tag::Link: case Tag::Meta: case Tag::Noframes:
        case Tag::Script: case Tag::Style: case Tag::Template: case Tag::Title:
            return inHead(t);

        case Tag::Body:
            if (stack_.size() < 2 || !stack_[1]->is(Tag::Body) || onStack(Tag::Template)) return false;
            framesetOk_ = false;
            addMissingAttributes(stack_[1], t);
            return false;

        case Tag::Frameset:
            if (stack_.size() < 2 || !stack_[1]->is(Tag::Body) || !framesetOk_) return false;
            unlink(stack_[1]);
            stack_.resize(1);
            insertHtml(t);
            mode_ = Mode::InFrameset;
            return false;

        case Tag::Address: case Tag::Article: case Tag::Aside: case Tag::Blockquote: case Tag::Center:
        case Tag::Details: case Tag::Dialog: case Tag::Dir: case Tag::Div: case Tag::Dl: case Tag::Fieldset:
        case Tag::Figcaption: case Tag::Figure: case Tag::Footer: case Tag::Header: case Tag::Hgroup:
        case Tag::Main: case Tag::Menu: case Tag::Nav: case Tag::Ol: case Tag::P: case Tag::Search:
        case Tag::Section: case Tag::Summary: case Tag::Ul:
            closePInButtonScope();
            insertHtml(t);
            return false;

        case Tag::H1: case Tag::H2: case Tag::H3: case Tag::H4: case Tag::H5: case Tag::H6:
            closePInButtonScope();
            if (isHeading(*current())) pop();
            insertHtml(t);
            return false;

        case Tag::Pre: case Tag::Listing:
            closePInButtonScope();
            insertHtml(t);
            skipNewline_ = true;
            framesetOk_ = false;
            return false;

        case Tag::Form: {
            const bool nests = inTemplateContents();
            if (form_ && !nests) return false;
            closePInButtonScope();
            Node* n = insertHtml(t);
            if (!nests) form_ = n;
            return false;
        }

        case Tag::Li: case Tag::Dd: case Tag::Dt:
            // Closes the item it follows.
            framesetOk_ = false;
            for (size_t i = stack_.size(); i-- > 0;) {
                const Node& n = *stack_[i];
                const bool item = t.tag == Tag::Li ? n.is(Tag::Li) : n.is(Tag::Dd) || n.is(Tag::Dt);
                if (item) {
                    stack_.resize(i);
                    break;
                }
                if (n.is(Tag::Address) || n.is(Tag::Div) || n.is(Tag::P)) continue;
                if (isSpecial(n)) break;
            }
            closePInButtonScope();
            insertHtml(t);
            return false;

        case Tag::Plaintext:
            closePInButtonScope();
            insertHtml(t);
            tokens_.state = State::Plaintext;
            return false;

        case Tag::Button:
            if (inScope(Tag::Button)) popUntil(Tag::Button);
            reconstructFormatting();
            insertHtml(t);
            framesetOk_ = false;
            return false;

        case Tag::A:
            for (size_t i = formatting_.size(); i-- > 0 && formatting_[i];) {
                if (!formatting_[i]->is(Tag::A)) continue;
                Node* open = formatting_[i];
                adoption(t);
                removeFormatting(open);
                if (const int at = indexOf(open); at >= 0) stack_.erase(stack_.begin() + at);
                break;
            }
            reconstructFormatting();
            pushFormatting(insertHtml(t));
            return false;

        case Tag::B: case Tag::Big: case Tag::Code: case Tag::Em: case Tag::Font: case Tag::I: case Tag::S:
        case Tag::Small: case Tag::Strike: case Tag::Strong: case Tag::Tt: case Tag::U:
            reconstructFormatting();
            pushFormatting(insertHtml(t));
            return false;

        case Tag::Nobr:
            reconstructFormatting();
            if (inScope(Tag::Nobr)) {
                adoption(t);
                reconstructFormatting();
            }
            pushFormatting(insertHtml(t));
            return false;

        case Tag::Applet: case Tag::Marquee: case Tag::Object:
            reconstructFormatting();
            insertHtml(t);
            formatting_.push_back(nullptr);
            framesetOk_ = false;
            return false;

        case Tag::Table:
            if (tree_.quirks != Quirks::Yes) closePInButtonScope();
            insertHtml(t);
            framesetOk_ = false;
            mode_ = Mode::InTable;
            return false;

        case Tag::Area: case Tag::Br: case Tag::Embed: case Tag::Img: case Tag::Keygen: case Tag::Wbr:
            reconstructFormatting();
            insertVoid(t);
            framesetOk_ = false;
            return false;

        case Tag::Input: {
            if (context_ && context_->is(Tag::Select)) return false;
            if (inScope(Tag::Select)) popUntil(Tag::Select);
            const bool hidden = isHiddenInput(t);
            reconstructFormatting();
            insertVoid(t);
            if (!hidden) framesetOk_ = false;
            return false;
        }

        case Tag::Param: case Tag::Source: case Tag::Track: insertVoid(t); return false;

        case Tag::Hr:
            closePInButtonScope();
            if (inScope(Tag::Select)) impliedEnds();
            insertVoid(t);
            framesetOk_ = false;
            return false;

        case Tag::Image:
            t.tag = Tag::Img;
            t.name = "img";
            return true;

        case Tag::Textarea:
            rawText(t, State::Rcdata);
            skipNewline_ = true;
            framesetOk_ = false;
            return false;

        case Tag::Xmp:
            closePInButtonScope();
            reconstructFormatting();
            framesetOk_ = false;
            rawText(t, State::Rawtext);
            return false;

        case Tag::Iframe:
            framesetOk_ = false;
            rawText(t, State::Rawtext);
            return false;

        case Tag::Noembed: rawText(t, State::Rawtext); return false;

        case Tag::Noscript:
            if (scripting_) {
                rawText(t, State::Rawtext);
                return false;
            }
            break;

        case Tag::Select:
            if (context_ && context_->is(Tag::Select)) return false;
            if (inScope(Tag::Select)) {  // a second one closes the first
                popUntil(Tag::Select);
                return false;
            }
            reconstructFormatting();
            insertHtml(t);
            framesetOk_ = false;
            return false;

        case Tag::Option: case Tag::Optgroup:
            if (inScope(Tag::Select)) impliedEnds(t.tag == Tag::Option ? Tag::Optgroup : Tag::Unknown);
            else if (current()->is(Tag::Option)) pop();
            reconstructFormatting();
            insertHtml(t);
            return false;

        case Tag::Rb: case Tag::Rtc:
            if (inScope(Tag::Ruby)) impliedEnds();
            insertHtml(t);
            return false;

        case Tag::Rp: case Tag::Rt:
            if (inScope(Tag::Ruby)) impliedEnds(Tag::Rtc);
            insertHtml(t);
            return false;

        case Tag::Math: case Tag::Svg: {
            const Ns ns = t.tag == Tag::Svg ? Ns::Svg : Ns::MathMl;
            reconstructFormatting();
            adjustForeignAttributes(t, ns);
            insertForeign(t, ns);
            if (t.selfClosing) pop();
            return false;
        }

        case Tag::Caption: case Tag::Col: case Tag::Colgroup: case Tag::Frame: case Tag::Head: case Tag::Tbody:
        case Tag::Td: case Tag::Tfoot: case Tag::Th: case Tag::Thead: case Tag::Tr:
            return false;

        default: break;
    }
    reconstructFormatting();
    insertHtml(t);
    return false;
}

bool TreeBuilder::inBodyEnd(Token& t) {
    switch (t.tag) {
        case Tag::Template: return inHead(t);

        case Tag::Body: case Tag::Html:
            if (!inScope(Tag::Body)) return false;
            mode_ = Mode::AfterBody;
            return t.tag == Tag::Html;

        case Tag::Address: case Tag::Article: case Tag::Aside: case Tag::Blockquote: case Tag::Button:
        case Tag::Center: case Tag::Details: case Tag::Dialog: case Tag::Dir: case Tag::Div: case Tag::Dl:
        case Tag::Fieldset: case Tag::Figcaption: case Tag::Figure: case Tag::Footer: case Tag::Header:
        case Tag::Hgroup: case Tag::Listing: case Tag::Main: case Tag::Menu: case Tag::Nav: case Tag::Ol:
        case Tag::Pre: case Tag::Search: case Tag::Section: case Tag::Select: case Tag::Summary: case Tag::Ul:
        case Tag::Dd: case Tag::Dt:
            if (inScope(t.tag)) popUntil(t.tag);
            return false;

        case Tag::Form: {
            if (inTemplateContents()) {
                if (inScope(Tag::Form)) popUntil(Tag::Form);
                return false;
            }
            const Node* form = form_;
            form_ = nullptr;
            if (!form || !inScope(Scope::Default, [&](const Node& n) { return &n == form; })) return false;
            impliedEnds();
            stack_.erase(stack_.begin() + indexOf(form));
            return false;
        }

        case Tag::P:
            if (!inScope(Tag::P, Scope::Button)) insertHtml(Tag::P);
            closeP();
            return false;

        case Tag::Li:
            if (inScope(Tag::Li, Scope::ListItem)) popUntil(Tag::Li);
            return false;

        case Tag::H1: case Tag::H2: case Tag::H3: case Tag::H4: case Tag::H5: case Tag::H6:
            if (!inScope(Scope::Default, isHeading)) return false;
            while (!isHeading(*current())) pop();
            pop();
            return false;

        case Tag::A: case Tag::B: case Tag::Big: case Tag::Code: case Tag::Em: case Tag::Font: case Tag::I:
        case Tag::Nobr: case Tag::S: case Tag::Small: case Tag::Strike: case Tag::Strong: case Tag::Tt:
        case Tag::U:
            return adoption(t);

        case Tag::Applet: case Tag::Marquee: case Tag::Object:
            if (!inScope(t.tag)) return false;
            popUntil(t.tag);
            clearFormattingToMarker();
            return false;

        case Tag::Br:
            t.kind = Kind::StartTag;
            return inBodyStart(t);

        default: return anyOtherEnd(t);
    }
}

}  // namespace htmlayout::html
