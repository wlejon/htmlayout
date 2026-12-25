#pragma once
// The tokens of a rule's prelude as selector text. A token holds its name or
// string with the escapes read; here they are put back, so that `.w-1\/2` is
// still one class to the selector parser.
#include "css/serialize.h"
#include "css/tokenizer.h"

#include <string>

namespace htmlayout::css {

inline void appendSelectorToken(std::string& out, const Token& tok) {
    switch (tok.type) {
        case TokenType::Ident: out += serializeIdent(tok.value); break;
        case TokenType::Function: out += serializeIdent(tok.value) + "("; break;
        case TokenType::AtKeyword: out += "@" + serializeIdent(tok.value); break;
        case TokenType::Hash: out += "#" + serializeIdent(tok.value); break;
        case TokenType::String: out += serializeString(tok.value); break;
        case TokenType::Url: out += "url(" + serializeString(tok.value) + ")"; break;
        case TokenType::Dimension: out += tok.value + serializeIdent(tok.unit); break;
        case TokenType::Percentage: out += tok.value + "%"; break;
        case TokenType::EndOfFile: break;
        default: out += tok.value; break;
    }
}

}  // namespace htmlayout::css
