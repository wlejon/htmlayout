#include "css/parser.h"
#include "css/math_functions.h"
#include "css/nesting.h"
#include "css/selector_text.h"
#include "css/container_query.h"
#include "css/text_values.h"
#include "css/value_functions.h"
#include "../from_chars_compat.h"
#include <algorithm>
#include <atomic>
#include <charconv>
#include <cstdint>
#include <cctype>
#include <cstring>
#include <utility>

namespace htmlayout::css {

bool evaluateSupportsCondition(const std::string& condition);

namespace {

class Parser {
public:
    explicit Parser(const std::vector<Token>& tokens) : m_tokens(tokens), m_pos(0) {}

    Stylesheet parseStylesheet() {
        Stylesheet sheet;
        m_sheet = &sheet;
        Scope top{&sheet.rules, &sheet.mediaBlocks, {}};
        skipWhitespace();
        while (!atEnd()) {
            const size_t before = m_pos;
            if (peek().type == TokenType::AtKeyword) {
                const std::string& kw = peek().value;
                if (kw == "media" || kw == "supports" || kw == "layer" || kw == "container" ||
                    kw == "starting-style" || kw == "position-try" || kw == "scope" || kw == "property" ||
                    kw == "function" || kw == "font-palette-values" || kw == "font-feature-values") {
                    // @media blocks land in sheet.mediaBlocks, @layer in
                    // sheet.layerBlocks, @container in sheet.containerBlocks;
                    // a true @supports contributes its rules straight to
                    // sheet.rules.
                    parseConditionalAtRule(top, nullptr, {});
                } else if (peek().value == "import") {
                    auto importRule = parseImportRule();
                    if (!importRule.url.empty()) {
                        sheet.imports.push_back(std::move(importRule));
                    }
                } else if (peek().value == "keyframes" || peek().value == "-webkit-keyframes") {
                    auto kf = parseKeyframesRule();
                    if (!kf.name.empty()) {
                        sheet.keyframes.push_back(std::move(kf));
                    }
                } else if (kw == "namespace") {
                    if (m_nextSourcePos == 1) readNamespaceRule(m_tokens, m_pos, sheet.namespaces);
                    consumeAtRule();
                } else if (peek().value == "font-face") {
                    auto ff = parseFontFaceRule();
                    if (!ff.family.empty() && !ff.src.empty()) {
                        sheet.fontFaces.push_back(std::move(ff));
                    }
                } else {
                    // @charset, etc. — skip gracefully
                    consumeAtRule();
                }
                skipWhitespace();
                continue;
            }
            // Try to parse a qualified rule (selector { declarations })
            parseQualifiedRule(top, nullptr);
            if (m_pos == before && !atEnd()) advance();
            skipWhitespace();
        }
        m_sheet = nullptr;
        return sheet;
    }

    std::vector<Declaration> parseDeclarationList() {
        std::vector<Declaration> decls;
        skipWhitespace();
        while (!atEnd()) {
            skipWhitespace();
            if (atEnd()) break;
            if (peek().type == TokenType::Semicolon || peek().type == TokenType::RightBrace) {
                advance();
                continue;
            }
            const size_t before = m_pos;
            auto decl = parseDeclaration();
            if (!decl.property.empty()) {
                decls.push_back(std::move(decl));
            }
            if (m_pos == before && !atEnd()) {
                advance();
            }
        }
        return decls;
    }

private:
    const std::vector<Token>& m_tokens;
    size_t m_pos;

    bool atEnd() const {
        return m_pos >= m_tokens.size() || m_tokens[m_pos].type == TokenType::EndOfFile;
    }

    const Token& peek() const {
        static const Token eof{TokenType::EndOfFile, "", 0.0, ""};
        return m_pos < m_tokens.size() ? m_tokens[m_pos] : eof;
    }

    const Token& advance() {
        const Token& tok = peek();
        if (m_pos < m_tokens.size()) m_pos++;
        return tok;
    }

    void skipWhitespace() {
        while (!atEnd() && peek().type == TokenType::Whitespace) advance();
    }

    // ------------------------------------------------------------------
    // Rule lists and style-rule bodies, including css-nesting-1.
    //
    // Nested rules are desugared as they are parsed: every style rule, or
    // run of declarations between nested rules, is emitted as a flat Rule
    // (selector resolved by css/nesting.cpp) into the current Scope, and a
    // nested @media becomes its own MediaBlock carrying the enclosing
    // conditions. Rule::sourcePos records the emission order so the cascade
    // can interleave plain and @media rules correctly.
    //
    // The conditional group rules nest in any order: @media / @supports
    // anywhere; @layer anywhere (a nested layer's name is qualified by its
    // parent's, `a.b`); @container anywhere, carrying the enclosing @media
    // conditions, container queries and layer (ContainerBlock::
    // mediaConditions / enclosing / layer). Inside a container query, an
    // @media, @layer or further @container becomes its own ContainerBlock
    // with the combined conditions.

    struct Scope {
        std::vector<Rule>* rules = nullptr;             // where style rules go
        std::vector<MediaBlock>* mediaOut = nullptr;    // nested @media; null = dropped
        std::vector<std::string> mediaConds;            // enclosing @media conditions
        bool inLayer = false;                           // inside an @layer block
        std::string layer;                              // its full name
        std::vector<ContainerQuery> containers;         // enclosing @container queries
        bool dead = false;                              // inside a false @supports
        bool startingStyle = false;                     // inside @starting-style
        std::shared_ptr<const ScopeLimits> limits;      // the innermost @scope
    };

    // What declarations written straight into an @scope apply to.
    static const std::vector<std::string>& scopeSelf() {
        static const std::vector<std::string> self{":where(:scope)"};
        return self;
    }

    // Parse a block body (the '{' consumed) into a new ContainerBlock whose
    // queries are `queries` (the last is the block's own) and whose media
    // conditions and layer are the given ones.
    void parseContainerBody(const Scope& s, std::vector<ContainerQuery> queries,
                            std::vector<std::string> mediaConds, bool inLayer,
                            const std::string& layer,
                            const std::vector<std::string>* parents,
                            const std::string& selText) {
        ContainerBlock cb;
        cb.name = queries.back().name;
        cb.condition = queries.back().condition;
        cb.parsed = queries.back().parsed;
        cb.enclosing.assign(queries.begin(), queries.end() - 1);
        cb.mediaConditions = mediaConds;
        cb.layered = inLayer;
        cb.layer = layer;
        Scope inner{&cb.rules, nullptr, std::move(mediaConds)};
        inner.inLayer = inLayer;
        inner.layer = layer;
        inner.containers = std::move(queries);
        inner.dead = s.dead;
        inner.startingStyle = s.startingStyle;
        inner.limits = s.limits;
        parseBody(inner, parents, selText);
        if (!cb.rules.empty()) m_sheet->containerBlocks.push_back(std::move(cb));
    }

    Stylesheet* m_sheet = nullptr;
    size_t m_nextSourcePos = 1;
    static constexpr int kMaxBodyDepth = 128;
    int m_bodyDepth = 0;

    void emit(Scope& s, Rule rule) {
        rule.sourcePos = m_nextSourcePos++;
        rule.startingStyle = s.startingStyle;
        rule.limits = s.limits;
        s.rules->push_back(std::move(rule));
    }

    // Collect an at-rule prelude up to '{' (consumed) — false if the rule
    // ends first (a ';' is consumed too).
    bool collectPrelude(std::string& out) {
        advance(); // @keyword
        skipWhitespace();
        std::string text;
        while (!atEnd() && peek().type != TokenType::LeftBrace &&
               peek().type != TokenType::Semicolon && peek().type != TokenType::RightBrace) {
            text += tokenToString(advance());
        }
        out = trim(text);
        if (!atEnd() && peek().type == TokenType::Semicolon) { advance(); return false; }
        if (atEnd() || peek().type != TokenType::LeftBrace) return false;
        advance(); // '{'
        return true;
    }

    // Skip the rest of a block whose '{' was already consumed.
    void skipBlockBody() {
        int depth = 1;
        while (!atEnd()) {
            auto t = advance().type;
            if (t == TokenType::LeftBrace) depth++;
            else if (t == TokenType::RightBrace && --depth == 0) return;
        }
    }

    // Does the item at the cursor start a nested rule rather than a
    // declaration? A '{' reached before any top-level ';' or '}' means a
    // rule (css-syntax-3 would try the declaration first and reparse; the
    // outcome is the same outside custom properties whose value holds a
    // {} block, which are always taken as declarations here).
    bool nextIsNestedRule() const {
        size_t p = m_pos;
        auto at = [&](size_t i) -> const Token& {
            static const Token eof{TokenType::EndOfFile, "", 0.0, ""};
            return i < m_tokens.size() ? m_tokens[i] : eof;
        };
        if (at(p).type == TokenType::Ident && at(p).value.rfind("--", 0) == 0) {
            size_t q = p + 1;
            while (at(q).type == TokenType::Whitespace) q++;
            if (at(q).type == TokenType::Colon) return false;
        }
        int depth = 0;
        for (; p < m_tokens.size(); p++) {
            auto t = m_tokens[p].type;
            if (t == TokenType::EndOfFile) return false;
            if (t == TokenType::Function || t == TokenType::LeftParen ||
                t == TokenType::LeftBracket) depth++;
            else if (t == TokenType::RightParen || t == TokenType::RightBracket) {
                if (depth > 0) depth--;
            } else if (depth == 0) {
                if (t == TokenType::Semicolon || t == TokenType::RightBrace) return false;
                if (t == TokenType::LeftBrace) return true;
            }
        }
        return false;
    }

    // Parse the contents of a block whose '{' was consumed, up to and
    // including its '}'. `parents` non-null means a style rule's body (or a
    // conditional rule nested in one): declarations are allowed and apply
    // to `selText`. Null means a plain rule list.
    void parseBody(Scope& s, const std::vector<std::string>* parents,
                   const std::string& selText, bool emitEmptySelf = false) {
        // Blocks nest by recursion; past a depth no real sheet reaches, the
        // block is dropped whole rather than running the stack out.
        if (m_bodyDepth >= kMaxBodyDepth) { skipBlockBody(); return; }
        struct DepthGuard {
            int& d;
            explicit DepthGuard(int& x) : d(x) { ++d; }
            ~DepthGuard() { --d; }
        } guard(m_bodyDepth);
        Rule pending;
        pending.selector = selText;
        bool sawNested = false;
        auto flush = [&]() {
            if (pending.declarations.empty()) return;
            Rule r;
            r.selector = selText;
            r.declarations = std::move(pending.declarations);
            pending.declarations.clear();
            emit(s, std::move(r));
        };
        skipWhitespace();
        while (!atEnd() && peek().type != TokenType::RightBrace) {
            if (peek().type == TokenType::Whitespace || peek().type == TokenType::Semicolon) {
                advance();
                continue;
            }
            const size_t before = m_pos;
            if (peek().type == TokenType::AtKeyword) {
                sawNested = true;
                flush();
                parseConditionalAtRule(s, parents, selText);
                if (m_pos == before && !atEnd() && peek().type != TokenType::RightBrace) advance();
                continue;
            }
            if (!parents || nextIsNestedRule()) {
                sawNested = true;
                flush();
                parseQualifiedRule(s, parents);
                if (m_pos == before && !atEnd() && peek().type != TokenType::RightBrace) advance();
                continue;
            }
            auto decl = parseDeclaration();
            if (!decl.property.empty()) pending.declarations.push_back(std::move(decl));
            if (m_pos == before && !atEnd() && peek().type != TokenType::RightBrace) advance();
        }
        if (!atEnd() && peek().type == TokenType::RightBrace) advance();
        if (!pending.declarations.empty()) flush();
        else if (emitEmptySelf && !sawNested) emit(s, std::move(pending));
    }

    // @media / @supports / @container (and anything else, skipped) at the
    // cursor, in a rule list or nested in a style rule.
    void parseConditionalAtRule(Scope& s, const std::vector<std::string>* parents,
                                const std::string& selText) {
        const std::string name = peek().value;
        if (name == "media") {
            std::string cond;
            if (!collectPrelude(cond)) return;
            if (!s.containers.empty() && !s.dead) {
                // @media inside @container: the same container queries, with
                // one more media condition.
                std::vector<std::string> conds = s.mediaConds;
                conds.push_back(cond);
                parseContainerBody(s, s.containers, std::move(conds), s.inLayer, s.layer,
                                   parents, selText);
                return;
            }
            if (!s.mediaOut) { skipBlockBody(); return; }
            MediaBlock mb;
            mb.condition = cond;
            mb.andConditions = s.mediaConds;
            Scope inner = s;
            inner.rules = &mb.rules;
            inner.mediaConds.push_back(cond);
            parseBody(inner, parents, selText);
            s.mediaOut->push_back(std::move(mb));
            return;
        }
        if (name == "supports") {
            std::string cond;
            if (!collectPrelude(cond)) return;
            if (evaluateSupportsCondition(cond)) {
                parseBody(s, parents, selText);
            } else {
                std::vector<Rule> dropped;
                std::vector<MediaBlock> droppedMedia;
                Scope dead{&dropped, &droppedMedia, {}};
                dead.dead = true;
                parseBody(dead, parents, selText);
            }
            return;
        }
        if (name == "container" && m_sheet && !s.dead) {
            std::string prelude;
            if (!collectPrelude(prelude)) return;
            ContainerQuery q;
            splitContainerPrelude(prelude, q);
            // A query with no condition matches nothing (css-contain-3
            // requires one); its rules are dropped.
            if (q.condition.empty()) { skipBlockBody(); return; }
            q.parsed = ContainerCondition::parse(q.condition);
            std::vector<ContainerQuery> queries = s.containers;
            queries.push_back(std::move(q));
            parseContainerBody(s, std::move(queries), s.mediaConds, s.inLayer, s.layer,
                               parents, selText);
            return;
        }
        if (name == "layer" && m_sheet && !s.dead) {
            parseLayerAtRule(s, parents, selText);
            return;
        }
        if (name == "starting-style") {
            // A rule list at the top level, declarations for the enclosing
            // selector when nested in a style rule; either way its rules sit
            // where the block does, marked so only a starting-style resolve
            // matches them.
            std::string prelude;
            if (!collectPrelude(prelude)) return;
            Scope inner = s;
            inner.startingStyle = true;
            parseBody(inner, parents, selText);
            return;
        }
        if (name == "position-try" && m_sheet && !s.dead) {
            PositionTryRule rule;
            if (!collectPrelude(rule.name)) return;
            rule.declarations = parseBlockDeclarations();
            rule.mediaConditions = s.mediaConds;
            if (rule.name.rfind("--", 0) == 0) m_sheet->positionTries.push_back(std::move(rule));
            return;
        }
        if (name == "scope" && m_sheet && !s.dead) {
            std::string prelude;
            if (!collectPrelude(prelude)) return;
            Scope inner = s;
            inner.limits = parseScopeLimits(prelude, parents == &scopeSelf() ? nullptr : parents, s.limits);
            if (!inner.limits) { skipBlockBody(); return; }
            parseBody(inner, &scopeSelf(), scopeSelf()[0]);
            return;
        }
        if ((name == "property" || name == "function") && m_sheet && !s.dead) {
            std::string prelude;
            if (!collectPrelude(prelude)) return;
            Descriptors descriptors;
            for (Declaration& d : parseBlockDeclarations()) descriptors.emplace_back(std::move(d.property), std::move(d.value));
            if (PropertyRule p; name == "property" && parsePropertyRule(prelude, descriptors, p)) {
                p.mediaConditions = s.mediaConds;
                m_sheet->properties.push_back(std::move(p));
            }
            if (FunctionRule f; name == "function" && parseFunctionRule(prelude, descriptors, f)) {
                f.mediaConditions = s.mediaConds;
                m_sheet->functions.push_back(std::move(f));
            }
            return;
        }
        if (name == "font-palette-values" && m_sheet && !s.dead) {
            std::string prelude;
            if (!collectPrelude(prelude)) return;
            std::vector<std::pair<std::string, std::string>> descriptors;
            for (Declaration& d : parseBlockDeclarations()) descriptors.emplace_back(std::move(d.property), std::move(d.value));
            if (FontPaletteRule rule; parseFontPaletteRule(prelude, descriptors, rule)) {
                rule.mediaConditions = s.mediaConds;
                m_sheet->fontPalettes.push_back(std::move(rule));
            }
            return;
        }
        if (name == "font-feature-values" && m_sheet && !s.dead) {
            std::string prelude, body;
            if (!collectPrelude(prelude)) return;
            for (int depth = 1; !atEnd();) {
                const Token& t = advance();
                if (t.type == TokenType::LeftBrace) ++depth;
                else if (t.type == TokenType::RightBrace && --depth == 0) break;
                body += tokenToString(t);
            }
            if (FontFeatureValuesRule rule; parseFontFeatureValuesRule(prelude, body, rule)) {
                rule.mediaConditions = s.mediaConds;
                m_sheet->fontFeatureValues.push_back(std::move(rule));
            }
            return;
        }
        // @layer / @container inside a false @supports, @charset, unknown
        // at-rules: skipped.
        consumeAtRule();
    }

    // `@layer a, b;` (order declaration) or `@layer [name] { ... }` at the
    // cursor. Nested layers qualify their names by the parent's (`a.b`);
    // each anonymous block is its own layer, named by newAnonymousLayerName().
    void parseLayerAtRule(Scope& s, const std::vector<std::string>* parents,
                          const std::string& selText) {
        auto qualify = [&](const std::string& n) {
            if (!s.inLayer) return n;
            return s.layer + "." + n;
        };
        std::string prelude;
        if (!collectPrelude(prelude)) {
            // Statement form: record the declared order. (A name is required
            // here; an empty one is invalid and declares nothing.)
            for (auto& n : nesting::splitSelectorList(prelude))
                if (!n.empty()) m_sheet->layerOrder.push_back(qualify(n));
            return;
        }
        if (prelude.find(',') != std::string::npos) { skipBlockBody(); return; }
        if (prelude.empty()) prelude = newAnonymousLayerName();
        if (!s.containers.empty()) {
            // @layer inside @container: the container block carries the layer.
            parseContainerBody(s, s.containers, s.mediaConds, /*inLayer=*/true,
                               qualify(prelude), parents, selText);
            return;
        }
        LayerBlock lb;
        lb.name = qualify(prelude);
        Scope inner{&lb.rules, &lb.mediaBlocks, s.mediaConds};
        inner.inLayer = true;
        inner.layer = lb.name;
        inner.startingStyle = s.startingStyle;
        inner.limits = s.limits;
        if (s.mediaConds.empty()) {
            parseBody(inner, parents, selText);
        } else {
            // Inside @media: the layer's rules keep the conditions.
            MediaBlock mb;
            mb.condition = s.mediaConds.back();
            mb.andConditions.assign(s.mediaConds.begin(), s.mediaConds.end() - 1);
            inner.rules = &mb.rules;
            parseBody(inner, parents, selText);
            lb.mediaBlocks.push_back(std::move(mb));
        }
        m_sheet->layerBlocks.push_back(std::move(lb));
    }

    // A qualified rule at the cursor. Top-level (`parents` null) keeps the
    // prelude text as the selector; nested ones resolve `&` against parents.
    void parseQualifiedRule(Scope& s, const std::vector<std::string>* parents) {
        std::string prelude;
        while (!atEnd() && peek().type != TokenType::LeftBrace) {
            appendSelectorToken(prelude, advance());
        }
        prelude = trim(prelude);
        if (atEnd() || peek().type != TokenType::LeftBrace) {
            // Malformed trailing rule: kept, without declarations, as before.
            if (!prelude.empty() && !parents) {
                Rule r;
                r.selector = prelude;
                emit(s, std::move(r));
            }
            return;
        }
        advance(); // '{'
        // One bad selector makes the rule none (Selectors 4 §4.1). What stands
        // alone is left to the cascade, which finds nothing to match in it.
        if ((parents || prelude.find(',') != std::string::npos) &&
            !isSelectorList(prelude, m_sheet ? &m_sheet->namespaces : nullptr, parents != nullptr)) {
            skipBlockBody();
            return;
        }
        std::vector<std::string> selectors;
        std::string selText;
        if (parents == &scopeSelf()) {
            // Straight inside an @scope: as at the top level, but that a
            // relative selector starts from the scoping root.
            parents = nullptr;
            std::string anchored;
            for (const std::string& one : nesting::splitSelectorList(prelude)) {
                if (!anchored.empty()) anchored += ", ";
                if (one[0] == '>' || one[0] == '+' || one[0] == '~') anchored += ":scope ";
                anchored += one;
            }
            prelude = std::move(anchored);
        }
        if (parents) {
            selectors = nesting::resolve(prelude, *parents);
            for (size_t i = 0; i < selectors.size(); i++) {
                if (i) selText += ", ";
                selText += selectors[i];
            }
        } else if (prelude.find('&') != std::string::npos) {
            // A top-level `&` is the scoping root (css-nesting-1 §2).
            selectors = nesting::resolveTopLevel(prelude);
            for (size_t i = 0; i < selectors.size(); i++) {
                if (i) selText += ", ";
                selText += selectors[i];
            }
        } else {
            selectors = nesting::splitSelectorList(prelude);
            selText = prelude;
        }
        if (selectors.empty()) { skipBlockBody(); return; }
        parseBody(s, &selectors, selText, /*emitEmptySelf=*/true);
    }

    static void splitContainerPrelude(const std::string& prelude, ContainerQuery& block) {
        // "sidebar (min-width: 400px)" or "(min-width: 400px)". The name is a
        // leading ident, so neither a function (`style(...)`) nor the `not`
        // keyword opening the condition counts as one.
        std::string p = trim(prelude);
        size_t end = 0;
        while (end < p.size() && p[end] != '(' &&
               !std::isspace(static_cast<unsigned char>(p[end])))
            ++end;
        std::string word = p.substr(0, end);
        std::string lower = word;
        std::transform(lower.begin(), lower.end(), lower.begin(),
                       [](unsigned char c) { return (char)std::tolower(c); });
        const bool isName = !word.empty() && end < p.size() && p[end] != '(' &&
                            lower != "not" && lower != "and" && lower != "or";
        if (isName) {
            block.name = word;
            block.condition = trim(p.substr(end));
        } else {
            block.condition = p;
        }
    }

    ImportRule parseImportRule() {
        ImportRule rule;
        advance(); // skip @import
        skipWhitespace();

        // Extract URL: either a bare string token or url("...")
        if (peek().type == TokenType::String || peek().type == TokenType::Url) {
            rule.url = peek().value;
            advance();
        } else if (peek().type == TokenType::Function && peek().value == "url") {
            advance(); // skip url(
            skipWhitespace();
            if (peek().type == TokenType::String) {
                rule.url = peek().value;
                advance();
            } else {
                // Unquoted URL: collect tokens until ')'
                std::string url;
                while (!atEnd() && peek().type != TokenType::RightParen) {
                    url += peek().value;
                    advance();
                }
                rule.url = trim(url);
            }
            skipWhitespace();
            if (!atEnd() && peek().type == TokenType::RightParen) advance();
        } else {
            // Malformed @import — skip to semicolon
            while (!atEnd() && peek().type != TokenType::Semicolon) advance();
            if (!atEnd()) advance();
            return rule;
        }

        skipWhitespace();

        // Parse optional layer and/or media qualifiers before ';'
        // Possible forms: layer, layer(name), supports(...), media condition
        if (!atEnd() && peek().type != TokenType::Semicolon) {
            if (peek().type == TokenType::Ident && peek().value == "layer") {
                advance(); // skip "layer"
                rule.layered = true;
                skipWhitespace();
                if (!atEnd() && peek().type == TokenType::Function && peek().value == "layer") {
                    // Shouldn't happen after ident, but handle gracefully
                    advance();
                } else if (!atEnd() && peek().type == TokenType::LeftParen) {
                    // layer(name) — but tokenizer would emit Function token for "layer("
                    // This branch handles if layer and ( are separate tokens
                    advance(); // skip (
                    skipWhitespace();
                    std::string layerName;
                    while (!atEnd() && peek().type != TokenType::RightParen) {
                        layerName += peek().value;
                        advance();
                    }
                    if (!atEnd()) advance(); // skip )
                    rule.layer = trim(layerName);
                } else {
                    rule.layer = newAnonymousLayerName();  // anonymous layer import
                }
                skipWhitespace();
            } else if (peek().type == TokenType::Function && peek().value == "layer") {
                advance(); // skip layer(
                rule.layered = true;
                skipWhitespace();
                std::string layerName;
                while (!atEnd() && peek().type != TokenType::RightParen) {
                    layerName += peek().value;
                    advance();
                }
                if (!atEnd()) advance(); // skip )
                rule.layer = trim(layerName);
                skipWhitespace();
            }
        }

        // Remaining tokens before ';' are the media condition
        if (!atEnd() && peek().type != TokenType::Semicolon) {
            std::string media;
            while (!atEnd() && peek().type != TokenType::Semicolon) {
                media += tokenToString(advance());
            }
            rule.mediaCondition = trim(media);
        }

        // Consume the semicolon
        if (!atEnd() && peek().type == TokenType::Semicolon) advance();

        return rule;
    }

    // The declarations of a block whose '{' was consumed, its '}' consumed too.
    std::vector<Declaration> parseBlockDeclarations() {
        std::vector<Token> declTokens;
        int depth = 1;
        while (!atEnd()) {
            if (peek().type == TokenType::LeftBrace) ++depth;
            else if (peek().type == TokenType::RightBrace && --depth == 0) { advance(); break; }
            declTokens.push_back(advance());
        }
        declTokens.push_back(Token{TokenType::EndOfFile, "", 0.0, ""});
        return Parser(declTokens).parseDeclarationList();
    }

    // Parse @font-face { font-family: ...; src: url(...); ... }
    FontFaceRule parseFontFaceRule() {
        FontFaceRule rule;
        advance(); // skip @font-face
        skipWhitespace();

        if (atEnd() || peek().type != TokenType::LeftBrace) {
            consumeAtRule();
            return rule;
        }
        advance(); // skip '{'

        for (auto& d : parseBlockDeclarations()) {
            if (d.property == "font-family") {
                // Strip quotes
                rule.family = d.value;
                if (!rule.family.empty() &&
                    (rule.family.front() == '"' || rule.family.front() == '\''))
                    rule.family = rule.family.substr(1, rule.family.size() - 2);
            } else if (d.property == "src") {
                rule.sources = fontFaceSources(d.value);
                rule.src = rule.sources.empty() ? std::string() : rule.sources.front();
            } else {
                readFontFaceDescriptor(d.property, d.value, rule);
            }
        }
        return rule;
    }

    // Parse @keyframes name { from/to/% { declarations } ... }
    KeyframeBlock parseKeyframesRule() {
        KeyframeBlock block;
        advance(); // skip @keyframes / @-webkit-keyframes
        skipWhitespace();

        // Parse animation name (ident or string)
        if (!atEnd()) {
            if (peek().type == TokenType::String) {
                block.name = peek().value;
                advance();
            } else if (peek().type == TokenType::Ident) {
                block.name = peek().value;
                advance();
            }
        }
        skipWhitespace();

        // Expect opening brace
        if (atEnd() || peek().type != TokenType::LeftBrace) {
            consumeAtRule();
            return block;
        }
        advance(); // skip '{'
        skipWhitespace();

        // Parse keyframe stops
        while (!atEnd() && peek().type != TokenType::RightBrace) {
            skipWhitespace();
            if (atEnd() || peek().type == TokenType::RightBrace) break;

            // Parse offset(s): "from", "to", or "50%", or comma-separated list
            // (or "entry 50%", a part of a view timeline's range)
            std::vector<std::pair<float, std::string>> offsets;
            std::string range;
            while (!atEnd() && peek().type != TokenType::LeftBrace) {
                skipWhitespace();
                if (peek().type == TokenType::Ident) {
                    if (peek().value == "from") offsets.push_back({0.0f, {}});
                    else if (peek().value == "to") offsets.push_back({1.0f, {}});
                    else range = peek().value;
                    advance();
                } else if (peek().type == TokenType::Percentage || peek().type == TokenType::Number) {
                    // ("0" is taken without its %)
                    offsets.push_back({static_cast<float>(peek().numeric / 100.0), std::exchange(range, {})});
                    advance();
                } else if (peek().type == TokenType::Comma) {
                    range.clear();
                    advance();
                } else {
                    advance(); // skip unexpected
                }
                skipWhitespace();
            }

            // Parse declarations block
            if (!atEnd() && peek().type == TokenType::LeftBrace) {
                advance(); // skip '{'
                const auto decls = parseBlockDeclarations();

                // Create a stop for each offset
                for (const auto& [offset, name] : offsets) block.stops.push_back({offset, decls, name});
            }
            skipWhitespace();
        }

        if (!atEnd() && peek().type == TokenType::RightBrace) advance();

        // Sort stops by offset
        std::sort(block.stops.begin(), block.stops.end(),
            [](const KeyframeStop& a, const KeyframeStop& b) {
                return a.offset < b.offset;
            });

        return block;
    }

    void consumeAtRule() {
        advance(); // skip @keyword
        int braceDepth = 0;
        while (!atEnd()) {
            auto type = peek().type;
            if (type == TokenType::Semicolon && braceDepth == 0) {
                advance();
                return;
            }
            if (type == TokenType::LeftBrace) {
                braceDepth++;
            } else if (type == TokenType::RightBrace) {
                braceDepth--;
                if (braceDepth <= 0) {
                    advance();
                    return;
                }
            }
            advance();
        }
    }

    Declaration parseDeclaration() {
        Declaration decl;
        skipWhitespace();

        // Property name (must be an ident)
        if (peek().type != TokenType::Ident) {
            // Skip to next semicolon or brace
            skipToRecovery();
            return decl;
        }
        decl.line = peek().line;
        decl.property = advance().value;

        skipWhitespace();

        // Expect ':'
        if (peek().type != TokenType::Colon) {
            skipToRecovery();
            return Declaration{};
        }
        advance(); // skip ':'

        skipWhitespace();

        // Up to a ';', '}' or the end. Those in braces and the ';'s of an if() are the value's own.
        std::string value;
        int inIf = 0, braces = 0;
        while (!atEnd() && (braces > 0 || peek().type != TokenType::RightBrace)) {
            const TokenType type = peek().type;
            if (type == TokenType::Semicolon && inIf == 0 && braces == 0) break;
            if (type == TokenType::LeftBrace) ++braces;
            else if (type == TokenType::RightBrace) --braces;
            else if (type == TokenType::Function || type == TokenType::LeftParen) inIf += inIf > 0 || peek().value == "if";
            else if (type == TokenType::RightParen && inIf > 0) --inIf;
            value += tokenToString(advance());
        }

        // Consume the semicolon if present
        if (!atEnd() && peek().type == TokenType::Semicolon) advance();

        value = trim(value);

        // Check for !important
        decl.important = checkAndStripImportant(value);
        decl.value = value;
        // A custom property keeps its text; the rest is folded once, here.
        if (!decl.property.starts_with("--")) foldMath(decl.value);
        decl.problem = checkDeclaration(decl.property, decl.value);
        if (decl.problem == DeclarationProblem::None && isTextProperty(decl.property) && !hasValueFunctions(decl.value))
            if (auto canonical = textValue(decl.property, decl.value)) decl.value = std::move(*canonical);

        return decl;
    }

    void skipToRecovery() {
        // Enhanced error recovery: skip to next semicolon or closing brace,
        // respecting nested blocks so we don't consume too much.
        int braceDepth = 0;
        while (!atEnd()) {
            auto type = peek().type;
            if (type == TokenType::LeftBrace) {
                braceDepth++;
                advance();
                continue;
            }
            if (type == TokenType::RightBrace) {
                if (braceDepth > 0) {
                    braceDepth--;
                    advance();
                    continue;
                }
                // Don't consume the closing brace of our containing block
                return;
            }
            if (type == TokenType::Semicolon && braceDepth == 0) {
                advance(); // consume the semicolon
                return;
            }
            advance();
        }
    }

    static bool checkAndStripImportant(std::string& value) {
        // Look for "!important" at the end
        const std::string marker = "!important";
        // Find last non-whitespace
        size_t end = value.find_last_not_of(" \t\n\r\f");
        if (end == std::string::npos) return false;

        size_t len = end + 1;
        if (len >= marker.size()) {
            std::string tail = value.substr(len - marker.size(), marker.size());
            // Case-insensitive compare
            for (auto& ch : tail) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            if (tail == marker) {
                value = trim(value.substr(0, len - marker.size()));
                return true;
            }
        }

        // Also handle "! important" (with space after !)
        // Find last occurrence of '!'
        auto excl = value.rfind('!');
        if (excl != std::string::npos) {
            std::string after = value.substr(excl + 1);
            // trim and lowercase
            after = trim(after);
            for (auto& ch : after) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            if (after == "important") {
                value = trim(value.substr(0, excl));
                return true;
            }
        }
        return false;
    }

    static std::string tokenToString(const Token& tok) {
        switch (tok.type) {
            case TokenType::Whitespace: return " ";
            case TokenType::Colon: return ":";
            case TokenType::Semicolon: return ";";
            case TokenType::Comma: return ",";
            case TokenType::LeftBrace: return "{";
            case TokenType::RightBrace: return "}";
            case TokenType::LeftBracket: return "[";
            case TokenType::RightBracket: return "]";
            case TokenType::LeftParen: return "(";
            case TokenType::RightParen: return ")";
            case TokenType::Hash: return "#" + tok.value;
            case TokenType::AtKeyword: return "@" + tok.value;
            case TokenType::Delim: return tok.value;
            case TokenType::String: return "\"" + tok.value + "\"";
            case TokenType::Function: return tok.value + "(";
            case TokenType::Url: {
                // Unquoted when it can be read back as one url token.
                bool plain = !tok.value.empty();
                for (char c : tok.value)
                    if (c == '(' || c == ')' || c == '"' || c == '\'' || c == '\\' || c == ' ' || c == '\t' ||
                        c == '\n' || c == '\r' || c == '\f')
                        plain = false;
                if (plain) return "url(" + tok.value + ")";
                std::string s = "url(\"";
                for (char c : tok.value) {
                    if (c == '"' || c == '\\') s += '\\';
                    if (c == '\n') { s += "\\a "; continue; }
                    s += c;
                }
                return s + "\")";
            }
            case TokenType::Dimension: return tok.value + tok.unit;
            case TokenType::Percentage: return tok.value + "%";
            case TokenType::Number: return tok.value;
            case TokenType::CDO: return "<!--";
            case TokenType::CDC: return "-->";
            default: return tok.value;
        }
    }

    static std::string trim(const std::string& s) {
        size_t start = s.find_first_not_of(" \t\n\r\f");
        if (start == std::string::npos) return "";
        size_t end = s.find_last_not_of(" \t\n\r\f");
        return s.substr(start, end - start + 1);
    }
};

} // anonymous namespace

std::string newAnonymousLayerName() {
    static std::atomic<uint64_t> next{0};
    std::string name(1, '\0');
    name += "anon";
    name += std::to_string(next.fetch_add(1, std::memory_order_relaxed));
    return name;
}

Stylesheet parse(const std::string& css) {
    auto tokens = tokenize(css);
    Parser parser(tokens);
    return parser.parseStylesheet();
}

std::vector<Declaration> parseInlineStyle(const std::string& style) {
    auto tokens = tokenize(style);
    Parser parser(tokens);
    return parser.parseDeclarationList();
}

} // namespace htmlayout::css
