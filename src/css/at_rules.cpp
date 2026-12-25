#include "css/at_rules.h"
#include "css/custom_rules.h"
#include "css/nesting.h"
#include "css/value_functions.h"

#include <algorithm>
#include <cctype>

namespace htmlayout::css {

namespace {

thread_local const ElementRef* t_scopeRoot = nullptr;

struct ScopeRootGuard {
    const ElementRef* before = t_scopeRoot;
    explicit ScopeRootGuard(const ElementRef* root) { t_scopeRoot = root; }
    ~ScopeRootGuard() { t_scopeRoot = before; }
    ScopeRootGuard(const ScopeRootGuard&) = delete;
    ScopeRootGuard& operator=(const ScopeRootGuard&) = delete;
};

// The text inside the parentheses `s` starts with, which are taken off it.
bool takeParens(std::string_view& s, std::string_view& inner) {
    s = trimmed(s);
    if (s.empty() || s[0] != '(') return false;
    int depth = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '(') ++depth;
        else if (s[i] == ')' && --depth == 0) {
            inner = trimmed(s.substr(1, i - 1));
            s = trimmed(s.substr(i + 1));
            return true;
        }
    }
    return false;
}

bool isScopingRoot(const ScopeLimits& limits, const ElementRef& e) {
    if (limits.start.empty()) return limits.outer ? isScopingRoot(*limits.outer, e) : e.parent() == nullptr;
    int unused = 0;
    for (const Selector& s : limits.start)
        if (limits.outer ? matchesInScope(*limits.outer, s, e, unused) : s.matches(e)) return true;
    return false;
}

// Whether something from `elem` up to `root` is an end of the scope.
bool isCutOff(const ScopeLimits& limits, const ElementRef& root, const ElementRef& elem) {
    if (limits.end.empty()) return false;
    const ScopeRootGuard guard(&root);
    for (const ElementRef* e = &elem; e; e = e->parent()) {
        for (const Selector& s : limits.end)
            if (s.matches(*e)) return true;
        if (e == &root) break;
    }
    return false;
}

}  // namespace

const ElementRef* matchingScopeRoot() { return t_scopeRoot; }

bool matchesInScope(const ScopeLimits& limits, const Selector& selector, const ElementRef& elem, int& distance) {
    int steps = 0;
    for (const ElementRef* root = &elem; root; root = root->parent(), ++steps) {
        bool isRoot = false;
        {
            const ScopeRootGuard none(nullptr);
            isRoot = isScopingRoot(limits, *root);
        }
        if (!isRoot || isCutOff(limits, *root, elem)) continue;
        const ScopeRootGuard guard(root);
        if (selector.matches(elem)) {
            distance = steps;
            return true;
        }
    }
    return false;
}

std::shared_ptr<const ScopeLimits> parseScopeLimits(const std::string& prelude, const std::vector<std::string>* parents,
                                                    std::shared_ptr<const ScopeLimits> outer) {
    auto out = std::make_shared<ScopeLimits>();
    out->outer = std::move(outer);
    std::string_view rest = trimmed(prelude), inner;
    if (takeParens(rest, inner)) {
        std::vector<std::string> list;
        if (inner.find('&') == std::string_view::npos) list = nesting::splitSelectorList(inner);
        else if (parents) list = nesting::resolve(inner, *parents);
        else list = nesting::resolveTopLevel(inner);
        for (const std::string& s : list)
            for (Selector& parsed : parseSelectorList(s)) out->start.push_back(std::move(parsed));
        if (out->start.empty()) return nullptr;
    } else if (parents) {
        for (const std::string& s : *parents)
            for (Selector& parsed : parseSelectorList(s)) out->start.push_back(std::move(parsed));
    }
    if (rest.empty()) return out;
    if (!rest.starts_with("to") || rest.size() < 3 || (rest[2] != ' ' && rest[2] != '(')) return nullptr;
    rest.remove_prefix(2);
    if (!takeParens(rest, inner) || !rest.empty()) return nullptr;
    for (const std::string& s : nesting::resolveTopLevel(inner)) {
        const bool relative = !s.empty() && (s[0] == '>' || s[0] == '+' || s[0] == '~');
        for (Selector& parsed : parseSelectorList(relative ? ":scope " + s : s)) out->end.push_back(std::move(parsed));
    }
    return out->end.empty() ? nullptr : out;
}

bool parsePropertyRule(const std::string& prelude, const Descriptors& descriptors, PropertyRule& out) {
    out = {};
    out.name = std::string(trimmed(prelude));
    if (!ComputedStyle::isCustom(out.name) || out.name.size() < 3) return false;
    bool hasSyntax = false, hasInherits = false;
    for (const auto& [name, value] : descriptors) {
        if (name == "syntax") {
            std::string_view s = trimmed(value);
            if (s.size() < 2 || (s.front() != '"' && s.front() != '\'') || s.back() != s.front()) return false;
            out.syntax = std::string(trimmed(s.substr(1, s.size() - 2)));
            hasSyntax = true;
        } else if (name == "inherits") {
            if (value != "true" && value != "false") return false;
            out.inherits = value == "true";
            hasInherits = true;
        } else if (name == "initial-value") {
            out.initialValue = std::string(trimmed(value));
            out.hasInitialValue = true;
        }
    }
    if (!hasSyntax || !hasInherits || !isSyntax(out.syntax)) return false;
    if (out.syntax == "*") return true;
    return out.hasInitialValue && matchesSyntax(out.initialValue, out.syntax);
}

bool parseFunctionRule(const std::string& prelude, const Descriptors& descriptors, FunctionRule& out) {
    out = {};
    const std::string_view text = trimmed(prelude);
    const size_t open = text.find('(');
    if (open == std::string_view::npos || open < 3 || !text.starts_with("--")) return false;
    out.name = std::string(text.substr(0, open));
    std::string_view rest = text.substr(open), inner;
    if (!takeParens(rest, inner)) return false;

    // "<length>" as it stands, type(<length> | auto) without its wrapping.
    const auto syntaxOf = [](std::string_view s) {
        s = trimmed(s);
        if (s.starts_with("type(") && s.back() == ')') s = trimmed(s.substr(5, s.size() - 6));
        return std::string(s);
    };
    if (!inner.empty()) {
        for (const std::string_view given : topLevelParts(inner, ',')) {
            FunctionRule::Parameter p;
            std::string_view head = given;
            if (const size_t colon = given.find(':'); colon != std::string_view::npos) {
                head = trimmed(given.substr(0, colon));
                p.defaultValue = std::string(trimmed(given.substr(colon + 1)));
                p.hasDefault = true;
            }
            const size_t end = std::min(head.find_first_of(" <"), head.size());
            p.name = std::string(head.substr(0, end));
            if (!ComputedStyle::isCustom(p.name)) return false;
            if (const std::string syntax = syntaxOf(head.substr(end)); !syntax.empty()) p.syntax = syntax;
            if (!isSyntax(p.syntax)) return false;
            out.parameters.push_back(std::move(p));
        }
    }
    if (!rest.empty()) {
        if (!rest.starts_with("returns")) return false;
        out.returns = syntaxOf(rest.substr(7));
        if (!isSyntax(out.returns)) return false;
    }
    for (const auto& [name, value] : descriptors) {
        if (name == "result") out.result = value;
        else if (ComputedStyle::isCustom(name)) out.locals.emplace_back(name, value);
    }
    return !out.result.empty();
}

std::vector<std::string> fontFaceSources(const std::string& value) {
    const auto unquoted = [](std::string_view v) {
        v = trimmed(v);
        if (v.size() >= 2 && (v.front() == '"' || v.front() == '\'') && v.back() == v.front()) v = v.substr(1, v.size() - 2);
        return std::string(v);
    };
    const auto lower = [](std::string v) {
        for (char& c : v) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return v;
    };
    // The words in `name(...)` in the lower case `rest`; none when it is not there.
    const auto wordsOf = [&](const std::string& rest, std::string_view name) {
        std::vector<std::string> words;
        const size_t at = rest.find(name);
        if (at == std::string::npos) return words;
        const size_t from = at + name.size(), to = std::min(rest.find(')', from), rest.size());
        for (const std::string_view w : topLevelParts(std::string_view(rest).substr(from, to - from), ','))
            words.push_back(unquoted(w));
        return words;
    };
    const auto readable = [](std::string_view format) {
        if (format.ends_with("-variations")) format.remove_suffix(11);
        return format == "woff2" || format == "woff" || format == "truetype" || format == "opentype" || format == "collection";
    };
    const auto drawn = [](std::string_view tech) {
        return tech == "variations" || tech == "palettes" || tech == "features-opentype" || tech == "features-aat" ||
               tech == "color-colrv0" || tech == "color-colrv1" || tech == "color-sbix" || tech == "color-cbdt";
    };
    std::vector<std::string> out;
    for (const std::string_view entry : topLevelParts(value, ',')) {
        const std::string e(entry);
        const size_t u = e.find("url(");
        if (u == std::string::npos) continue;  // local(), or nothing usable
        // The ')' after a quoted url: one inside the quotes is part of it.
        size_t close = e.find_first_not_of(" \t\r\n\f", u + 4);
        if (close != std::string::npos && (e[close] == '"' || e[close] == '\'')) close = e.find(e[close], close + 1);
        if (close != std::string::npos) close = e.find(')', close);
        if (close == std::string::npos) continue;
        const std::string url = unquoted(std::string_view(e).substr(u + 4, close - u - 4));
        if (url.empty()) continue;
        const std::string rest = lower(e.substr(close + 1));
        const std::vector<std::string> formats = wordsOf(rest, "format("), techs = wordsOf(rest, "tech(");
        if (!formats.empty() && std::none_of(formats.begin(), formats.end(), readable)) continue;
        if (!std::all_of(techs.begin(), techs.end(), drawn)) continue;
        if (formats.empty() && !lower(url.substr(0, 5)).starts_with("data:")) {
            std::string path = lower(url);
            if (const size_t q = path.find_first_of("?#"); q != std::string::npos) path.erase(q);
            if (path.ends_with(".eot") || path.ends_with(".svg") || path.ends_with(".svgz")) continue;
        }
        out.push_back(url);
    }
    return out;
}

}  // namespace htmlayout::css
