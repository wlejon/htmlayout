#include "css/calc_text.h"
#include "css/math_functions.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <map>
#include <utility>

namespace htmlayout::css {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
constexpr double kInfinity = std::numeric_limits<double>::infinity();
constexpr int kDeepest = 64;   // brackets

enum Base { kLength, kAngle, kTime, kFrequency, kResolution, kFlex, kPercent, kBases };

// The power of each kind of unit, and whether percentages were made another
// kind to match (Values 4 "type of a calculation").
struct Type {
    std::array<int, kBases> power{};
    bool mixed = false;
    bool isNumber() const { return power == std::array<int, kBases>{}; }
};

struct Node {
    enum class Kind { Value, Sum, Product, Negate, Invert, Function } kind = Kind::Value;
    double v = 0;
    std::string unit;                    // of a value; lower case, "" a number
    std::string name, keyword;           // of a function
    std::vector<Node> kids;

    bool isValue() const { return kind == Kind::Value; }
    bool isNumber() const { return isValue() && unit.empty(); }
};

Node valueOf(double v, std::string_view unit = {}) {
    Node n;
    n.v = v;
    n.unit = unit;
    return n;
}

Node nodeOf(Node::Kind kind, std::vector<Node> kids) {
    Node n;
    n.kind = kind;
    n.kids = std::move(kids);
    return n;
}

bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }
bool isDigit(char c) { return c >= '0' && c <= '9'; }
bool isNameStart(char c) { return std::isalpha(static_cast<unsigned char>(c)) || c == '_' || static_cast<unsigned char>(c) >= 0x80; }
bool isNameChar(char c) { return isNameStart(c) || isDigit(c) || c == '-'; }

std::string lowered(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

// A dimension in the unit its kind is written in.
bool dimension(double v, const std::string& unit, Node& out, Base& base) {
    struct Unit { std::string_view name, as; double k; Base base; };
    static constexpr Unit kFixed[] = {
        {"%", "%", 1, kPercent}, {"px", "px", 1, kLength}, {"cm", "px", 96 / 2.54, kLength}, {"mm", "px", 96 / 25.4, kLength},
        {"q", "px", 96 / 101.6, kLength}, {"in", "px", 96, kLength}, {"pt", "px", 96.0 / 72, kLength}, {"pc", "px", 16, kLength},
        {"deg", "deg", 1, kAngle}, {"rad", "deg", 180 / kPi, kAngle}, {"grad", "deg", 0.9, kAngle}, {"turn", "deg", 360, kAngle},
        {"s", "s", 1, kTime}, {"ms", "s", 0.001, kTime}, {"hz", "hz", 1, kFrequency}, {"khz", "hz", 1000, kFrequency},
        {"dppx", "dppx", 1, kResolution}, {"x", "dppx", 1, kResolution}, {"dpi", "dppx", 1.0 / 96, kResolution},
        {"dpcm", "dppx", 2.54 / 96, kResolution}, {"fr", "fr", 1, kFlex},
    };
    for (const Unit& u : kFixed)
        if (u.name == unit) {
            out = valueOf(v * u.k, u.as);
            base = u.base;
            return true;
        }
    static constexpr std::string_view kRelative[] = {
        "em", "rem", "ex", "rex", "ch", "rch", "cap", "rcap", "ic", "ric", "lh", "rlh",
        "cqw", "cqh", "cqi", "cqb", "cqmin", "cqmax",
    };
    static constexpr std::string_view kViewport[] = {"vw", "vh", "vi", "vb", "vmin", "vmax"};
    bool known = std::find(std::begin(kRelative), std::end(kRelative), unit) != std::end(kRelative);
    for (const std::string_view of : kViewport)
        known = known || unit == of || (unit.size() == of.size() + 1 && std::string_view(unit).substr(1) == of &&
                                        (unit[0] == 's' || unit[0] == 'l' || unit[0] == 'd'));
    if (!known) return false;
    out = valueOf(v, unit);
    base = kLength;
    return true;
}

// --- simplifying ----------------------------------------------------------

bool allValues(const Node& sum) {
    return std::all_of(sum.kids.begin(), sum.kids.end(), [](const Node& k) { return k.isValue(); });
}

Node sumOf(std::vector<Node> kids) {
    std::map<std::string, double> values;   // "" first, then "%", then by name
    std::vector<Node> rest;
    const auto take = [&](auto&& self, Node& n) -> void {
        if (n.kind == Node::Kind::Sum) {
            for (Node& k : n.kids) self(self, k);
        } else if (n.isValue()) {
            const auto [it, first] = values.try_emplace(n.unit, n.v);
            if (!first) it->second += n.v;
        } else {
            rest.push_back(std::move(n));
        }
    };
    for (Node& k : kids) take(take, k);
    std::vector<Node> out;
    for (const auto& [unit, v] : values) out.push_back(valueOf(v, unit));
    for (Node& n : rest) out.push_back(std::move(n));
    if (out.size() == 1) {
        Node only = std::move(out.front());
        return only;
    }
    return nodeOf(Node::Kind::Sum, std::move(out));
}

Node negated(Node n) {
    if (n.isValue()) {
        n.v = -n.v;
        return n;
    }
    if (n.kind == Node::Kind::Negate) {
        Node inner = std::move(n.kids.front());
        return inner;
    }
    if (n.kind == Node::Kind::Sum && allValues(n)) {
        for (Node& k : n.kids) k.v = -k.v;
        return n;
    }
    std::vector<Node> kids;
    kids.push_back(std::move(n));
    return nodeOf(Node::Kind::Negate, std::move(kids));
}

Node inverted(Node n) {
    if (n.isNumber()) {
        n.v = 1 / n.v;
        return n;
    }
    if (n.kind == Node::Kind::Invert) {
        Node inner = std::move(n.kids.front());
        return inner;
    }
    std::vector<Node> kids;
    kids.push_back(std::move(n));
    return nodeOf(Node::Kind::Invert, std::move(kids));
}

Node productOf(std::vector<Node> kids) {
    double factor = 1;
    bool written = false;   // a number is among them: `1 * min(1px, 1em)` keeps it
    std::vector<Node> rest;
    const auto take = [&](auto&& self, Node& n) -> void {
        if (n.kind == Node::Kind::Product) {
            for (Node& k : n.kids) self(self, k);
        } else if (n.isNumber()) {
            factor *= n.v;
            written = true;
        } else {
            rest.push_back(std::move(n));
        }
    };
    for (Node& k : kids) take(take, k);
    // A unit over itself is a number.
    for (size_t i = 0; i < rest.size();) {
        if (rest[i].kind != Node::Kind::Invert || !rest[i].kids.front().isValue()) { ++i; continue; }
        const Node& under = rest[i].kids.front();
        const auto over = std::find_if(rest.begin(), rest.end(), [&](const Node& n) { return n.isValue() && n.unit == under.unit; });
        if (over == rest.end()) { ++i; continue; }
        factor *= over->v / under.v;
        written = true;
        const size_t j = static_cast<size_t>(over - rest.begin());
        rest.erase(rest.begin() + static_cast<std::ptrdiff_t>(std::max(i, j)));
        rest.erase(rest.begin() + static_cast<std::ptrdiff_t>(std::min(i, j)));
        i = 0;
    }
    if (rest.empty()) return valueOf(factor);
    if (rest.size() == 1) {
        Node only = std::move(rest.front());
        if (only.isValue()) {
            only.v *= factor;
            return only;
        }
        if (only.kind == Node::Kind::Sum && allValues(only)) {
            for (Node& k : only.kids) k.v *= factor;
            return only;
        }
        if (!written) return only;
        rest.clear();
        rest.push_back(std::move(only));
    }
    if (written) rest.insert(rest.begin(), valueOf(factor));
    return nodeOf(Node::Kind::Product, std::move(rest));
}

Node functionOf(std::string name, std::string keyword, std::vector<Node> args) {
    if (args.size() == 1 && (name == "calc" || name == "min" || name == "max")) {
        Node only = std::move(args.front());
        return only;
    }
    // Values of one unit are worked out, but for percentages, whose basis may
    // be negative.
    const bool alike = std::all_of(args.begin(), args.end(), [&](const Node& a) {
        return a.isValue() && a.unit == args.front().unit && a.unit != "%";
    });
    if (alike) {
        std::vector<MathValue> in;
        bool nan = false;
        for (const Node& a : args) {
            in.push_back({a.v, a.unit});
            nan = nan || std::isnan(a.v);
        }
        MathValue out;
        if (nan && (name == "min" || name == "max" || name == "clamp")) return valueOf(kNaN, args.front().unit);
        if (applyMathFunction(name, keyword, in, /*lenient=*/false, out)) return valueOf(out.v, out.unit);
    }
    Node n = nodeOf(Node::Kind::Function, std::move(args));
    n.name = std::move(name);
    n.keyword = std::move(keyword);
    return n;
}

// --- parsing --------------------------------------------------------------

class Parser {
public:
    explicit Parser(std::string_view in) : in_(in) {}

    // `unsure`: it holds what is not known here; `named`: all of that is names.
    bool bad = false, unsure = false, named = true;

    // The function at `at`, which is moved past it.
    Node function(size_t& at, Type& type) {
        at_ = at;
        const std::string name = lowered(readName());
        ++at_;   // the bracket
        Node n = call(name, type);
        at = at_;
        return n;
    }

private:
    std::string_view in_;
    size_t at_ = 0;
    int depth_ = 0;

    char peek(size_t off = 0) const { return at_ + off < in_.size() ? in_[at_ + off] : '\0'; }
    // White space and comments passed over.
    bool space() {
        const size_t from = at_;
        for (;;) {
            while (at_ < in_.size() && isSpace(in_[at_])) ++at_;
            if (peek() != '/' || peek(1) != '*') return at_ != from;
            at_ = std::min(in_.find("*/", at_ + 2), in_.size() - 2) + 2;
        }
    }
    std::string_view readName() {
        const size_t from = at_;
        while (at_ < in_.size() && isNameChar(in_[at_])) ++at_;
        return in_.substr(from, at_ - from);
    }
    Node fail() {
        bad = true;
        return {};
    }

    // Two terms added or compared: their types made one.
    Type matched(Type a, Type b) {
        a.mixed = a.mixed || b.mixed;
        if (a.power == b.power) return a;
        for (const Base base : {kLength, kAngle, kTime}) {
            Type x = a, y = b;
            for (Type* t : {&x, &y}) {
                t->power[base] += t->power[kPercent];
                t->power[kPercent] = 0;
            }
            if (x.power != y.power) continue;
            x.mixed = true;
            return x;
        }
        if (!unsure) bad = true;
        return a;
    }

    void close() {
        space();
        if (at_ < in_.size() && in_[at_] == ')') ++at_;
        else if (at_ < in_.size()) bad = true;
    }

    // What follows `name(`, its closing bracket with it.
    Node call(const std::string& name, Type& type) {
        if (++depth_ > kDeepest) return fail();
        Node n = name.empty() || isMathFunctionName(name) ? mathCall(name, type) : otherCall();
        --depth_;
        return n;
    }

    // A function that is no calculation (`anchor(top)`): what it comes to
    // depends on where it stands.
    Node otherCall() {
        unsure = true;
        named = false;
        int open = 1;
        for (; at_ < in_.size() && open; ++at_) open += in_[at_] == '(' ? 1 : in_[at_] == ')' ? -1 : 0;
        return {};
    }

    std::string leadingKeyword(const std::string& name) {
        if (name != "round") return {};
        space();
        const size_t from = at_;
        const std::string word = lowered(readName());
        if ((word == "nearest" || word == "up" || word == "down" || word == "to-zero")) {
            space();
            if (peek() == ',') {
                ++at_;
                return word;
            }
            bad = true;
        }
        at_ = from;
        return {};
    }

    Node mathCall(const std::string& name, Type& type) {
        std::string keyword = leadingKeyword(name);
        std::vector<Node> args;
        std::vector<Type> types;
        int noneAt = 0;   // clamp()'s: 1 its least, 2 its most
        for (int i = 0; !bad; ++i) {
            space();
            if (name == "clamp" && (i == 0 || i == 2) && takesNone()) {
                noneAt |= i == 0 ? 1 : 2;
            } else {
                Type t;
                args.push_back(sum(t));
                types.push_back(t);
            }
            space();
            if (name == "progress" && i == 0 && isNameStart(peek())) {
                keyword = lowered(readName());
                if (keyword != "no-clamp") return fail();
                space();
            }
            if (peek() != ',') break;
            ++at_;
        }
        close();
        if (bad || args.empty()) return fail();
        std::string as = name;
        if (name == "clamp") {
            const size_t want = noneAt == 0 ? 3 : noneAt == 3 ? 1 : 2;
            if (args.size() != want) return fail();
            as = noneAt == 0 ? "clamp" : noneAt == 1 ? "min" : noneAt == 2 ? "max" : "calc";
        }
        type = resultOf(as.empty() ? "calc" : as, types);
        if (bad) return {};
        return functionOf(as.empty() ? "calc" : std::move(as), std::move(keyword), std::move(args));
    }

    bool takesNone() {
        const size_t from = at_;
        if (lowered(readName()) == "none") {
            space();
            if (peek() == ',' || peek() == ')' || at_ >= in_.size()) return true;
        }
        at_ = from;
        return false;
    }

    // What `name` of arguments of `types` comes to.
    Type resultOf(std::string_view name, const std::vector<Type>& types) {
        const size_t n = types.size();
        Type all = types.front();
        for (size_t i = 1; i < n; ++i) all = matched(all, types[i]);
        if (unsure) return all;
        const auto need = [&](bool holds) { bad = bad || !holds; };
        Type angle;
        angle.power[kAngle] = 1;
        if (name == "calc" || name == "abs") need(n == 1);
        else if (name == "round") need(n == 2 || (n == 1 && all.isNumber()));
        else if (name == "mod" || name == "rem") need(n == 2);
        else if (name == "sign") { need(n == 1); return {}; }
        else if (name == "progress") { need(n == 3); return {}; }
        else if (name == "sin" || name == "cos" || name == "tan") { need(n == 1 && (all.isNumber() || all.power == angle.power)); return {}; }
        else if (name == "asin" || name == "acos" || name == "atan") { need(n == 1 && all.isNumber()); return angle; }
        else if (name == "atan2") { need(n == 2); return angle; }
        else if (name == "pow") need(n == 2 && all.isNumber());
        else if (name == "sqrt" || name == "exp") need(n == 1 && all.isNumber());
        else if (name == "log") need((n == 1 || n == 2) && all.isNumber());
        return all;
    }

    Node sum(Type& type) {
        std::vector<Node> kids;
        kids.push_back(product(type));
        while (!bad) {
            const size_t from = at_;
            const bool gap = space();
            const char c = peek();
            if (c != '+' && c != '-') { at_ = from; break; }
            // White space on both sides, or it is a number's sign.
            if (!gap || !isSpace(peek(1))) return fail();
            ++at_;
            space();
            Type t;
            Node k = product(t);
            type = matched(type, t);
            kids.push_back(c == '-' ? negated(std::move(k)) : std::move(k));
        }
        if (bad) return {};
        return kids.size() == 1 ? std::move(kids.front()) : sumOf(std::move(kids));
    }

    Node product(Type& type) {
        std::vector<Node> kids;
        kids.push_back(term(type));
        while (!bad) {
            const size_t from = at_;
            space();
            const char c = peek();
            if (c != '*' && c != '/') { at_ = from; break; }
            ++at_;
            space();
            Type t;
            Node k = term(t);
            for (int i = 0; i < kBases; ++i) type.power[static_cast<size_t>(i)] += (c == '/' ? -1 : 1) * t.power[static_cast<size_t>(i)];
            type.mixed = type.mixed || t.mixed;
            kids.push_back(c == '/' ? inverted(std::move(k)) : std::move(k));
        }
        if (bad) return {};
        return kids.size() == 1 ? std::move(kids.front()) : productOf(std::move(kids));
    }

    Node term(Type& type) {
        if (peek() == '(') {
            ++at_;
            return call({}, type);
        }
        const size_t sign = peek() == '+' || peek() == '-' ? 1 : 0;
        if (isDigit(peek(sign)) || (peek(sign) == '.' && isDigit(peek(sign + 1)))) return number(type);
        if (!isNameStart(peek(sign)) && !(peek() == '-' && peek(1) == '-')) return fail();
        if (peek() == '+') return fail();
        const std::string name = lowered(readName());
        if (peek() == '(') {
            ++at_;
            return call(name, type);
        }
        if (name == "pi") return valueOf(kPi);
        if (name == "e") return valueOf(2.71828182845904523536);
        if (name == "infinity") return valueOf(kInfinity);
        if (name == "-infinity") return valueOf(-kInfinity);
        if (name == "nan") return valueOf(kNaN);
        unsure = true;
        return {};
    }

    Node number(Type& type) {
        const size_t from = at_;
        if (peek() == '+' || peek() == '-') ++at_;
        while (isDigit(peek())) ++at_;
        if (peek() == '.' && isDigit(peek(1))) {
            ++at_;
            while (isDigit(peek())) ++at_;
        }
        if ((peek() == 'e' || peek() == 'E') && (isDigit(peek(1)) || ((peek(1) == '-' || peek(1) == '+') && isDigit(peek(2))))) {
            at_ += 2;
            while (isDigit(peek())) ++at_;
        }
        const double v = std::strtod(std::string(in_.substr(from, at_ - from)).c_str(), nullptr);
        std::string unit;
        if (peek() == '%') {
            ++at_;
            unit = "%";
        } else {
            unit = lowered(readName());
        }
        if (unit.empty()) return valueOf(v);
        Node n;
        Base base = kLength;
        if (!dimension(v, unit, n, base)) return fail();
        type.power[base] = 1;
        return n;
    }
};

// --- writing --------------------------------------------------------------

std::string numeral(double v) {
    if (std::isnan(v)) return "NaN";
    if (std::isinf(v)) return v > 0 ? "infinity" : "-infinity";
    return cssNumber(v);
}

std::string written(const Node& n, bool bracketed);

std::string writtenValue(double v, const std::string& unit) {
    if (std::isfinite(v) || unit.empty()) return numeral(v) + unit;
    return numeral(v) + " * 1" + unit;
}

std::string writtenFunction(const Node& n) {
    std::string out = n.name + "(";
    const bool progress = n.name == "progress";
    if (!progress && !n.keyword.empty() && n.keyword != "nearest") out += n.keyword + ", ";
    for (size_t i = 0; i < n.kids.size(); ++i) {
        if (i) out += ", ";
        out += written(n.kids[i], false);
        if (progress && i == 0 && !n.keyword.empty()) out += " " + n.keyword;
    }
    return out + ")";
}

std::string written(const Node& n, bool bracketed) {
    std::string out;
    switch (n.kind) {
        case Node::Kind::Value: return writtenValue(n.v, n.unit);
        case Node::Kind::Function: return writtenFunction(n);
        case Node::Kind::Negate: out = "-1 * " + written(n.kids.front(), true); break;
        case Node::Kind::Invert: out = "1 / " + written(n.kids.front(), true); break;
        case Node::Kind::Sum:
            for (size_t i = 0; i < n.kids.size(); ++i) {
                const Node& k = n.kids[i];
                if (i && k.kind == Node::Kind::Negate) out += " - " + written(k.kids.front(), true);
                else if (i && k.isValue() && k.v < 0) out += " - " + writtenValue(-k.v, k.unit);
                else out += (i ? " + " : "") + written(k, true);
            }
            break;
        case Node::Kind::Product:
            for (size_t i = 0; i < n.kids.size(); ++i) {
                const Node& k = n.kids[i];
                if (i && k.kind == Node::Kind::Invert) out += " / " + written(k.kids.front(), true);
                else out += (i ? " * " : "") + written(k, true);
            }
            break;
    }
    return bracketed ? "(" + out + ")" : out;
}

bool calcTypeOf(const Type& t, CalcType& out) {
    int at = -1;
    for (int i = 0; i < kBases; ++i) {
        const int p = t.power[static_cast<size_t>(i)];
        if (p == 0) continue;
        if (p != 1 || at >= 0) return false;
        at = i;
    }
    switch (at) {
        case -1: out = CalcType::Number; return true;
        case kPercent: out = CalcType::Percent; return true;
        case kLength: out = t.mixed ? CalcType::LengthPercent : CalcType::Length; return true;
        case kAngle: out = t.mixed ? CalcType::AnglePercent : CalcType::Angle; return true;
        case kTime: out = t.mixed ? CalcType::TimePercent : CalcType::Time; return true;
        case kFrequency: out = CalcType::Frequency; return true;
        case kResolution: out = CalcType::Resolution; return true;
        default: out = CalcType::Flex; return true;
    }
}

}  // namespace

CalcState simplifyCalculations(std::string& value, std::vector<CalcType>* types) {
    if (types) types->clear();
    if (value.find('(') == std::string::npos) return CalcState::None;
    const std::string_view v = value;
    std::string out;
    CalcState state = CalcState::None;
    for (size_t i = 0; i < v.size();) {
        const char c = v[i];
        if (c == '"' || c == '\'') {
            size_t end = i + 1;
            while (end < v.size() && v[end] != c) end += v[end] == '\\' ? 2 : 1;
            end = std::min(end + 1, v.size());
            out += v.substr(i, end - i);
            i = end;
            continue;
        }
        if (!isNameChar(c)) {
            out += c;
            ++i;
            continue;
        }
        size_t end = i;
        while (end < v.size() && isNameChar(v[end])) ++end;
        const std::string name = end < v.size() && v[end] == '(' ? lowered(v.substr(i, end - i)) : std::string();
        if (name == "url") end = std::min(v.find(')', end), v.size());
        if (name.empty() || !isMathFunctionName(name)) {
            out += v.substr(i, end - i);
            i = end;
            continue;
        }
        Parser parser(v);
        Type type;
        const Node n = parser.function(i, type);
        if (parser.bad) return CalcState::Bad;
        CalcType is = CalcType::Number;
        if (!parser.unsure && !calcTypeOf(type, is)) return CalcState::Bad;
        if (parser.unsure) {
            state = parser.named && state != CalcState::Unsure ? CalcState::Named : CalcState::Unsure;
            continue;
        }
        if (state == CalcState::None) state = CalcState::Good;
        if (types) types->push_back(is);
        out += n.kind == Node::Kind::Function ? written(n, false) : "calc(" + written(n, false) + ")";
    }
    if (state == CalcState::Good) value = std::move(out);
    return state;
}

}  // namespace htmlayout::css
