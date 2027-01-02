#include "css/custom_values.h"
#include "css/math_functions.h"

#include <algorithm>
#include <cctype>
#include <functional>
#include <unordered_map>
#include <utility>

namespace htmlayout::css {

namespace {

constexpr int kDeepest = 200;   // references followed one from another

bool isWord(std::string_view s, std::string_view lower) {
    s = trimmed(s);
    if (s.size() != lower.size()) return false;
    for (size_t i = 0; i < s.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(s[i])) != lower[i]) return false;
    return true;
}

class Resolver {
public:
    Resolver(ComputedStyle& style, const std::vector<CustomDeclaration>& declared, const ComputedStyle* parentStyle,
             const ElementRef* elem, const CustomRules* rules)
        : style_(style), declared_(declared), parent_(parentStyle), elem_(elem), rules_(rules) {
        before_.reserve(declared.size());
        for (size_t i = 0; i < declared.size(); ++i) {
            Entry& e = entries_.try_emplace(*declared[i].property).first->second;
            before_.push_back(e.last);
            e.last = static_cast<int>(i);
        }
        own_ = [this](std::string_view name, const std::string*& value) { return find(name, value); };
    }

    void run() {
        for (auto& [name, e] : entries_)
            if (!e.done) resolve(name, e, 0);
        for (auto& [name, e] : entries_) style_[std::string(name)] = std::move(e.value);
    }

private:
    // What Tarjan's search for the cycles needs: the order a property was
    // come to in, and the earliest one still open that it leads back to.
    struct Entry {
        int last = -1;                 // its winning declaration
        int index = -1, low = -1;
        bool done = false, self = false;
        std::string value;
    };

    ComputedStyle& style_;
    const std::vector<CustomDeclaration>& declared_;
    const ComputedStyle* parent_;
    const ElementRef* elem_;
    const CustomRules* rules_;
    std::unordered_map<std::string_view, Entry> entries_;
    std::vector<int> before_;          // of each declaration, the one it won over
    std::vector<std::pair<std::string_view, Entry*>> open_;
    Entry* current_ = nullptr;
    int count_ = 0, depth_ = 0;
    std::function<bool(std::string_view, const std::string*&)> own_;

    bool find(std::string_view name, const std::string*& value) {
        const auto it = entries_.find(name);
        if (it == entries_.end()) return false;
        Entry& e = it->second;
        Entry* const from = current_;
        value = nullptr;
        if (!e.done && e.index < 0) {
            if (depth_ >= kDeepest) return true;
            resolve(it->first, e, depth_ + 1);
        }
        if (e.done) {
            if (!e.value.empty()) value = &e.value;
        } else if (from) {
            from->low = std::min(from->low, e.low);
            from->self = from->self || from == &e;
        }
        return true;
    }

    void resolve(std::string_view name, Entry& e, int depth) {
        Entry* const outer = std::exchange(current_, &e);
        const int outerDepth = std::exchange(depth_, depth);
        e.index = e.low = count_++;
        open_.emplace_back(name, &e);
        e.value = valueAt(name, e.last);
        current_ = outer;
        depth_ = outerDepth;
        if (e.low != e.index) return;   // part of a cycle that began before it
        const bool cycle = e.self || open_.back().second != &e;
        for (;;) {
            const auto [member, its] = open_.back();
            open_.pop_back();
            if (cycle) its->value.clear();
            holdToSyntax(member, its->value);
            its->done = true;
            if (its == &e) break;
        }
    }

    // The value of the declaration `i`, or of there being none left.
    std::string valueAt(std::string_view name, int i) {
        while (i >= 0) {
            const CustomDeclaration& d = declared_[static_cast<size_t>(i)];
            std::string value = *d.value;
            if (hasValueFunctions(value)) {
                bool invalid = false;
                value = resolveValueFunctions(value, {style_, parent_, elem_, rules_, name, &own_}, invalid);
                if (invalid) return {};
            }
            if (trimmed(value).empty()) return " ";
            const auto rollBack = [&](auto&& past) {
                int j = before_[static_cast<size_t>(i)];
                while (j >= 0 && !past(declared_[static_cast<size_t>(j)])) j = before_[static_cast<size_t>(j)];
                return j;
            };
            if (isWord(value, "initial")) return initial(name);
            if (isWord(value, "inherit")) return inherited(name);
            if (isWord(value, "unset")) return unset(name);
            if (isWord(value, "revert")) {
                i = rollBack([&](const CustomDeclaration& o) { return d.author && !o.author; });
                continue;
            }
            if (isWord(value, "revert-layer")) {
                i = rollBack([&](const CustomDeclaration& o) {
                    return o.author != d.author || o.layer != d.layer || o.isInline != d.isInline;
                });
                continue;
            }
            if (isWord(value, "revert-rule")) {
                i = rollBack([&](const CustomDeclaration& o) { return o.rule != d.rule || o.isInline != d.isInline; });
                continue;
            }
            return value;
        }
        return unset(name);
    }

    std::string initial(std::string_view name) const {
        if (!style_.registered) return {};
        const auto it = style_.registered->initials.find(name);
        return it == style_.registered->initials.end() ? std::string() : it->second;
    }
    std::string inherited(std::string_view name) const {
        const std::string* v = parent_ ? parent_->customProperty(name) : nullptr;
        return v ? *v : initial(name);
    }
    std::string unset(std::string_view name) const {
        return style_.registered && style_.registered->ownOnly.count(name) ? initial(name) : inherited(name);
    }

    // A registered property's value that is not of its syntax is what `unset`
    // makes of it (css-properties-values-api-1 §2.4).
    void holdToSyntax(std::string_view name, std::string& value) const {
        if (!style_.registered) return;
        const auto syntax = style_.registered->syntax.find(name);
        if (syntax == style_.registered->syntax.end()) return;
        if (syntax->second != "*") foldMath(value);
        if (!value.empty() && matchesSyntax(value, syntax->second)) return;
        value = unset(name);
    }
};

}  // namespace

void computeCustomProperties(ComputedStyle& style, const std::vector<CustomDeclaration>& declared,
                             const ComputedStyle* parentStyle, const ElementRef* elem, const CustomRules* rules) {
    if (!declared.empty()) Resolver(style, declared, parentStyle, elem, rules).run();
}

bool referencesHold(std::string_view v) {
    const auto nameChar = [](char c) {
        return std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' || c == '\\' || static_cast<unsigned char>(c) >= 0x80;
    };
    // What `{}` round the whole of an argument leaves; false when braces hold
    // only a part of it.
    const auto unwrap = [](std::string_view& s) {
        int depth = 0;
        char quote = 0;
        for (size_t i = 0; i < s.size(); ++i) {
            const char c = s[i];
            if (quote) { if (c == '\\') ++i; else if (c == quote) quote = 0; continue; }
            if (c == '"' || c == '\'') quote = c;
            else if (c == '{' && depth == 0 && i != 0) return false;
            else if (c == '(' || c == '[' || c == '{') ++depth;
            else if (c == ')' || c == ']') --depth;
            else if (c == '}' && --depth == 0 && i + 1 != s.size()) return false;
        }
        if (s.size() > 1 && s.front() == '{' && s.back() == '}') s = trimmed(s.substr(1, s.size() - 2));
        return true;
    };
    char inString = 0;
    for (size_t open = 0; open < v.size(); ++open) {
        const char at = v[open];
        if (inString) { if (at == '\\') ++open; else if (at == inString) inString = 0; continue; }
        if (at == '"' || at == '\'') { inString = at; continue; }
        if (at != 'v' || v.substr(open, 4) != "var(" || (open > 0 && nameChar(v[open - 1]))) continue;
        size_t end = open + 4;
        char quote = 0;
        for (int depth = 1; end < v.size(); ++end) {
            const char c = v[end];
            if (quote) { if (c == '\\') ++end; else if (c == quote) quote = 0; continue; }
            if (c == '"' || c == '\'') quote = c;
            else if (c == '(') ++depth;
            else if (c == ')' && --depth == 0) break;
        }
        const std::string_view args = v.substr(open + 4, std::min(end, v.size()) - open - 4);
        const auto parts = topLevelParts(args, ',');
        std::string_view name = parts.front();
        if (!unwrap(name) || name.empty()) return false;
        if (name.find('(') == std::string_view::npos &&
            (name.size() < 3 || !name.starts_with("--") || name.find_first_of(" \t\n\r\f{}") != std::string_view::npos))
            return false;
        if (parts.size() < 2) continue;
        const size_t comma = args.find(',', static_cast<size_t>(name.data() + name.size() - args.data()));
        std::string_view fallback = trimmed(args.substr(comma + 1));
        if (!unwrap(fallback)) return false;
    }
    return true;
}

}  // namespace htmlayout::css
