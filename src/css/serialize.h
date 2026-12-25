#pragma once
// Writing CSS tokens back as text (CSSOM §2.1).
#include <cstdio>
#include <string>
#include <string_view>

namespace htmlayout::css {

inline void appendCodePointEscape(std::string& out, unsigned char c) {
    char buf[8];
    std::snprintf(buf, sizeof(buf), "\\%x ", static_cast<unsigned>(c));
    out += buf;
}

// "Serialize an identifier": `s`, escaped so that it reads back as one ident.
inline std::string serializeIdent(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 4);
    for (size_t i = 0; i < s.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        const bool digit = c >= '0' && c <= '9';
        if (c == 0) {
            out += "\xEF\xBF\xBD";
        } else if (c < 0x20 || c == 0x7F || (digit && (i == 0 || (i == 1 && s[0] == '-')))) {
            appendCodePointEscape(out, c);
        } else if (c >= 0x80 || digit || c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                   (c == '-' && s.size() > 1)) {
            out += static_cast<char>(c);
        } else {
            out += '\\';
            out += static_cast<char>(c);
        }
    }
    return out;
}

// "Serialize a string": in double quotes.
inline std::string serializeString(std::string_view s) {
    std::string out = "\"";
    for (const char ch : s) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (c == 0) out += "\xEF\xBF\xBD";
        else if (c < 0x20 || c == 0x7F) appendCodePointEscape(out, c);
        else {
            if (c == '"' || c == '\\') out += '\\';
            out += ch;
        }
    }
    out += '"';
    return out;
}

}  // namespace htmlayout::css
