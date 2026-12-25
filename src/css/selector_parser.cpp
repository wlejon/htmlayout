#include "css/selector_parser.h"
#include "css/serialize.h"

#include <algorithm>
#include <cctype>
#include <climits>
#include <cstdint>
#include <iterator>
#include <utility>

namespace htmlayout::css {

namespace {

bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }
bool isGap(char c) { return isSpace(c) || c == kSelectorComment; }
bool isDigit(char c) { return c >= '0' && c <= '9'; }

std::string toLower(std::string_view s) {
    std::string r(s);
    for (auto& c : r)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return r;
}

std::string trim(std::string_view s) {
    while (!s.empty() && isGap(s.front())) s.remove_prefix(1);
    // (A space an escape ends with is a part of it.)
    while (!s.empty() && isGap(s.back()) && !(s.size() >= 2 && s[s.size() - 2] == '\\')) s.remove_suffix(1);
    return std::string(s);
}

std::string withoutComments(std::string s) {
    std::erase(s, kSelectorComment);
    return s;
}

void appendUtf8(std::string& out, uint32_t cp) {
    if (cp == 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) cp = 0xFFFD;
    if (cp <= 0x7F) {
        out += static_cast<char>(cp);
    } else if (cp <= 0x7FF) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp <= 0xFFFF) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

template <size_t N>
bool oneOf(std::string_view s, const std::string_view (&names)[N]) {
    return std::find(std::begin(names), std::end(names), s) != std::end(names);
}

// The pseudo-classes written without an argument.
constexpr std::string_view kPseudoClasses[] = {
    "active", "any-link", "autofill", "buffering", "checked", "default", "defined", "disabled", "empty", "enabled",
    "first-child", "first-of-type", "focus", "focus-visible", "focus-within", "fullscreen", "has-slotted", "heading",
    "host", "hover", "in-range", "indeterminate", "interest-source", "interest-target", "invalid", "last-child",
    "last-of-type", "link", "modal", "muted", "only-child", "only-of-type", "open", "optional", "out-of-range",
    "paused", "picture-in-picture", "placeholder-shown", "playing", "popover-open", "read-only", "read-write",
    "required", "root", "scope", "seeking", "stalled", "target", "target-current", "target-before", "target-after",
    "user-invalid", "user-valid", "valid", "visited", "volume-locked", "active-view-transition",
    "-webkit-autofill", "-webkit-any-link", "-webkit-full-screen", "-webkit-drag",
    // Of the parts of a scroll bar.
    "horizontal", "vertical", "increment", "decrement", "start", "end", "double-button", "single-button", "no-button",
    "corner-present", "window-inactive",
};

constexpr std::string_view kPseudoElements[] = {
    "before", "after", "first-line", "first-letter", "marker", "backdrop", "placeholder", "selection",
    "file-selector-button", "cue", "cue-region", "details-content", "scroll-marker", "scroll-marker-group", "column",
    "target-text", "spelling-error", "grammar-error", "search-text", "checkmark", "picker-icon", "interest-button",
    "view-transition", "footnote-call", "footnote-marker",
};

constexpr std::string_view kUserActions[] = {"hover", "active", "focus", "focus-visible", "focus-within"};
constexpr std::string_view kLogical[] = {"is", "where", "not"};
constexpr std::string_view kStructural[] = {
    "root", "empty", "first-child", "last-child", "only-child", "first-of-type", "last-of-type", "only-of-type",
    "nth-child", "nth-last-child", "nth-of-type", "nth-last-of-type", "has", "host", "host-context", "scope", "heading",
};

// Whether `:name` may follow `::element` in a compound.
bool mayFollow(std::string_view element, std::string_view name) {
    if (element == "slotted") return false;
    if (element == "part") return !oneOf(name, kStructural);
    if (element.starts_with("view-transition") || element.starts_with("-webkit-scrollbar")) return true;
    if (element == "selection" && name == "window-inactive") return true;
    if (element.starts_with("scroll-marker") && name.starts_with("target-")) return true;
    if (element.starts_with("scroll-button") && (name == "disabled" || name == "enabled")) return true;
    if (element == "picker:select" && name == "popover-open") return true;
    return oneOf(name, kUserActions) || oneOf(name, kLogical);
}

// Whether `::next` may follow `::element`.
bool elementMayFollow(std::string_view element, std::string_view next) {
    if (next == "part" || next == "slotted") return element == "slotted" ? false : element == "details-content";
    if (element == "part" || element == "slotted" || element == "details-content") return true;
    if (element == "column") return next == "scroll-marker";
    if (element == "picker:select") return next == "before" || next == "after";
    return (element == "before" || element == "after") && next == "marker";
}

// Functional pseudo-classes parse their arguments with a nested parser. Past
// this depth an argument parses as empty, so a hostile `:not(:not(:not(…`
// neither runs the stack out nor scans its tail once per level; every later
// recursion over the parsed structure is bounded with it.
constexpr int kMaxSelectorNesting = 32;
thread_local int t_nesting = 0;

class SelectorParser {
public:
    SelectorParser(const std::string& text, const SelectorContext& context)
        : m_text(text), m_context(context) { ++t_nesting; }
    ~SelectorParser() { --t_nesting; }
    SelectorParser(const SelectorParser&) = delete;
    SelectorParser& operator=(const SelectorParser&) = delete;

    std::string takeText() { return std::move(m_out); }

    SelectorChain parseChain() {
        SelectorChain chain;
        if (t_nesting > kMaxSelectorNesting) return chain;
        skipGaps();
        if (atEnd()) return chain;
        CompoundSelector compound = parseCompound();
        if (m_invalid || compound.simples.empty()) return {};
        chain.entries.push_back({std::move(compound), Combinator::None});

        while (!atEnd()) {
            skipGaps();
            if (atEnd()) break;
            Combinator comb = Combinator::Descendant;
            const char c = peek();
            if (c == '>') comb = Combinator::Child;
            else if (c == '+') comb = Combinator::AdjacentSibling;
            else if (c == '~') comb = Combinator::GeneralSibling;
            if (comb != Combinator::Descendant) {
                ++m_pos;
                skipGaps();
                if (atEnd()) return {};
                write(std::string{' ', c, ' '});
            } else {
                write(" ");
            }
            // What a pseudo-element is of has nothing below or beside it.
            if (m_context.compoundOnly || m_context.afterPart || endsInPseudoElement(chain.entries.back().compound)) return {};
            CompoundSelector next = parseCompound();
            if (m_invalid || next.simples.empty()) return {};
            chain.entries.push_back({std::move(next), comb});
        }

        // entries[0] is the subject, the rightmost compound; each other's
        // combinator is the one between it and the entry before it.
        std::vector<Combinator> combinators;
        for (const auto& e : chain.entries) combinators.push_back(e.combinator);
        std::reverse(chain.entries.begin(), chain.entries.end());
        const size_t n = chain.entries.size();
        chain.entries[0].combinator = Combinator::None;
        for (size_t i = 1; i < n; ++i) chain.entries[i].combinator = combinators[n - i];
        return chain;
    }

private:
    const std::string& m_text;
    const SelectorContext& m_context;
    size_t m_pos = 0;
    bool m_invalid = false;
    std::string m_out;

    void write(std::string_view s) { if (m_context.text) m_out += s; }

    bool atEnd() const { return m_pos >= m_text.size(); }
    char peek(size_t off = 0) const { return m_pos + off < m_text.size() ? m_text[m_pos + off] : '\0'; }
    void skipGaps() { while (!atEnd() && isGap(m_text[m_pos])) ++m_pos; }
    void skipComments() { while (!atEnd() && m_text[m_pos] == kSelectorComment) ++m_pos; }

    static bool isNameStart(char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || static_cast<unsigned char>(c) >= 0x80;
    }
    static bool isNameChar(char c) { return isNameStart(c) || isDigit(c) || c == '-'; }

    static bool endsInPseudoElement(const CompoundSelector& c) {
        return std::any_of(c.simples.begin(), c.simples.end(),
                           [](const SimpleSelector& s) { return s.type == SimpleSelectorType::PseudoElement; });
    }

    bool validEscape(size_t off) const {
        if (peek(off) != '\\' || m_pos + off + 1 >= m_text.size()) return false;
        const char n = peek(off + 1);
        return n != '\n' && n != '\r' && n != '\f';
    }
    bool startsIdent(size_t off = 0) const {
        const char c = peek(off);
        if (m_pos + off >= m_text.size()) return false;
        if (isNameStart(c)) return true;
        if (c == '\\') return validEscape(off);
        return c == '-' && m_pos + off + 1 < m_text.size() &&
               (isNameStart(peek(off + 1)) || peek(off + 1) == '-' || validEscape(off + 1));
    }

    void readEscape(std::string& out) {
        if (!validEscape(0)) { m_invalid = true; ++m_pos; return; }
        ++m_pos;
        if (!std::isxdigit(static_cast<unsigned char>(peek()))) { out += m_text[m_pos++]; return; }
        uint32_t cp = 0;
        for (int i = 0; i < 6 && !atEnd() && std::isxdigit(static_cast<unsigned char>(peek())); ++i) {
            const char h = m_text[m_pos++];
            cp = (cp << 4) | static_cast<uint32_t>(h <= '9' ? h - '0' : (h | 0x20) - 'a' + 10);
        }
        if (peek() == '\r' && peek(1) == '\n') m_pos += 2;
        else if (!atEnd() && isSpace(peek())) ++m_pos;
        appendUtf8(out, cp);
    }

    std::string readIdent() {
        std::string name;
        while (!atEnd() && !m_invalid) {
            if (peek() == '\\') readEscape(name);
            else if (isNameChar(peek())) name += m_text[m_pos++];
            else break;
        }
        return name;
    }

    // A string, the cursor at its quote.
    std::string readString() {
        std::string value;
        const char quote = m_text[m_pos++];
        while (!atEnd() && peek() != quote && !m_invalid) {
            if (peek() == '\\') {
                if (const char n = peek(1); n == '\n' || n == '\f') m_pos += 2;  // a line going on
                else if (n == '\r') m_pos += peek(2) == '\n' ? 3 : 2;
                else readEscape(value);
            } else {
                value += m_text[m_pos++];
            }
        }
        if (atEnd()) m_invalid = true;
        ++m_pos;
        return withoutComments(std::move(value));
    }

    // The text up to the ')' closing the '(' before the cursor, both passed.
    bool readArgument(std::string& out) {
        const size_t start = m_pos;
        int depth = 1;
        char quote = 0;
        for (; !atEnd(); ++m_pos) {
            const char c = peek();
            if (c == '\\') { ++m_pos; continue; }
            if (quote) { if (c == quote) quote = 0; continue; }
            if (c == '"' || c == '\'') quote = c;
            else if (c == '(') ++depth;
            else if (c == ')' && --depth == 0) {
                out = m_text.substr(start, m_pos - start);
                ++m_pos;
                return true;
            }
        }
        m_invalid = true;
        return false;
    }

    // One ident and nothing else, between the gaps round it.
    bool onlyIdent(const std::string& arg, std::string& name) {
        SelectorParser sub(arg, m_context);
        sub.skipGaps();
        if (!sub.startsIdent()) return false;
        name = sub.readIdent();
        sub.skipGaps();
        return !sub.m_invalid && sub.atEnd();
    }

    CompoundSelector parseCompound() {
        CompoundSelector compound;
        const SelectorNamespaces* ns = m_context.namespaces;
        const size_t textStart = m_out.size();
        bool typed = false, bareUniversal = false, host = false;
        std::string element;  // the pseudo-element the rest is about
        while (!m_invalid) {
            skipComments();
            if (atEnd()) break;
            const char c = peek();
            if (c == '*' || c == '|' || startsIdent()) {
                if (!compound.simples.empty() || m_context.afterPart) { m_invalid = true; break; }
                compound.simples.push_back(parseType(bareUniversal));
                typed = true;
            } else if (c == '.' || c == '#') {
                ++m_pos;
                if (!startsIdent() || !element.empty() || m_context.afterPart) { m_invalid = true; break; }
                SimpleSelector s;
                s.type = c == '.' ? SimpleSelectorType::Class : SimpleSelectorType::Id;
                s.value = readIdent();
                write(std::string_view(&c, 1));
                if (m_context.text) write(serializeIdent(s.value));
                compound.simples.push_back(std::move(s));
            } else if (c == '[') {
                if (!element.empty() || m_context.afterPart) { m_invalid = true; break; }
                compound.simples.push_back(parseAttribute());
            } else if (c == '&') {
                // The scoping root, where nesting has put no parent for it.
                ++m_pos;
                if (!element.empty()) { m_invalid = true; break; }
                SimpleSelector s;
                s.type = SimpleSelectorType::PseudoClass;
                s.value = "scope";
                write("&");
                compound.simples.push_back(std::move(s));
                typed = true;
            } else if (c == ':') {
                SimpleSelector s = parsePseudo(element);
                if (m_invalid) break;
                if (s.type == SimpleSelectorType::PseudoElement) {
                    if (m_context.noPseudoElements || m_context.afterPart) { m_invalid = true; break; }
                    if (!element.empty() && !elementMayFollow(element, s.value)) { m_invalid = true; break; }
                    element = s.value;
                } else {
                    if (!element.empty() && !mayFollow(element, s.value)) { m_invalid = true; break; }
                    if (m_context.afterPart && !mayFollow("part", s.value)) { m_invalid = true; break; }
                    // What follows a pseudo-element is asked of its originating
                    // element: a <select> whose picker is shown is :open.
                    if (element == "picker:select" && s.value == "popover-open") s.value = "open";
                    host = host || s.value == "host" || s.value == "host-context";
                }
                compound.simples.push_back(std::move(s));
            } else {
                break;
            }
        }
        if (m_invalid) return compound;
        if (bareUniversal && compound.simples.size() > 1 && m_context.text) m_out.erase(textStart, 1);
        // A compound naming no type is of the default namespace (Selectors 4
        // §4.2) unless it is about the shadow host.
        if (!typed && !host && ns && ns->hasDefault && !m_context.noDefaultNamespace && !m_context.afterPart &&
            !compound.simples.empty()) {
            SimpleSelector s;
            s.type = SimpleSelectorType::Universal;
            s.value = "*";
            s.nsTest = NamespaceTest::Uri;
            s.nsUri = ns->defaultUri;
            compound.simples.insert(compound.simples.begin(), std::move(s));
        }
        return compound;
    }

    // Take `prefix` for what it is declared to be.
    bool findNamespace(const std::string& prefix, SimpleSelector& s) {
        if (m_context.namespaces)
            for (const auto& [name, uri] : m_context.namespaces->prefixes)
                if (name == prefix) {
                    s.nsTest = NamespaceTest::Uri;
                    s.nsUri = uri;
                    return true;
                }
        m_invalid = true;
        return false;
    }

    // `e`, `*`, `|e`, `*|e`, `prefix|e`. `bare`: a universal selector its
    // compound does without.
    SimpleSelector parseType(bool& bare) {
        SimpleSelector s;
        const SelectorNamespaces* ns = m_context.namespaces;
        const bool hasDefault = ns && ns->hasDefault;
        const auto nameAt = [&](size_t off) { return peek(off) == '*' || startsIdent(off); };
        std::string shown;  // the prefix as written back
        bool named = false;
        std::string name;
        if (peek() == '|') {
            if (!nameAt(1)) { m_invalid = true; return s; }
            ++m_pos;
            s.nsTest = NamespaceTest::None;
            shown = "|";
        } else if (peek() == '*' && peek(1) == '|' && nameAt(2)) {
            m_pos += 2;
            if (hasDefault) shown = "*|";
        } else if (peek() != '*') {
            name = readIdent();
            if (peek() == '|' && nameAt(1)) {
                ++m_pos;
                if (!findNamespace(name, s)) return s;
                if (!hasDefault || s.nsUri != ns->defaultUri) shown = serializeIdent(name) + "|";
            } else {
                named = true;
                if (hasDefault) { s.nsTest = NamespaceTest::Uri; s.nsUri = ns->defaultUri; }
            }
        } else if (hasDefault) {
            s.nsTest = NamespaceTest::Uri;
            s.nsUri = ns->defaultUri;
        }
        write(shown);
        if (!named && peek() == '*') {
            ++m_pos;
            s.type = SimpleSelectorType::Universal;
            s.value = "*";
            write("*");
            bare = shown.empty();
            return s;
        }
        if (!named) name = readIdent();
        s.type = SimpleSelectorType::Tag;
        if (m_context.text) write(serializeIdent(name));
        s.value = toLower(name);
        return s;
    }

    SimpleSelector parseAttribute() {
        SimpleSelector s;
        s.type = SimpleSelectorType::Attribute;
        ++m_pos;  // '['
        skipGaps();
        write("[");
        if (peek() == '*' && peek(1) == '|' && startsIdent(2)) {
            m_pos += 2;
            write("*|");
        } else {
            s.nsTest = NamespaceTest::None;
            if (peek() == '|' && startsIdent(1)) ++m_pos;
        }
        if (!startsIdent()) { m_invalid = true; return s; }
        s.attrName = readIdent();
        if (peek() == '|' && startsIdent(1)) {
            if (s.nsTest == NamespaceTest::Any || !findNamespace(s.attrName, s)) { m_invalid = true; return s; }
            ++m_pos;
            if (m_context.text) write(serializeIdent(s.attrName) + "|");
            s.attrName = readIdent();
        }
        if (m_context.text) write(serializeIdent(s.attrName));
        skipGaps();
        if (peek() == ']') { ++m_pos; write("]"); return s; }

        const char c = peek();
        switch (c) {
            case '=': s.attrOp = AttrMatchOp::Equals; break;
            case '~': s.attrOp = AttrMatchOp::Includes; break;
            case '|': s.attrOp = AttrMatchOp::DashMatch; break;
            case '^': s.attrOp = AttrMatchOp::Prefix; break;
            case '$': s.attrOp = AttrMatchOp::Suffix; break;
            case '*': s.attrOp = AttrMatchOp::Substring; break;
            default: m_invalid = true; return s;
        }
        ++m_pos;
        if (c != '=') {
            if (peek() != '=') { m_invalid = true; return s; }
            ++m_pos;
            write(std::string_view(&c, 1));
        }
        skipGaps();
        if (peek() == '"' || peek() == '\'') s.attrValue = readString();
        else if (startsIdent()) s.attrValue = readIdent();
        else m_invalid = true;
        if (m_invalid) return s;
        if (m_context.text) write("=" + serializeString(s.attrValue));
        skipGaps();
        if (startsIdent()) {
            const std::string flag = toLower(readIdent());
            if (flag == "i") s.attrCaseInsensitive = true;
            else if (flag == "s") s.attrCaseSensitive = true;
            else m_invalid = true;
            write(" " + flag);
            skipGaps();
        }
        if (peek() != ']') m_invalid = true;
        ++m_pos;
        write("]");
        return s;
    }

    SelectorContext argumentContext() const {
        SelectorContext c = m_context;
        c.noPseudoElements = true;
        return c;
    }

    // A list of complex selectors into the lists of `s`. A forgiving one keeps
    // what it can read, and is written back as it stands.
    bool parseList(const std::string& arg, SimpleSelector& s, const SelectorContext& context, bool forgiving) {
        if (trim(arg).empty()) return forgiving;
        bool first = true;
        for (const std::string& raw : splitSelectorCommas(arg)) {
            const std::string part = trim(raw);
            ParsedSelector sub;
            if (!part.empty()) sub = parseComplexSelector(part, context);
            const bool bad = sub.chain.entries.empty();
            if (bad && !forgiving) return false;
            if (!first) write(", ");
            first = false;
            if (bad) { write(withoutComments(part)); continue; }
            write(sub.text);
            if (sub.chain.entries.size() == 1) s.selectorListArg.push_back(std::move(sub.chain.entries[0].compound));
            else s.chainListArg.push_back(std::move(sub.chain));
        }
        return true;
    }

    // One compound, for :host(), :host-context() and ::slotted().
    bool parseCompoundArgument(const std::string& arg, std::vector<SimpleSelector>& out) {
        SelectorContext context = argumentContext();
        context.compoundOnly = true;
        context.noDefaultNamespace = false;
        ParsedSelector sub = parseComplexSelector(trim(arg), context);
        if (sub.chain.entries.size() != 1) return false;
        write(sub.text);
        out = std::move(sub.chain.entries[0].compound.simples);
        return true;
    }

    SimpleSelector parsePseudo(const std::string& after) {
        ++m_pos;  // ':'
        if (peek() == ':') { ++m_pos; return parsePseudoElement(); }
        SimpleSelector s;
        s.type = SimpleSelectorType::PseudoClass;
        if (!startsIdent()) { m_invalid = true; return s; }
        s.value = toLower(readIdent());
        // The four pseudo-elements of CSS 2 may have one colon.
        if (s.value == "before" || s.value == "after" || s.value == "first-line" || s.value == "first-letter") {
            s.type = SimpleSelectorType::PseudoElement;
            write("::" + s.value);
            if (peek() == '(') m_invalid = true;
            return s;
        }
        if (m_context.text) write(":" + serializeIdent(s.value));
        if (peek() != '(') {
            if (!oneOf(s.value, kPseudoClasses)) m_invalid = true;
            if (s.value == "-webkit-any-link") s.value = "any-link";
            else if (s.value == "-webkit-full-screen") s.value = "fullscreen";
            return s;
        }
        ++m_pos;
        std::string arg;
        if (!readArgument(arg)) return s;
        write("(");
        const bool ok = parsePseudoArgument(s, arg, after);
        write(")");
        if (!ok) m_invalid = true;
        return s;
    }

    bool parsePseudoArgument(SimpleSelector& s, const std::string& arg, const std::string& after) {
        const bool tooDeep = t_nesting >= kMaxSelectorNesting;
        if (s.value == "is" || s.value == "where" || s.value == "not" || s.value == "-webkit-any") {
            if (tooDeep) return true;
            const bool forgiving = (s.value == "is" || s.value == "where") && !m_context.strict;
            if (s.value == "-webkit-any") s.value = "is";
            SelectorContext context = argumentContext();
            context.noDefaultNamespace = true;
            context.afterPart = m_context.afterPart || after == "part";
            return parseList(arg, s, context, forgiving);
        }
        if (s.value == "has") {
            if (tooDeep) return true;
            if (m_context.insideHas) return false;
            SelectorContext context = argumentContext();
            context.insideHas = true;
            context.compoundOnly = false;
            context.noDefaultNamespace = false;
            bool first = true;
            for (const std::string& raw : splitSelectorCommas(arg)) {
                std::string part = trim(raw);
                if (part.empty()) return false;
                if (!first) write(", ");
                first = false;
                RelativeSelector rel;
                const char lead = part[0];
                if (lead == '>') rel.lead = Combinator::Child;
                else if (lead == '+') rel.lead = Combinator::AdjacentSibling;
                else if (lead == '~') rel.lead = Combinator::GeneralSibling;
                if (rel.lead != Combinator::Descendant) {
                    part = trim(std::string_view(part).substr(1));
                    write(std::string{lead, ' '});
                }
                ParsedSelector sub = parseComplexSelector(part, context);
                if (sub.chain.entries.empty()) return false;
                write(sub.text);
                rel.chain = std::move(sub.chain);
                s.relativeArgs.push_back(std::move(rel));
            }
            return true;
        }
        if (s.value == "host" || s.value == "host-context") return tooDeep || parseCompoundArgument(arg, s.hostArg);
        if (s.value == "nth-child" || s.value == "nth-last-child" || s.value == "nth-of-type" || s.value == "nth-last-of-type")
            return parseNth(arg, s);
        if (s.value == "dir" || s.value == "state") {
            std::string name;
            if (!onlyIdent(arg, name)) return false;
            if (s.value == "dir") name = toLower(name);
            if (m_context.text) write(serializeIdent(name));
            s.identArgs.push_back(std::move(name));
            return true;
        }
        if (s.value == "lang" || s.value == "active-view-transition-type") {
            for (const std::string& part : splitSelectorCommas(arg)) {
                SelectorParser sub(part, m_context);
                sub.skipGaps();
                if (!s.identArgs.empty()) write(", ");
                std::string name;
                if (s.value == "lang" && (sub.peek() == '"' || sub.peek() == '\'')) {
                    name = sub.readString();
                    if (m_context.text) write(serializeString(name));
                } else if (sub.startsIdent()) {
                    name = sub.readIdent();
                    if (m_context.text) write(serializeIdent(name));
                } else {
                    return false;
                }
                sub.skipGaps();
                if (sub.m_invalid || !sub.atEnd()) return false;
                s.identArgs.push_back(s.value == "lang" ? toLower(name) : name);
            }
            return !s.identArgs.empty();
        }
        if (s.value == "heading") {
            for (const std::string& raw : splitSelectorCommas(arg)) {
                const std::string part = withoutComments(trim(raw));
                size_t at = 0;
                int level = 0;
                if (!readInteger(part, at, level, /*sign=*/true) || at != part.size()) return false;
                if (!s.identArgs.empty()) write(", ");
                s.identArgs.push_back(std::to_string(level));
                write(s.identArgs.back());
            }
            return !s.identArgs.empty();
        }
        return false;
    }

    SimpleSelector parsePseudoElement() {
        SimpleSelector s;
        s.type = SimpleSelectorType::PseudoElement;
        if (!startsIdent()) { m_invalid = true; return s; }
        s.value = toLower(readIdent());
        if (m_context.text) write("::" + serializeIdent(s.value));
        if (peek() != '(') {
            if (!oneOf(s.value, kPseudoElements) && !s.value.starts_with("-webkit-")) m_invalid = true;
            return s;
        }
        ++m_pos;
        std::string arg;
        if (!readArgument(arg)) return s;
        write("(");
        if (!parseElementArgument(s, arg)) m_invalid = true;
        write(")");
        return s;
    }

    bool parseElementArgument(SimpleSelector& s, const std::string& arg) {
        if (s.value == "slotted") return t_nesting >= kMaxSelectorNesting || parseCompoundArgument(arg, s.slottedArg);
        if (s.value == "part") {
            SelectorParser sub(arg, m_context);
            for (sub.skipGaps(); !sub.atEnd(); sub.skipGaps()) {
                if (!sub.startsIdent()) return false;
                const std::string name = sub.readIdent();
                if (sub.m_invalid) return false;
                if (!s.partArg.empty()) { s.partArg += ' '; write(" "); }
                s.partArg += name;
                if (m_context.text) write(serializeIdent(name));
            }
            return !s.partArg.empty();
        }
        if (s.value == "cue" || s.value == "cue-region") {
            write(withoutComments(trim(arg)));
            return !trim(arg).empty();
        }
        if (s.value == "highlight" || s.value == "picker") {
            std::string name;
            if (!onlyIdent(arg, name)) return false;
            if (m_context.text) write(serializeIdent(name));
            // Each name is a pseudo-element of its own, "highlight:name".
            s.value += ":" + name;
            return true;
        }
        if (s.value == "scroll-button") {
            const std::string side = toLower(withoutComments(trim(arg)));
            static constexpr std::string_view kSides[] = {"*", "up", "down", "left", "right", "prev", "next",
                                                          "block-start", "block-end", "inline-start", "inline-end"};
            write(side);
            if (!oneOf(side, kSides)) return false;
            s.identArgs.push_back(side);
            return true;
        }
        if (s.value.starts_with("view-transition-")) return parseTransitionArgument(trim(arg), s.identArgs);
        return false;
    }

    // `name`, `*`, `name.class.class` or `.class` (CSS View Transitions 2).
    bool parseTransitionArgument(const std::string& arg, std::vector<std::string>& out) {
        SelectorParser sub(arg, m_context);
        if (sub.peek() == '*') {
            ++sub.m_pos;
            out.push_back("*");
            write("*");
        } else if (sub.startsIdent()) {
            out.push_back(sub.readIdent());
            if (m_context.text) write(serializeIdent(out.back()));
        } else if (sub.peek() == '.') {
            out.push_back("*");
        } else {
            return false;
        }
        while (!sub.m_invalid && sub.peek() == '.') {
            ++sub.m_pos;
            if (!sub.startsIdent()) return false;
            out.push_back(sub.readIdent());
            if (m_context.text) write("." + serializeIdent(out.back()));
        }
        return !sub.m_invalid && sub.atEnd();
    }

    // Digits at `at`, after a sign when `sign`, held within what an int is.
    static bool readInteger(std::string_view s, size_t& at, int& out, bool sign) {
        bool negative = false;
        if (sign && at < s.size() && (s[at] == '+' || s[at] == '-')) negative = s[at++] == '-';
        if (at >= s.size() || !isDigit(s[at])) return false;
        int64_t v = 0;
        for (; at < s.size() && isDigit(s[at]); ++at) v = std::min<int64_t>(v * 10 + (s[at] - '0'), INT_MAX);
        out = static_cast<int>(negative ? -v : v);
        return true;
    }

    // The An+B microsyntax (CSS Syntax 3 §6) at `at`.
    static bool readAnPlusB(std::string_view s, size_t& at, int& a, int& b) {
        const auto word = [&](std::string_view w) {
            if (s.size() - at < w.size() || toLower(s.substr(at, w.size())) != w) return false;
            const size_t end = at + w.size();
            if (end < s.size() && (isNameChar(s[end]) || s[end] == '\\' || s[end] == '(')) return false;
            at = end;
            return true;
        };
        a = 0;
        b = 0;
        if (word("odd")) { a = 2; b = 1; return true; }
        if (word("even")) { a = 2; return true; }

        size_t p = at;
        int first = 0;
        const bool number = readInteger(s, p, first, true);
        if (!number) {
            p = at;
            first = 1;
            if (p < s.size() && (s[p] == '+' || s[p] == '-')) first = s[p++] == '-' ? -1 : 1;
        }
        if (p >= s.size() || (s[p] != 'n' && s[p] != 'N')) {
            if (!number || (p < s.size() && (isNameChar(s[p]) || s[p] == '.' || s[p] == '%' || s[p] == '\\'))) return false;
            b = first;
            at = p;
            return true;
        }
        a = first;
        ++p;
        const size_t afterN = p;
        // `n-1`, `n- 1`; `n+1`, `n + 1`.
        while (p < s.size() && isGap(s[p])) ++p;
        if (p >= s.size() || (s[p] != '+' && s[p] != '-')) {
            if (p == afterN && p < s.size() && (isNameChar(s[p]) || s[p] == '\\')) return false;
            at = afterN;
            return true;
        }
        const bool minus = s[p++] == '-';
        while (p < s.size() && isGap(s[p])) ++p;
        if (!readInteger(s, p, b, false)) return false;
        if (p < s.size() && (isNameChar(s[p]) || s[p] == '.' || s[p] == '%' || s[p] == '\\')) return false;
        if (minus) b = -b;
        at = p;
        return true;
    }

    bool parseNth(const std::string& arg, SimpleSelector& s) {
        size_t at = 0;
        while (at < arg.size() && isGap(arg[at])) ++at;
        if (!readAnPlusB(arg, at, s.nthA, s.nthB)) return false;
        if (m_context.text) {
            if (s.nthA == 0) {
                write(std::to_string(s.nthB));
            } else {
                if (s.nthA == -1) write("-");
                else if (s.nthA != 1) write(std::to_string(s.nthA));
                write("n");
                if (s.nthB > 0) write("+");
                if (s.nthB != 0) write(std::to_string(s.nthB));
            }
        }
        const std::string rest = trim(std::string_view(arg).substr(at));
        if (rest.empty()) return true;
        if (s.value != "nth-child" && s.value != "nth-last-child") return false;
        if (rest.size() < 3 || toLower(std::string_view(rest).substr(0, 2)) != "of" || isNameChar(rest[2]) || rest[2] == '\\' ||
            !isGap(arg[at]))
            return false;
        write(" of ");
        if (t_nesting >= kMaxSelectorNesting) return true;
        return parseList(rest.substr(2), s, argumentContext(), /*forgiving=*/false);
    }
};

}  // namespace

bool prepareSelectorText(const std::string& in, std::string& out) {
    out.clear();
    out.reserve(in.size() + 4);
    std::string open;  // the closing brackets due, innermost last
    char quote = 0;
    for (size_t i = 0; i < in.size(); ++i) {
        const char c = in[i];
        if (c == '\0') { out += "\xEF\xBF\xBD"; continue; }
        if (c == '\\') {
            if (i + 1 >= in.size()) return false;
            out += c;
            out += in[++i];
            continue;
        }
        if (quote) {
            if (c == '\n' || c == '\r' || c == '\f') return false;
            if (c == quote) quote = 0;
            out += c;
            continue;
        }
        if (c == '/' && i + 1 < in.size() && in[i + 1] == '*') {
            const size_t end = in.find("*/", i + 2);
            out += kSelectorComment;
            if (end == std::string::npos) break;
            i = end + 1;
            continue;
        }
        if (c == '"' || c == '\'') quote = c;
        else if (c == '(') open += ')';
        else if (c == '[') open += ']';
        else if (c == ')' || c == ']') {
            if (open.empty() || open.back() != c) return false;
            open.pop_back();
        }
        out += c;
    }
    if (quote) out += quote;
    out.append(open.rbegin(), open.rend());
    return true;
}

std::vector<std::string> splitSelectorCommas(const std::string& text) {
    std::vector<std::string> parts;
    size_t start = 0;
    int depth = 0;
    char quote = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '\\') { ++i; continue; }
        if (quote) { if (c == quote) quote = 0; continue; }
        if (c == '"' || c == '\'') quote = c;
        else if (c == '(' || c == '[') ++depth;
        else if (c == ')' || c == ']') --depth;
        else if (c == ',' && depth == 0) {
            parts.push_back(text.substr(start, i - start));
            start = i + 1;
        }
    }
    parts.push_back(text.substr(start));
    return parts;
}

ParsedSelector parseComplexSelector(const std::string& text, const SelectorContext& context) {
    ParsedSelector out;
    SelectorParser parser(text, context);
    out.chain = parser.parseChain();
    if (!out.chain.entries.empty()) out.text = parser.takeText();
    return out;
}

}  // namespace htmlayout::css
