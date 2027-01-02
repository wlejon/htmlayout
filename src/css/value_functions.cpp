#include "css/value_functions.h"
#include "css/container_query.h"
#include "css/math_functions.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <unordered_set>
#include <utility>

namespace htmlayout::css {

namespace {

constexpr int kMaxDepth = 64;
constexpr size_t kMaxResultBytes = 128 * 1024;

bool space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }
bool identChar(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' || static_cast<unsigned char>(c) >= 0x80;
}

enum class Fn { None, Var, Attr, If, Env, SiblingIndex, SiblingCount, Random, Custom };

bool same(std::string_view s, std::string_view lower) {
    if (s.size() != lower.size()) return false;
    for (size_t i = 0; i < s.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(s[i])) != lower[i]) return false;
    return true;
}

Fn functionNamed(std::string_view n) {
    if (n.size() < 2) return Fn::None;
    if (n[0] == '-' && n[1] == '-') return n.size() > 2 ? Fn::Custom : Fn::None;
    switch (n[0] | 0x20) {
        case 'v': return same(n, "var") ? Fn::Var : Fn::None;
        case 'a': return same(n, "attr") ? Fn::Attr : Fn::None;
        case 'i': return same(n, "if") ? Fn::If : Fn::None;
        case 'e': return same(n, "env") ? Fn::Env : Fn::None;
        case 'r': return same(n, "random") ? Fn::Random : Fn::None;
        case 's': return same(n, "sibling-index") ? Fn::SiblingIndex : same(n, "sibling-count") ? Fn::SiblingCount : Fn::None;
        default: return Fn::None;
    }
}

// The ')' closing the '(' at `open`, or the end.
size_t closing(std::string_view s, size_t open) {
    int depth = 0;
    char quote = 0;
    for (size_t i = open; i < s.size(); ++i) {
        const char c = s[i];
        if (quote) { if (c == '\\') ++i; else if (c == quote) quote = 0; continue; }
        if (c == '"' || c == '\'') quote = c;
        else if (c == '(') ++depth;
        else if (c == ')' && --depth == 0) return i;
    }
    return s.size();
}

std::string quoted(std::string_view s, size_t maxBytes, bool& overflow) {
    overflow = false;
    std::string out = "\"";
    for (char c : s) {
        const size_t add = (c == '\n') ? 3u : ((c == '"' || c == '\\') ? 2u : 1u);
        if (add > maxBytes || out.size() > maxBytes - add) { overflow = true; return {}; }
        if (c == '"' || c == '\\') out += '\\';
        if (c == '\n') { out += "\\a "; continue; }
        out += c;
    }
    if (out.size() >= maxBytes) { overflow = true; return {}; }
    return out + "\"";
}

uint64_t mix(uint64_t h, std::string_view s) {
    for (char c : s) h = (h ^ static_cast<unsigned char>(c)) * 1099511628211ull;
    return h;
}

// A number in [0, 1) that `h` alone decides.
double unitRandom(uint64_t h) {
    h ^= h >> 30; h *= 0xbf58476d1ce4e5b9ull;
    h ^= h >> 27; h *= 0x94d049bb133111ebull;
    h ^= h >> 31;
    return static_cast<double>(h >> 11) / 9007199254740992.0;
}

class Resolver {
public:
    explicit Resolver(const ValueContext& c) : c_(c), property_(c.property) {}
    bool invalid = false;

    std::string run(std::string_view v, int depth) {
        if (depth >= kMaxDepth || budget_ == 0) return fail();
        std::string out;
        size_t i = 0;
        // What is put in stays a token of its own beside what is next to it.
        bool placed = false;
        const auto part = [&](std::string_view next) {
            if (!out.empty() && !next.empty() && (identChar(out.back()) || out.back() == '#' || out.back() == '@') &&
                (identChar(next[0]) || next[0] == '.' || next[0] == '%' || next[0] == '('))
                take(out, " ");
        };
        while (i < v.size() && !invalid) {
            const char ch = v[i];
            size_t j = i + 1;
            if (ch == '"' || ch == '\'') {
                while (j < v.size() && v[j] != ch) j += v[j] == '\\' ? 2 : 1;
                j = std::min(j + 1, v.size());
            } else if (identChar(ch)) {
                while (j < v.size() && identChar(v[j])) ++j;
                if (j < v.size() && v[j] == '(') {
                    const std::string_view name = v.substr(i, j - i);
                    if (const Fn fn = functionNamed(name); fn != Fn::None) {
                        const size_t close = closing(v, j);
                        const std::string given = call(fn, name, trimmed(v.substr(j + 1, close - j - 1)), depth + 1);
                        if (invalid) return {};
                        part(given);
                        if (invalid) return {};
                        if (given.size() > kMaxResultBytes || out.size() > kMaxResultBytes - given.size()) return budgetFail();
                        out += given;
                        placed = true;
                        i = std::min(close + 1, v.size());
                        continue;
                    }
                }
            }
            if (std::exchange(placed, false)) part(v.substr(i, j - i));
            if (invalid) return {};
            take(out, v.substr(i, j - i));
            i = j;
        }
        return invalid ? std::string{} : out;
    }

private:
    const ValueContext& c_;
    std::string property_;
    int randoms_ = 0;  // how many random()s of property_ came before
    std::unordered_set<std::string> visiting_;
    size_t budget_ = kMaxResultBytes;
    std::vector<StyleMap> frames_;  // the parameters and locals of the functions being called

    std::string fail() { invalid = true; return {}; }
    std::string budgetFail() { budget_ = 0; invalid = true; return {}; }

    // Each byte is charged once, where it is copied or synthesized.
    void take(std::string& out, std::string_view s) {
        if (s.size() > budget_ || s.size() > kMaxResultBytes - out.size()) { budget_ = 0; invalid = true; return; }
        budget_ -= s.size();
        out += s;
    }

    std::string charge(std::string s) {
        if (s.size() > budget_) return budgetFail();
        budget_ -= s.size();
        return s;
    }

    const std::string* lookup(std::string_view name) const {
        for (auto f = frames_.rbegin(); f != frames_.rend(); ++f)
            if (const auto it = f->find(name); it != f->end()) return &it->second;
        const std::string* v = nullptr;
        if (c_.own && (*c_.own)(name, v)) return v;
        v = c_.style.customProperty(name);
        if (v) return v->empty() ? nullptr : v;   // "" is the guaranteed-invalid value
        if (c_.parentStyle && !(c_.style.registered && c_.style.registered->ownOnly.count(name))) {
            v = c_.parentStyle->customProperty(name);
            if (v && !v->empty()) return v;
        }
        return nullptr;
    }

    // The parts of `args` before and after its first comma.
    struct Split { std::string_view head, fallback; bool has; };
    static Split split(std::string_view args) {
        const auto parts = topLevelParts(args, ',');
        if (parts.size() < 2) return {trimmed(args), {}, false};
        const size_t at = static_cast<size_t>(parts[0].data() + parts[0].size() - args.data());
        return {parts[0], trimmed(args.substr(args.find(',', at) + 1)), true};
    }
    std::string fallback(const Split& s, int depth) { return s.has ? run(unwrapped(s.fallback), depth) : fail(); }

    // An argument may stand in braces, for the commas in it.
    static std::string_view unwrapped(std::string_view s) {
        s = trimmed(s);
        return s.size() > 1 && s.front() == '{' && s.back() == '}' ? trimmed(s.substr(1, s.size() - 2)) : s;
    }

    std::string call(Fn fn, std::string_view name, std::string_view args, int depth) {
        switch (fn) {
            case Fn::Var: return var(args, depth);
            case Fn::Attr: return attr(args, depth);
            case Fn::If: return conditional(args, depth);
            case Fn::Env: {
                const Split s = split(args);
                if (s.head.starts_with("safe-area-inset-")) return charge("0px");
                return fallback(s, depth);
            }
            case Fn::SiblingIndex: return c_.elem ? charge(std::to_string(c_.elem->childIndex() + 1)) : fail();
            case Fn::SiblingCount: return c_.elem ? charge(std::to_string(c_.elem->siblingCount())) : fail();
            case Fn::Random: return random(args, depth);
            case Fn::Custom: return custom(name, args, depth);
            case Fn::None: break;
        }
        return fail();
    }

    // A reference to a variable that is being resolved already is a cycle: the
    // guaranteed-invalid value, so its fallback.
    std::string var(std::string_view args, int depth) {
        const Split s = split(args);
        std::string name(unwrapped(s.head));
        if (name.find('(') != std::string::npos) {
            name = std::string(unwrapped(run(std::string(name), depth)));
            if (invalid) return {};
        }
        if (visiting_.count(name)) return fallback(s, depth);
        const std::string* value = lookup(name);
        if (!value) return fallback(s, depth);
        visiting_.insert(name);
        const std::string property = std::exchange(property_, name);
        const int randoms = std::exchange(randoms_, 0);
        const std::string held = *value;
        std::string out = run(held, depth);
        property_ = property;
        randoms_ = randoms;
        visiting_.erase(name);
        return out;
    }

    // attr( <name> [ type(<syntax>) | raw-string | <unit> ]? , <fallback>? )
    std::string attr(std::string_view args, int depth) {
        const Split s = split(args);
        const size_t nameEnd = std::min(s.head.find_first_of(" \t\n("), s.head.size());
        const std::string_view name = s.head.substr(0, nameEnd), type = trimmed(s.head.substr(nameEnd));
        if (type.empty() && property_ == "content") {
            if (args.size() + 6 > budget_) return budgetFail();
            return charge("attr(" + std::string(args) + ")");
        }
        const bool has = c_.elem && c_.elem->hasAttribute(name);
        const std::string_view value = has ? c_.elem->getAttribute(name) : std::string_view{};
        if (type.empty() || same(type, "raw-string") || same(type, "string")) {
            if (has) {
                if (value.size() > budget_) return budgetFail();
                bool overflow = false;
                std::string q = quoted(value, budget_, overflow);
                if (overflow) return budgetFail();
                return charge(std::move(q));
            }
            return s.has ? run(s.fallback, depth) : charge("\"\"");
        }
        if (!has) return fallback(s, depth);
        const std::string_view plain = trimmed(value);
        if (type.size() > 6 && same(type.substr(0, 5), "type(") && type.back() == ')') {
            const std::string_view syntax = trimmed(type.substr(5, type.size() - 6));
            const std::string given = run(plain, depth);
            // (An attribute may not name a URL to fetch.)
            if (!invalid && given.find("url(") == std::string_view::npos && matchesSyntax(given, syntax)) return given;
            if (s.has) invalid = false;
            return fallback(s, depth);
        }
        if (same(type, "number")) return matchesSyntax(plain, "<number>") ? charge(std::string(plain)) : fallback(s, depth);
        if (matchesSyntax(plain, "<number>")) return charge(std::string(plain) + std::string(type));
        return fallback(s, depth);
    }

    // if( [ <condition> : <value>? ; ]* ): the first whose condition holds.
    std::string conditional(std::string_view args, int depth) {
        for (const std::string_view clause : topLevelParts(args, ';')) {
            if (clause.empty()) continue;
            const auto parts = topLevelParts(clause, ':');
            if (parts.size() < 2) return fail();
            const std::string_view rest =
                trimmed(clause.substr(clause.find(':', static_cast<size_t>(parts[0].data() + parts[0].size() - clause.data())) + 1));
            if (same(parts[0], "else") || condition(parts[0], depth + 1).value_or(false)) return run(rest, depth);
            if (invalid) return {};
        }
        return fail();
    }

    // Nothing when it cannot be told.
    std::optional<bool> condition(std::string_view s, int depth) {
        if (depth >= kMaxDepth) return std::nullopt;
        size_t p = 0;
        const auto skip = [&] { while (p < s.size() && space(s[p])) ++p; };
        const auto word = [&](std::string_view w) {
            skip();
            if (s.size() - p <= w.size() || !same(s.substr(p, w.size()), w)) return false;
            const char next = s[p + w.size()];
            if (!space(next) && next != '(') return false;
            p += w.size();
            return true;
        };
        const auto term = [&]() -> std::optional<bool> {
            skip();
            const size_t open = s.find('(', p);
            if (open == std::string_view::npos) { p = s.size(); return std::nullopt; }
            const std::string_view name = s.substr(p, open - p);
            const size_t close = closing(s, open);
            const std::string_view inner = trimmed(s.substr(open + 1, close - open - 1));
            p = std::min(close + 1, s.size());
            if (name.empty()) return condition(inner, depth + 1);
            if (same(name, "supports")) return supportsCondition(std::string(inner));
            if (same(name, "media")) return media(inner);
            if (same(name, "style")) return style(inner, depth);
            return std::nullopt;
        };
        const auto negated = [&]() -> std::optional<bool> {
            if (!word("not")) return term();
            const std::optional<bool> t = term();
            return t ? std::optional<bool>(!*t) : t;
        };
        std::optional<bool> out = negated();
        for (;;) {
            if (word("and")) {
                const auto b = negated();
                out = (out && !*out) || (b && !*b) ? std::optional<bool>(false) : out && b ? std::optional<bool>(true) : std::nullopt;
            } else if (word("or")) {
                const auto b = negated();
                out = (out && *out) || (b && *b) ? std::optional<bool>(true) : out && b ? std::optional<bool>(false) : std::nullopt;
            } else {
                break;
            }
        }
        return out;
    }

    std::optional<bool> media(std::string_view q) const {
        const MediaContext* m = c_.rules ? c_.rules->mediaContext() : nullptr;
        if (!m) return std::nullopt;
        const bool feature = q.find('(') == std::string_view::npos && q.find_first_of(":<>=") != std::string_view::npos;
        return evaluateMediaQuery(feature ? "(" + std::string(q) + ")" : std::string(q), *m);
    }

    std::optional<bool> style(std::string_view q, int depth) {
        const auto parsed = ContainerCondition::parse("style(" + std::string(q) + ")");
        if (!parsed) return std::nullopt;
        ContainerQueryEnv env;
        env.styleValue = [&](std::string_view name, std::string& out) {
            if (!ComputedStyle::isCustom(name)) return false;
            out.clear();
            const std::string key(name);
            const std::string* v = visiting_.count(key) ? nullptr : lookup(name);
            if (!v) return true;
            visiting_.insert(key);
            const std::string held = *v;
            out = run(held, depth);
            visiting_.erase(key);
            invalid = false;
            return true;
        };
        return parsed->matches(env);
    }

    // random( [ auto | <--name> || element-shared | fixed <number> ]? , <min>, <max>, <step>? )
    std::string random(std::string_view args, int depth) {
        auto parts = topLevelParts(args, ',');
        std::string key = property_ + "#" + std::to_string(randoms_++);
        bool shared = false;
        double at = -1;
        if (!parts.empty()) {
            const std::string_view first = parts[0];
            const std::string_view head = first.substr(0, std::min(first.find(' '), first.size()));
            if (same(head, "fixed")) {
                const std::string f = run(first.substr(5), depth);
                if (invalid) return {};
                at = std::clamp(std::strtod(f.c_str(), nullptr), 0.0, 0.999999999);
                parts.erase(parts.begin());
            } else if (same(head, "auto") || same(head, "element-shared") ||
                       (head.starts_with("--") && head.find('(') == std::string_view::npos)) {
                std::string_view rest = first;
                while (!rest.empty()) {
                    const std::string_view w = rest.substr(0, std::min(rest.find(' '), rest.size()));
                    if (same(w, "element-shared")) shared = true;
                    else if (w.starts_with("--")) key = std::string(w);
                    rest = trimmed(rest.substr(w.size()));
                }
                parts.erase(parts.begin());
            }
        }
        if (parts.size() < 2 || parts.size() > 3) return fail();
        if (at < 0) {
            uint64_t h = mix(1469598103934665603ull, key);
            if (!shared) {
                if (!c_.elem) return fail();
                h ^= c_.elem->identity() * 0x9e3779b97f4a7c15ull;
            }
            at = unitRandom(h);
        }
        const std::string low = run(parts[0], depth), high = run(parts[1], depth);
        const std::string step = parts.size() == 3 ? run(parts[2], depth) : std::string{};
        if (invalid) return {};
        const size_t est = step.empty()
            ? low.size() * 2 + high.size() + 64
            : low.size() * 3 + high.size() * 2 + step.size() * 3 + 96;
        if (est > kMaxResultBytes) return budgetFail();
        const std::string r = cssNumber(at), span = "((" + high + ") - (" + low + "))";
        std::string out = step.empty()
            ? "calc((" + low + ") + " + span + " * " + r + ")"
            : "calc((" + low + ") + min(round(down, (" + span + " + (" + step + ")) * " + r + ", " + step +
                  "), round(down, " + span + ", " + step + ")))";
        foldMath(out);
        const size_t already = low.size() + high.size() + step.size();
        if (out.size() > already) {
            const size_t extra = out.size() - already;
            if (extra > budget_) return budgetFail();
            budget_ -= extra;
        }
        if (out.size() > kMaxResultBytes) return budgetFail();
        return out;
    }

    std::string custom(std::string_view name, std::string_view args, int depth) {
        const FunctionRule* fn = c_.rules ? c_.rules->customFunction(name) : nullptr;
        const std::string key = std::string(name) + "()";
        if (!fn || visiting_.count(key)) return fail();
        std::vector<std::string_view> given;
        if (!args.empty()) given = topLevelParts(args, ',');
        if (given.size() > fn->parameters.size()) return fail();
        StyleMap frame;
        for (size_t i = 0; i < fn->parameters.size(); ++i) {
            const FunctionRule::Parameter& p = fn->parameters[i];
            std::string value;
            if (i < given.size() && !given[i].empty()) {
                std::string_view g = given[i];
                if (g.size() > 1 && g.front() == '{' && g.back() == '}') g = trimmed(g.substr(1, g.size() - 2));
                value = run(g, depth);
                if (invalid) return {};
                foldMath(value);
            }
            if (value.empty() || !matchesSyntax(value, p.syntax)) {
                if (!p.hasDefault) return fail();
                value = p.defaultValue;
            }
            frame[p.name] = value;
        }
        for (const auto& [local, value] : fn->locals) frame[local] = value;
        // Names of its own hide the caller's, those being resolved too.
        std::unordered_set<std::string> outer = visiting_;
        for (const auto& kv : frame) visiting_.erase(kv.first);
        visiting_.insert(key);
        frames_.push_back(std::move(frame));
        std::string out = run(fn->result, depth);
        frames_.pop_back();
        visiting_ = std::move(outer);
        if (invalid) return {};
        foldMath(out);
        return matchesSyntax(out, fn->returns) ? out : fail();
    }
};

}  // namespace

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && space(s.front())) s.remove_prefix(1);
    while (!s.empty() && space(s.back())) s.remove_suffix(1);
    return s;
}

std::vector<std::string_view> topLevelParts(std::string_view s, char separator) {
    std::vector<std::string_view> out;
    int depth = 0;
    char quote = 0;
    size_t start = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (quote) { if (c == '\\') ++i; else if (c == quote) quote = 0; continue; }
        if (c == '"' || c == '\'') quote = c;
        else if (c == '(' || c == '[' || c == '{') ++depth;
        else if (c == ')' || c == ']' || c == '}') --depth;
        else if (depth == 0 && (c == separator || (separator == ' ' && space(c)))) { out.push_back(trimmed(s.substr(start, i - start))); start = i + 1; }
    }
    out.push_back(trimmed(s.substr(start)));
    return out;
}

bool hasValueFunctions(std::string_view v) {
    for (size_t open = v.find('('); open != std::string_view::npos; open = v.find('(', open + 1)) {
        size_t start = open;
        while (start > 0 && identChar(v[start - 1])) --start;
        if (functionNamed(v.substr(start, open - start)) != Fn::None) return true;
    }
    return false;
}

std::string resolveValueFunctions(const std::string& value, const ValueContext& context, bool& invalid) {
    Resolver r(context);
    std::string out = r.run(value, 0);
    if (r.invalid || (trimmed(out).empty() && !ComputedStyle::isCustom(context.property))) { invalid = true; return {}; }
    foldMath(out);
    return out;
}

}  // namespace htmlayout::css
