#pragma once
// The tokens of a rule's prelude as selector text. A token holds its name or
// string with the escapes read; here they are put back, so that `.w-1\/2` is
// still one class to the selector parser.
#include "css/selector.h"
#include "css/serialize.h"
#include "css/tokenizer.h"

#include <string>
#include <utility>
#include <vector>

namespace htmlayout::css {

inline void appendSelectorToken(std::string& out, const Token& tok) {
    switch (tok.type) {
        case TokenType::Ident: out += serializeIdent(tok.value); break;
        case TokenType::Function: out += serializeIdent(tok.value) + "("; break;
        case TokenType::AtKeyword: out += "@" + serializeIdent(tok.value); break;
        case TokenType::Hash: out += "#" + (tok.numeric != 0 ? tok.value : serializeIdent(tok.value)); break;
        case TokenType::String: out += serializeString(tok.value); break;
        case TokenType::Url: out += "url(" + serializeString(tok.value) + ")"; break;
        case TokenType::Dimension: out += tok.value + serializeIdent(tok.unit); break;
        case TokenType::Percentage: out += tok.value + "%"; break;
        case TokenType::EndOfFile: break;
        default: out += tok.value; break;
    }
}

// The `@namespace [prefix] <uri>;` whose keyword is the token at `at`, added to
// `out` in place of an earlier one of the prefix. Nothing for one that is not so.
inline void readNamespaceRule(const std::vector<Token>& tokens, size_t at, SelectorNamespaces& out) {
    const auto next = [&]() -> const Token* {
        do ++at;
        while (at < tokens.size() && tokens[at].type == TokenType::Whitespace);
        return at < tokens.size() ? &tokens[at] : nullptr;
    };
    const Token* t = next();
    std::string prefix;
    const bool prefixed = t && t->type == TokenType::Ident;
    if (prefixed) {
        prefix = t->value;
        t = next();
    }
    const bool call = t && t->type == TokenType::Function;
    if (call) t = next();
    if (!t || (t->type != TokenType::String && t->type != TokenType::Url)) return;
    const std::string uri = t->value;
    t = next();
    if (call && t && t->type == TokenType::RightParen) t = next();
    if (t && t->type != TokenType::Semicolon && t->type != TokenType::EndOfFile) return;
    if (!prefixed) {
        out.hasDefault = true;
        out.defaultUri = uri;
        return;
    }
    for (auto& [name, value] : out.prefixes)
        if (name == prefix) {
            value = uri;
            return;
        }
    out.prefixes.emplace_back(std::move(prefix), uri);
}

}  // namespace htmlayout::css
