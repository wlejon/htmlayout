#include "css/parser.h"
#include "css/check.h"
#include <algorithm>
#include <cctype>
#include <cstring>
#include <initializer_list>
#include <string>

namespace htmlayout::css {

namespace {

std::string trim(const std::string& s) {
    size_t start = s.find_first_not_of(" \t\n\r\f");
    if (start == std::string::npos) return "";
    size_t end = s.find_last_not_of(" \t\n\r\f");
    return s.substr(start, end - start + 1);
}

// @supports declaration probe: does this engine support `property: value`?
// The property must be one it reads, and the value one check.h lets pass.
bool isDeclarationSupported(std::string prop, std::string value) {
    auto toLower = [](std::string& s) {
        std::transform(s.begin(), s.end(), s.begin(),
                       [](unsigned char c) { return (char)std::tolower(c); });
    };
    prop = trim(prop);
    value = trim(value);
    toLower(prop);
    if (prop.rfind("--", 0) == 0) return checkDeclaration(prop, value) == DeclarationProblem::None;
    if (prop.empty() || value.empty()) return false;

    if (!isReadProperty(prop)) return false;
    if (checkDeclaration(prop, value) != DeclarationProblem::None) return false;
    // Displays a page may write and that are laid out as something else.
    toLower(value);
    if (prop == "display")
        return (value.rfind("ruby", 0) != 0 || value == "ruby" || value == "ruby-text") && value != "run-in" && value != "subgrid";
    return true;
}

// @supports condition evaluator (CSS Conditional Rules Level 3):
//   cond          := 'not' in-parens | in-parens ('and' in-parens)* | in-parens ('or' in-parens)*
//   in-parens     := '(' cond ')' | '(' declaration ')' | func '(' any ')'
// Unknown/unparseable constructs evaluate to false, per spec.
struct SupportsEvaluator {
    const std::string& s;
    size_t pos = 0;
    explicit SupportsEvaluator(const std::string& str) : s(str) {}

    void ws() {
        while (pos < s.size() && std::isspace((unsigned char)s[pos])) pos++;
    }
    bool keyword(const char* w) {
        size_t len = std::strlen(w);
        if (pos + len > s.size()) return false;
        for (size_t i = 0; i < len; i++)
            if (std::tolower((unsigned char)s[pos + i]) != w[i]) return false;
        if (pos + len < s.size()) {
            char c = s[pos + len];
            // (`not(` is a function's name.)
            if (std::isalnum((unsigned char)c) || c == '-' || c == '_' || c == '(') return false;
        }
        pos += len;
        return true;
    }

    int depth_ = 0;
    static constexpr int kMaxDepth = 64;

    bool parseCondition(bool& ok) {
        if (depth_ >= kMaxDepth) return false;
        ++depth_;
        struct Guard { int& d; ~Guard() { --d; } } guard{depth_};
        ws();
        if (keyword("not")) {
            bool inner;
            if (!parseInParens(inner)) return false;
            ok = !inner;
            return true;
        }
        bool acc;
        if (!parseInParens(acc)) return false;
        ws();
        // `and` and `or` never mix at one level without parentheses.
        const bool all = peekKeyword("and");
        while (pos < s.size() && keyword(all ? "and" : "or")) {
            bool r;
            if (!parseInParens(r)) return false;
            acc = all ? acc && r : acc || r;
            ws();
        }
        ok = acc;
        return true;
    }

    bool parseInParens(bool& ok) {
        if (depth_ >= kMaxDepth) return false;
        ++depth_;
        struct Guard { int& d; ~Guard() { --d; } } guard{depth_};
        ws();
        if (pos < s.size() && s[pos] == '(') {
            const size_t open = pos++;
            // A condition of its own, or a declaration.
            if (parseCondition(ok)) {
                ws();
                if (pos < s.size() && s[pos] == ')') { pos++; return true; }
            }
            pos = open;
            std::string inner;
            if (!block(inner)) return false;
            const auto colon = inner.find(':');
            ok = colon != std::string::npos &&
                 isDeclarationSupported(inner.substr(0, colon), withoutImportant(inner.substr(colon + 1)));
            return true;
        }
        // Function form, e.g. selector(...) — skip the balanced body.
        size_t start = pos;
        while (pos < s.size() &&
               (std::isalnum((unsigned char)s[pos]) || s[pos] == '-')) pos++;
        if (pos > start && pos < s.size() && s[pos] == '(') {
            std::string func = s.substr(start, pos - start);
            std::transform(func.begin(), func.end(), func.begin(),
                           [](unsigned char c) { return (char)std::tolower(c); });
            std::string inner;
            if (!block(inner)) return false;
            // Any other function is unknown: false.
            ok = func == "selector" ? supportsSelector(inner) : supportsFont(func, inner);
            return true;
        }
        return false;
    }

    // What is between the '(' at `pos` and its ')', past which it goes.
    bool block(std::string& inner) {
        const size_t open = pos;
        int depth = 0;
        char quote = 0;
        for (; pos < s.size(); pos++) {
            const char c = s[pos];
            if (c == '\\') pos++;
            else if (quote) { if (c == quote) quote = 0; }
            else if (c == '"' || c == '\'') quote = c;
            else if (c == '(') depth++;
            else if (c == ')' && --depth == 0) {
                inner = s.substr(open + 1, pos++ - open - 1);
                return true;
            }
        }
        pos = s.size();
        return false;
    }

    // `red !important` is `red` here.
    static std::string withoutImportant(std::string value) {
        value = trim(value);
        const size_t bang = value.rfind('!');
        if (bang == std::string::npos) return value;
        std::string word = trim(value.substr(bang + 1));
        std::transform(word.begin(), word.end(), word.begin(), [](unsigned char c) { return (char)std::tolower(c); });
        return word == "important" ? value.substr(0, bang) : value;
    }

    // font-format() and font-tech(): what the consumer's fonts are read from.
    static bool supportsFont(const std::string& func, std::string name) {
        name = trim(name);
        std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return (char)std::tolower(c); });
        const auto among = [&](std::initializer_list<const char*> list) {
            return std::any_of(list.begin(), list.end(), [&](const char* n) { return name == n; });
        };
        if (func == "font-format") return among({"woff2", "woff", "truetype", "opentype", "collection"});
        if (func == "font-tech")
            return among({"features-opentype", "variations", "palettes", "color-colrv0", "color-colrv1", "color-sbix", "color-cbdt"});
        return false;
    }

    bool peekKeyword(const char* w) {
        size_t save = pos;
        bool r = keyword(w);
        pos = save;
        return r;
    }
};

} // anonymous namespace

bool evaluateSupportsCondition(const std::string& condition) {
    if (trim(condition).empty()) return false;
    SupportsEvaluator ev(condition);
    bool ok = false;
    if (!ev.parseCondition(ok)) return false;
    ev.ws();
    return ok && ev.pos == condition.size();   // (nothing may follow it)
}

bool supportsDeclaration(const std::string& property, const std::string& value) {
    return isDeclarationSupported(property, value);
}

bool supportsCondition(const std::string& condition) {
    if (evaluateSupportsCondition(condition)) return true;
    // CSS.supports(conditionText) also accepts a bare declaration.
    std::string t = condition;
    while (!t.empty() && std::isspace((unsigned char)t.front())) t.erase(t.begin());
    if (!t.empty() && t.front() != '(')
        return evaluateSupportsCondition("(" + t + ")");
    return false;
}

} // namespace htmlayout::css
