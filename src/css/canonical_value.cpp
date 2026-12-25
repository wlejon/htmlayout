#include "css/canonical_value.h"
#include "css/calc_text.h"
#include "css/declaration_text.h"
#include "css/serialize.h"
#include "css/value_functions.h"

#include <cstdint>

namespace htmlayout::css {

namespace {

bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }
bool isDigit(char c) { return c >= '0' && c <= '9'; }
bool isHex(char c) { return isDigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
bool isLetter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool isNameChar(char c) {
    return isLetter(c) || isDigit(c) || c == '-' || c == '_' || c == '\\' || static_cast<unsigned char>(c) >= 0x80;
}
char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

bool equalsLowered(std::string_view s, std::string_view lowered) {
    if (s.size() != lowered.size()) return false;
    for (size_t i = 0; i < s.size(); ++i)
        if (lower(s[i]) != lowered[i]) return false;
    return true;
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

// Whether nothing in it is ever written otherwise: letters, digits, `-`, `%`
// and `.` after a digit, a number's last digit after a `.` being no zero.
// Nearly every value a program sets is such.
bool isPlain(std::string_view v) {
    for (size_t i = 0; i < v.size(); ++i) {
        const char c = v[i];
        if ((c >= 'a' && c <= 'z') || isDigit(c) || c == '%') continue;
        if (c == '-' && i + 1 < v.size() && v[i + 1] != '.' && v[i + 1] != '0') continue;
        return false;
    }
    return true;
}

class Writer {
public:
    explicit Writer(std::string_view in) : in_(in) { out_.reserve(in.size() + 8); }

    std::string run() {
        while (at_ < in_.size()) {
            const char c = in_[at_];
            if (isSpace(c)) {
                ++at_;
                gap_ = true;
            } else if (c == '"' || c == '\'') {
                space();
                out_ += serializeString(readString());
            } else if (c == ',') {
                ++at_;
                out_ += ", ";
                skipSpace();
            } else if (c == '(' || c == '[') {
                space();
                open();
            } else if (c == ')' || c == ']') {
                ++at_;
                gap_ = false;
                out_ += c;
            } else if (c == '!') {
                ++at_;
                skipSpace();
                gap_ = true;
                space();
                out_ += '!';
            } else if (startsNumber()) {
                space();
                number();
            } else if (isNameChar(c)) {
                space();
                name();
            } else {
                space();
                ++at_;
                out_ += c;
                // (`#1e3` is no number.)
                if (c == '#') while (at_ < in_.size() && isNameChar(in_[at_])) out_ += in_[at_++];
            }
        }
        while (!out_.empty() && out_.back() == ' ') out_.pop_back();
        return std::move(out_);
    }

private:
    std::string_view in_;
    size_t at_ = 0;
    std::string out_;
    bool gap_ = false;  // white space is due before what comes next

    char peek(size_t off = 0) const { return at_ + off < in_.size() ? in_[at_ + off] : '\0'; }
    void skipSpace() {
        while (at_ < in_.size() && isSpace(in_[at_])) ++at_;
        gap_ = false;
    }
    void space() {
        if (gap_ && !out_.empty() && out_.back() != ' ') out_ += ' ';
        gap_ = false;
    }
    void open() {
        out_ += in_[at_++];
        skipSpace();
    }

    void readEscape(std::string& value) {
        ++at_;  // the backslash
        if (at_ >= in_.size()) return;
        if (!isHex(peek())) {
            value += in_[at_++];
            return;
        }
        uint32_t cp = 0;
        for (int i = 0; i < 6 && isHex(peek()); ++i) {
            const char h = in_[at_++];
            cp = (cp << 4) | static_cast<uint32_t>(isDigit(h) ? h - '0' : lower(h) - 'a' + 10);
        }
        if (at_ < in_.size() && isSpace(peek())) ++at_;
        appendUtf8(value, cp);
    }

    std::string readString() {
        std::string value;
        const char quote = in_[at_++];
        while (at_ < in_.size() && in_[at_] != quote) {
            if (in_[at_] == '\\' && peek(1) == '\n') at_ += 2;
            else if (in_[at_] == '\\') readEscape(value);
            else value += in_[at_++];
        }
        if (at_ < in_.size()) ++at_;
        return value;
    }

    bool startsNumber() const {
        const size_t sign = peek() == '+' || peek() == '-' ? 1 : 0;
        if (!isDigit(peek(sign)) && !(peek(sign) == '.' && isDigit(peek(sign + 1)))) return false;
        return sign == 0 || out_.empty() || gap_ || !isNameChar(out_.back());
    }

    void number() {
        std::string digits, fraction, exponent;
        const bool minus = peek() == '-';
        if (minus || peek() == '+') ++at_;
        while (isDigit(peek())) digits += in_[at_++];
        if (peek() == '.' && isDigit(peek(1))) {
            ++at_;
            while (isDigit(peek())) fraction += in_[at_++];
        }
        if ((peek() == 'e' || peek() == 'E') &&
            (isDigit(peek(1)) || ((peek(1) == '-' || peek(1) == '+') && isDigit(peek(2))))) {
            exponent += 'e';
            ++at_;
            if (!isDigit(peek())) exponent += in_[at_++];
            while (isDigit(peek())) exponent += in_[at_++];
        }
        size_t zeros = 0;
        while (zeros + 1 < digits.size() && digits[zeros] == '0') ++zeros;
        digits.erase(0, zeros);
        while (!fraction.empty() && fraction.back() == '0') fraction.pop_back();
        const bool zero = fraction.empty() && (digits.empty() || digits == "0");
        if (minus && !zero) out_ += '-';
        out_ += digits.empty() ? "0" : digits;
        if (!fraction.empty()) out_ += "." + fraction;
        out_ += exponent;
        // The unit; `2N+1` and `3D` name nothing a letter's case matters to.
        while (at_ < in_.size() && (isLetter(peek()) || peek() == '%')) out_ += lower(in_[at_++]);
    }

    void name() {
        const size_t start = at_;
        while (at_ < in_.size() && isNameChar(in_[at_])) at_ += in_[at_] == '\\' && at_ + 1 < in_.size() ? 2 : 1;
        const std::string_view word = in_.substr(start, at_ - start);
        out_ += word;
        if (peek() != '(') return;
        if (!equalsLowered(word, "url")) {
            open();
            return;
        }
        open();
        std::string value;
        if (peek() == '"' || peek() == '\'') {
            value = readString();
            // (Whatever comes after it in the brackets is a modifier.)
        } else {
            while (at_ < in_.size() && in_[at_] != ')') {
                if (in_[at_] == '\\') readEscape(value);
                else value += in_[at_++];
            }
            while (!value.empty() && isSpace(value.back())) value.pop_back();
        }
        out_ += serializeString(value);
    }
};

}  // namespace

std::string canonicalValue(std::string_view property, std::string_view value) {
    value = trimmed(value);
    if (isPlain(value) || property.starts_with("--") || property == "unicode-range" || hasValueFunctions(value))
        return std::string(value);
    for (const std::string_view wide : {"inherit", "initial", "unset", "revert", "revert-layer", "revert-rule"})
        if (equalsLowered(value, wide)) return std::string(wide);
    std::string text(value);
    lowerValue(property, text);
    if (text.find('(') != std::string::npos) simplifyCalculations(text);
    return Writer(text).run();
}

}  // namespace htmlayout::css
