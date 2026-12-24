#include "html/tokenizer.h"
#include "html/entities.h"

#include <algorithm>
#include <cstring>

namespace htmlayout::html {

namespace {

constexpr std::string_view kReplacement = "\xEF\xBF\xBD";

bool isSpace(char c) { return c == ' ' || c == '\n' || c == '\t' || c == '\f' || c == '\r'; }
bool isAlpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool isDigit(char c) { return c >= '0' && c <= '9'; }
bool isAlnum(char c) { return isAlpha(c) || isDigit(c); }
char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; }

int hexValue(char c) {
    if (isDigit(c)) return c - '0';
    c = lower(c);
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

void put(std::string& out, char c) {
    if (c) out += c;
    else out += kReplacement;
}

void putCodePoint(std::string& out, uint32_t cp) {
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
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

// &#128; to &#159; are what windows-1252 has there.
constexpr uint16_t kC1[32] = {0x20AC, 0x81,   0x201A, 0x192,  0x201E, 0x2026, 0x2020, 0x2021, 0x2C6, 0x2030, 0x160,
                              0x2039, 0x152,  0x8D,   0x17D,  0x8F,   0x90,   0x2018, 0x2019, 0x201C, 0x201D, 0x2022,
                              0x2013, 0x2014, 0x2DC,  0x2122, 0x161,  0x203A, 0x153,  0x9D,   0x17E, 0x178};

}  // namespace

Tokenizer::Tokenizer(std::string_view input) : in_(input) {
    if (input.find('\r') == std::string_view::npos) return;
    normalized_.reserve(input.size());
    for (size_t i = 0; i < input.size(); ++i) {
        if (input[i] != '\r') normalized_ += input[i];
        else if (i + 1 >= input.size() || input[i + 1] != '\n') normalized_ += '\n';
    }
    in_ = normalized_;
}

bool Tokenizer::startsWith(std::string_view word) const {
    if (in_.size() - pos_ < word.size()) return false;
    for (size_t i = 0; i < word.size(); ++i)
        if (lower(in_[pos_ + i]) != word[i]) return false;
    return true;
}

void Tokenizer::skipSpace() {
    while (!atEnd() && isSpace(in_[pos_])) ++pos_;
}

void Tokenizer::next(Token& t) {
    t.kind = Token::Kind::End;
    while (!atEnd()) {
        switch (state) {
            case State::Data:
                if (in_[pos_] != '<') return dataText(t);
                if (markup(t)) return;
                break;
            case State::Cdata:
                if (startsWith("]]>")) {
                    pos_ += 3;
                    state = State::Data;
                    break;
                }
                return cdataText(t);
            case State::Plaintext:
                return rawText(t);
            default:
                if (!atEndTag()) return rawText(t);
                pos_ += 2;
                if (tag(t, true)) return;
                break;
        }
    }
}

// --- Characters ---

void Tokenizer::dataText(Token& t) {
    const char c = in_[pos_];
    if (c == '\0') {
        t.kind = Token::Kind::Nul;
        t.text = in_.substr(pos_++, 1);
        return;
    }
    if (c == '&') {
        scratch_.clear();
        reference(scratch_, false);
        t.text = scratch_;
        t.kind = std::all_of(scratch_.begin(), scratch_.end(), isSpace) ? Token::Kind::Whitespace : Token::Kind::Chars;
        return;
    }
    const size_t start = pos_;
    if (isSpace(c)) {
        skipSpace();
        t.kind = Token::Kind::Whitespace;
    } else {
        while (!atEnd() && in_[pos_] != '<' && in_[pos_] != '&' && in_[pos_] != '\0') ++pos_;
        t.kind = Token::Kind::Chars;
    }
    t.text = in_.substr(start, pos_ - start);
}

void Tokenizer::cdataText(Token& t) {
    const char c = in_[pos_];
    const size_t start = pos_;
    if (c == '\0') {
        ++pos_;
        t.kind = Token::Kind::Nul;
    } else if (isSpace(c)) {
        skipSpace();
        t.kind = Token::Kind::Whitespace;
    } else {
        while (!atEnd() && in_[pos_] != '\0' && !(in_[pos_] == ']' && startsWith("]]>"))) ++pos_;
        t.kind = Token::Kind::Chars;
    }
    t.text = in_.substr(start, pos_ - start);
}

bool Tokenizer::atEndTag() const {
    if (lastStartTag.empty() || peek() != '<' || peek(1) != '/') return false;
    const size_t name = pos_ + 2;
    if (in_.size() - name < lastStartTag.size() + 1) return false;
    for (size_t i = 0; i < lastStartTag.size(); ++i)
        if (lower(in_[name + i]) != lastStartTag[i]) return false;
    const char after = in_[name + lastStartTag.size()];
    return isSpace(after) || after == '/' || after == '>';
}

// Everything up to the end tag that ends it (or the end of the input).
void Tokenizer::rawText(Token& t) {
    const size_t start = pos_;
    size_t end = in_.size();
    if (state == State::ScriptData) {
        end = scriptEnd();
    } else if (state != State::Plaintext) {
        while ((pos_ = in_.find('<', pos_)) != std::string_view::npos && !atEndTag()) ++pos_;
        if (pos_ != std::string_view::npos) end = pos_;
    }
    const std::string_view raw = in_.substr(start, end - start);
    t.text = raw;
    const bool references = state == State::Rcdata;
    if (raw.find('\0') != std::string_view::npos || (references && raw.find('&') != std::string_view::npos)) {
        scratch_.clear();
        for (pos_ = start; pos_ < end;) {
            if (references && in_[pos_] == '&') reference(scratch_, false);
            else put(scratch_, in_[pos_++]);
        }
        t.text = scratch_;
    }
    pos_ = end;
    t.kind = std::all_of(t.text.begin(), t.text.end(), isSpace) ? Token::Kind::Whitespace : Token::Kind::Chars;
}

// Where script text ends. Inside <!-- --> a <script> has to be closed too
// before </script> ends the element (the "escaped" states).
size_t Tokenizer::scriptEnd() const {
    enum { Plain, Escaped, DoubleEscaped } mode = Plain;
    int dashes = 0;
    Tokenizer at("");
    at.in_ = in_;
    at.lastStartTag = lastStartTag;
    const size_t size = in_.size();
    const auto isScriptWord = [&](size_t& i) {  // past the letters and what follows them
        size_t j = i;
        while (j < size && isAlpha(in_[j])) ++j;
        const std::string_view word = in_.substr(i, j - i);
        i = j;
        if (j >= size || !(isSpace(in_[j]) || in_[j] == '/' || in_[j] == '>')) return false;
        i = j + 1;
        if (word.size() != 6) return false;
        for (size_t k = 0; k < 6; ++k)
            if (lower(word[k]) != "script"[k]) return false;
        return true;
    };
    for (size_t i = pos_; i < size;) {
        const char c = in_[i];
        if (mode == Plain) {
            if (c != '<') {
                i = in_.find('<', i);
                if (i == std::string_view::npos) return size;
                continue;
            }
            at.pos_ = i;
            if (at.atEndTag()) return i;
            if (in_.substr(i, 4) == "<!--") {
                mode = Escaped;
                dashes = 2;
                i += 4;
            } else {
                ++i;
            }
            continue;
        }
        if (c == '-') {
            ++dashes;
            ++i;
            continue;
        }
        if (c == '>' && dashes >= 2) mode = Plain;
        dashes = 0;
        if (c != '<') {
            ++i;
            continue;
        }
        at.pos_ = i;
        if (mode == Escaped && at.atEndTag()) return i;
        ++i;
        if (mode == Escaped) {
            if (i < size && isAlpha(in_[i]) && isScriptWord(i)) mode = DoubleEscaped;
        } else if (i < size && in_[i] == '/') {
            if (isScriptWord(++i)) mode = Escaped;
        }
    }
    return size;
}

void Tokenizer::reference(std::string& out, bool inAttribute) {
    const size_t start = pos_++;  // the ampersand
    if (peek() == '#') {
        ++pos_;
        const bool hex = peek() == 'x' || peek() == 'X';
        if (hex) ++pos_;
        const size_t digits = pos_;
        uint32_t cp = 0;
        for (; !atEnd(); ++pos_) {
            const int v = hexValue(in_[pos_]);
            if (v < 0 || (!hex && v > 9)) break;
            if (cp <= 0x10FFFF) cp = cp * (hex ? 16 : 10) + static_cast<uint32_t>(v);
        }
        if (pos_ == digits) {
            out += in_.substr(start, pos_ - start);
            return;
        }
        if (peek() == ';') ++pos_;
        if (cp == 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) cp = 0xFFFD;
        else if (cp >= 0x80 && cp <= 0x9F) cp = kC1[cp - 0x80];
        putCodePoint(out, cp);
        return;
    }
    // The longest name in the table that starts here.
    const Entity* lo = kEntities;
    const Entity* hi = kEntities + kEntityCount;
    const Entity* found = nullptr;
    size_t foundLength = 0;
    for (size_t i = 0; lo < hi && pos_ + i < in_.size(); ++i) {
        const auto c = static_cast<unsigned char>(in_[pos_ + i]);
        if (!isAlnum(static_cast<char>(c)) && c != ';') break;
        const auto at = [i](const Entity& e) { return static_cast<unsigned char>(e.name[i]); };
        lo = std::lower_bound(lo, hi, c, [&](const Entity& e, unsigned char v) { return at(e) < v; });
        hi = std::upper_bound(lo, hi, c, [&](unsigned char v, const Entity& e) { return v < at(e); });
        if (lo < hi && lo->name[i + 1] == '\0') {
            found = lo;
            foundLength = i + 1;
        }
    }
    if (found && inAttribute && found->name[foundLength - 1] != ';') {
        // A query string's &copy=1 stays as it is.
        const char after = peek(foundLength);
        if (after == '=' || isAlnum(after)) found = nullptr;
    }
    if (!found) {
        out += '&';
        return;
    }
    pos_ += foundLength;
    putCodePoint(out, found->first);
    if (found->second) putCodePoint(out, found->second);
}

// --- Markup ---

bool Tokenizer::markup(Token& t) {
    const char c = peek(1);
    if (isAlpha(c)) {
        ++pos_;
        return tag(t, false);
    }
    if (c == '/') {
        if (isAlpha(peek(2))) {
            pos_ += 2;
            return tag(t, true);
        }
        if (pos_ + 2 >= in_.size()) {
            t.kind = Token::Kind::Chars;
            t.text = in_.substr(pos_);
            pos_ = in_.size();
            return true;
        }
        pos_ += 2;
        if (in_[pos_] == '>') {  // </> is nothing
            ++pos_;
            return false;
        }
        bogusComment(t);
        return true;
    }
    if (c == '?') return instruction(t);
    if (c == '!') {
        pos_ += 2;
        if (startsWith("--")) {
            pos_ += 2;
            comment(t);
        } else if (startsWith("doctype")) {
            pos_ += 7;
            doctype(t);
        } else if (in_.substr(pos_, 7) == "[CDATA[" && allowCdata) {
            pos_ += 7;
            state = State::Cdata;
            return false;
        } else {
            bogusComment(t);
        }
        return true;
    }
    t.kind = Token::Kind::Chars;
    t.text = in_.substr(pos_++, 1);
    return true;
}

bool Tokenizer::tag(Token& t, bool end) {
    t.name.clear();
    t.attrs.clear();
    t.selfClosing = false;
    for (;; ++pos_) {
        if (atEnd()) return false;
        const char c = in_[pos_];
        if (isSpace(c) || c == '/' || c == '>') break;
        put(t.name, lower(c));
    }
    if (!attributes(t)) return false;
    t.tag = tagOf(t.name);
    if (end) {
        t.kind = Token::Kind::EndTag;
        t.attrs.clear();
        state = State::Data;
    } else {
        t.kind = Token::Kind::StartTag;
        line_ += static_cast<uint32_t>(std::count(in_.begin() + counted_, in_.begin() + pos_, '\n'));
        counted_ = pos_;
        t.line = line_;
        lastStartTag = t.name;
    }
    return true;
}

bool Tokenizer::attributes(Token& t) {
    for (;;) {
        skipSpace();
        if (atEnd()) return false;
        if (in_[pos_] == '>') {
            ++pos_;
            return true;
        }
        if (in_[pos_] == '/') {
            ++pos_;
            if (atEnd()) return false;
            if (in_[pos_] == '>') {
                ++pos_;
                t.selfClosing = true;
                return true;
            }
            continue;
        }
        Attribute a;
        for (const size_t start = pos_;; ++pos_) {
            if (atEnd()) return false;
            const char c = in_[pos_];
            if (isSpace(c) || c == '/' || c == '>' || (c == '=' && pos_ > start)) break;
            put(a.name, lower(c));
        }
        skipSpace();
        if (atEnd()) return false;
        bool closed = false;
        if (in_[pos_] == '=') {
            ++pos_;
            skipSpace();
            if (atEnd()) return false;
            const char quote = in_[pos_];
            if (quote == '"' || quote == '\'') {
                for (++pos_;;) {
                    if (atEnd()) return false;
                    const char c = in_[pos_];
                    if (c == quote) break;
                    if (c == '&') reference(a.value, true);
                    else put(a.value, c), ++pos_;
                }
                ++pos_;
            } else if (quote == '>') {
                ++pos_;
                closed = true;
            } else {
                for (;;) {
                    if (atEnd()) return false;
                    const char c = in_[pos_];
                    if (isSpace(c) || c == '>') break;
                    if (c == '&') reference(a.value, true);
                    else put(a.value, c), ++pos_;
                }
            }
        }
        const bool repeated =
            std::any_of(t.attrs.begin(), t.attrs.end(), [&](const Attribute& b) { return b.name == a.name; });
        if (!repeated) t.attrs.push_back(std::move(a));
        if (closed) return true;
    }
}

void Tokenizer::bogusComment(Token& t, std::string_view opening) {
    t.kind = Token::Kind::Comment;
    t.data = opening;
    while (!atEnd() && in_[pos_] != '>') put(t.data, in_[pos_++]);
    ++pos_;
}

void Tokenizer::comment(Token& t) {
    t.kind = Token::Kind::Comment;
    t.data.clear();
    if (peek() == '>') {  // <!-->
        ++pos_;
        return;
    }
    if (peek() == '-' && peek(1) == '>') {  // <!--->
        pos_ += 2;
        return;
    }
    // It ends at --> or --!>; what looked like the start of one is its text.
    while (!atEnd()) {
        if (in_[pos_] == '-' && (pos_ + 1 >= in_.size() || in_[pos_ + 1] == '-')) {
            if (pos_ + 2 >= in_.size()) {
                pos_ = in_.size();
                return;
            }
            if (in_[pos_ + 2] == '>') {
                pos_ += 3;
                return;
            }
            if (in_[pos_ + 2] == '!') {
                if (pos_ + 3 >= in_.size()) {
                    pos_ = in_.size();
                    return;
                }
                if (in_[pos_ + 3] == '>') {
                    pos_ += 4;
                    return;
                }
            }
        }
        put(t.data, in_[pos_++]);
    }
}

// <?target data?>. What is not one is a comment, question mark and all.
bool Tokenizer::instruction(Token& t) {
    ++pos_;
    const size_t start = pos_++;  // the question mark
    if (atEnd()) return false;
    if (!isAlpha(in_[pos_]) && in_[pos_] != '_') {
        pos_ = start;
        bogusComment(t);
        return true;
    }
    const size_t name = pos_;
    while (!atEnd() && (isAlnum(in_[pos_]) || in_[pos_] == '-' || in_[pos_] == '_')) ++pos_;
    if (atEnd()) return false;
    t.name = in_.substr(name, pos_ - name);
    std::string folded = t.name;
    for (char& c : folded) c = lower(c);
    const char c = in_[pos_];
    if (!(isSpace(c) || c == '?' || c == '>') || folded == "xml" || folded == "xml-stylesheet") {
        pos_ = start;
        bogusComment(t);
        return true;
    }
    skipSpace();
    t.data.clear();
    for (;; ++pos_) {
        if (atEnd()) return false;
        if (in_[pos_] == '>') break;
        if (in_[pos_] == '?' && peek(1) == '>') {
            ++pos_;
            break;
        }
        if (in_[pos_] == '?' && pos_ + 1 >= in_.size()) {
            pos_ = in_.size();
            return false;
        }
        put(t.data, in_[pos_]);
    }
    ++pos_;
    t.kind = Token::Kind::Instruction;
    return true;
}

// A quoted identifier. `done` when the doctype ended inside it.
void Tokenizer::identifier(std::string& out, bool& has, Token& t, bool& done) {
    const char quote = in_[pos_++];
    has = true;
    for (; !atEnd(); ++pos_) {
        if (in_[pos_] == quote) {
            ++pos_;
            return;
        }
        if (in_[pos_] == '>') break;
        put(out, in_[pos_]);
    }
    if (!atEnd()) ++pos_;
    t.forceQuirks = true;
    done = true;
}

void Tokenizer::doctype(Token& t) {
    t.kind = Token::Kind::Doctype;
    t.name.clear();
    t.publicId.clear();
    t.systemId.clear();
    t.hasName = t.hasPublicId = t.hasSystemId = t.forceQuirks = false;

    skipSpace();
    while (!atEnd() && !isSpace(in_[pos_]) && in_[pos_] != '>') {
        put(t.name, lower(in_[pos_++]));
        t.hasName = true;
    }
    if (!t.hasName) t.forceQuirks = true;
    // Ends the doctype here: at '>' or the end of the input.
    const auto ended = [&](bool quirks) {
        if (atEnd()) t.forceQuirks = true;
        else if (in_[pos_] != '>') return false;
        else ++pos_;
        if (quirks) t.forceQuirks = true;
        return true;
    };
    const auto isQuote = [&] { return !atEnd() && (in_[pos_] == '"' || in_[pos_] == '\''); };
    const auto bogus = [&] {
        while (!atEnd() && in_[pos_] != '>') ++pos_;
        if (!atEnd()) ++pos_;
    };
    skipSpace();
    if (ended(false)) return;
    const bool isPublic = startsWith("public");
    if (!isPublic && !startsWith("system")) {
        t.forceQuirks = true;
        return bogus();
    }
    pos_ += 6;
    skipSpace();
    if (ended(true)) return;
    bool done = false;
    if (isPublic) {
        if (!isQuote()) {
            t.forceQuirks = true;
            return bogus();
        }
        identifier(t.publicId, t.hasPublicId, t, done);
        if (done) return;
        skipSpace();
        if (ended(false)) return;
    }
    if (!isQuote()) {
        t.forceQuirks = true;
        return bogus();
    }
    identifier(t.systemId, t.hasSystemId, t, done);
    if (done) return;
    skipSpace();
    if (ended(false)) return;
    bogus();  // what follows is ignored, and is no cause for quirks
}

}  // namespace htmlayout::html
