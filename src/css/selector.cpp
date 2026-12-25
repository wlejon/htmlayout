#include "css/selector.h"
#include "css/selector_parser.h"

#include <algorithm>
#include <string_view>
#include <utility>

namespace htmlayout::css {

namespace {

std::string trim(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\n\r\f\x02");
    if (a == std::string::npos) return {};
    size_t b = s.find_last_not_of(" \t\n\r\f\x02");
    // (An escaped space at the end is a part of the name.)
    if (s[b] == '\\' && b + 1 < s.size()) ++b;
    return s.substr(a, b - a + 1);
}

// ---- Specificity ----

uint32_t computeSpecificity(const SelectorChain& chain);
uint32_t pack(int ids, int classes, int types) {
    return (static_cast<uint32_t>(std::min(ids, 255)) << 16) | (static_cast<uint32_t>(std::min(classes, 255)) << 8) |
           static_cast<uint32_t>(std::min(types, 255));
}

void addSimpleSpecificity(const SimpleSelector& s, int& ids, int& classes, int& types);

// The most specific of a pseudo-class's arguments.
void addArgumentSpecificity(const SimpleSelector& s, int& ids, int& classes, int& types) {
    uint32_t most = 0;
    for (const auto& compound : s.selectorListArg) {
        int i = 0, c = 0, t = 0;
        for (const auto& inner : compound.simples) addSimpleSpecificity(inner, i, c, t);
        most = std::max(most, pack(i, c, t));
    }
    for (const auto& chain : s.chainListArg) most = std::max(most, computeSpecificity(chain));
    for (const auto& rel : s.relativeArgs) most = std::max(most, computeSpecificity(rel.chain));
    ids += (most >> 16) & 0xFF;
    classes += (most >> 8) & 0xFF;
    types += most & 0xFF;
}

void addSimpleSpecificity(const SimpleSelector& s, int& ids, int& classes, int& types) {
    switch (s.type) {
        case SimpleSelectorType::Id: ids++; break;
        case SimpleSelectorType::Class:
        case SimpleSelectorType::Attribute: classes++; break;
        case SimpleSelectorType::PseudoClass:
            if (s.value == "where") break;
            if (s.value != "not" && s.value != "is" && s.value != "has") classes++;
            addArgumentSpecificity(s, ids, classes, types);
            for (const auto& inner : s.hostArg) addSimpleSpecificity(inner, ids, classes, types);
            break;
        case SimpleSelectorType::Tag: types++; break;
        case SimpleSelectorType::PseudoElement:
            // ::view-transition-group(*) and its kin weigh nothing.
            if (s.value.starts_with("view-transition") && s.identArgs.size() == 1 && s.identArgs[0] == "*") break;
            types++;
            for (const auto& inner : s.slottedArg) addSimpleSpecificity(inner, ids, classes, types);
            break;
        case SimpleSelectorType::Universal: break;
    }
}

uint32_t computeSpecificity(const SelectorChain& chain) {
    int ids = 0, classes = 0, types = 0;
    for (const auto& entry : chain.entries)
        for (const auto& s : entry.compound.simples) addSimpleSpecificity(s, ids, classes, types);
    return pack(ids, classes, types);
}

// Each selector of the list to `each`, which answers whether to go on; false
// when the text is no list or an empty one.
template <class F>
bool forEachSelector(const std::string& text, const SelectorContext& context, F&& each) {
    std::string prepared;
    if (!prepareSelectorText(text, prepared) || trim(prepared).empty()) return false;
    for (const std::string& part : splitSelectorCommas(prepared))
        if (!each(part, parseComplexSelector(part, context))) return false;
    return true;
}

Selector compiled(std::string raw, ParsedSelector parsed) {
    Selector out;
    out.raw = std::move(raw);
    out.specificity = computeSpecificity(parsed.chain);
    out.chain = std::move(parsed.chain);
    return out;
}

// Whether `&` stands anywhere in it but in a string.
bool hasParentSelector(const std::string& s) {
    char quote = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (c == '\\') { ++i; continue; }
        if (quote) { if (c == quote) quote = 0; continue; }
        if (c == '"' || c == '\'') quote = c;
        else if (c == '&') return true;
    }
    return false;
}

}  // namespace

// ---- Public API ----

Selector parseSelector(const std::string& text) {
    std::string prepared;
    ParsedSelector parsed;
    if (prepareSelectorText(text, prepared)) parsed = parseComplexSelector(prepared, {});
    return compiled(text, std::move(parsed));
}

std::vector<Selector> parseSelectorList(const std::string& text, const SelectorNamespaces* namespaces) {
    std::vector<Selector> selectors;
    SelectorContext context;
    context.namespaces = namespaces;
    forEachSelector(text, context, [&](const std::string& part, ParsedSelector parsed) {
        if (!parsed.chain.entries.empty()) selectors.push_back(compiled(trim(part), std::move(parsed)));
        return true;
    });
    return selectors;
}

bool parseSelectorListChecked(const std::string& text, std::vector<Selector>& out, const SelectorNamespaces* namespaces) {
    out.clear();
    SelectorContext context;
    context.namespaces = namespaces;
    const bool ok = forEachSelector(text, context, [&](const std::string& part, ParsedSelector parsed) {
        if (parsed.chain.entries.empty()) return false;
        out.push_back(compiled(trim(part), std::move(parsed)));
        return true;
    });
    if (!ok) out.clear();
    return ok;
}

bool canonicalSelectorList(const std::string& text, std::string& out, const SelectorNamespaces* namespaces, bool nested,
                           bool relative) {
    out.clear();
    std::string prepared;
    if (!prepareSelectorText(text, prepared)) return false;
    SelectorContext context;
    context.namespaces = namespaces;
    context.text = true;
    bool first = true;
    for (const std::string& raw : splitSelectorCommas(prepared)) {
        std::string part = trim(raw);
        char lead = 0;
        if (nested && !part.empty() && (part[0] == '>' || part[0] == '+' || part[0] == '~')) {
            lead = part[0];
            part = trim(part.substr(1));
        }
        const ParsedSelector parsed = parseComplexSelector(part, context);
        if (parsed.chain.entries.empty()) return false;
        if (!first) out += ", ";
        first = false;
        if (relative && (lead || !hasParentSelector(parsed.text))) out += "& ";
        if (lead) {
            out += lead;
            out += ' ';
        }
        out += parsed.text;
    }
    return true;
}

bool isSelectorList(const std::string& text, const SelectorNamespaces* namespaces, bool nested) {
    std::string unused;
    return canonicalSelectorList(text, unused, namespaces, nested);
}

bool supportsSelector(const std::string& text) {
    std::string prepared;
    if (!prepareSelectorText(text, prepared)) return false;
    SelectorContext context;
    context.strict = true;
    return !parseComplexSelector(prepared, context).chain.entries.empty();
}

uint32_t calculateSpecificity(const std::string& selector) { return parseSelector(selector).specificity; }

}  // namespace htmlayout::css
